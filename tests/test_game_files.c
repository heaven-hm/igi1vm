#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <strings.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>

#include "igi1vm.h"

#ifndef IGI_GAME_PATH
#define IGI_GAME_PATH "/Users/haseeb-mir/Downloads/IGI"
#endif

static int files_scanned;
static int files_passed;
static int files_failed;
static int run_ok;
static int run_native_errors;
static int run_other_errors;

static int has_script_extension(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot == NULL)
        return 0;
    if (strcasecmp(dot, ".qvm") == 0 || strcasecmp(dot, ".qsc") == 0 ||
        strcasecmp(dot, ".qas") == 0)
        return 1;
    return 0;
}

/* The retail tree ships assembly source under a .QVM name
 * (MISSIONS/location0/LEVEL12/AI/1888.QVM, COMMON/AI/ANYA.QVM), so the test
 * dispatches on the file's content, not its extension: a LOOP magic is a
 * compiled image, anything else is script source to assemble first. */
static int is_qvm_image_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return 0;
    unsigned char magic[4] = {0};
    size_t got = fread(magic, 1, sizeof magic, file);
    fclose(file);
    return got == sizeof magic && memcmp(magic, "LOOP", 4) == 0;
}

static int is_qsc_source_name(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot != NULL && strcasecmp(dot, ".qsc") == 0;
}

static int compile_script_source(const char *path, const char *output_path,
                                 char *error, size_t error_size)
{
    if (is_qsc_source_name(path))
        return igi1vm_compile_qsc(path, output_path, error, error_size) == IGI1VM_OK;
    return igi1vm_compile(path, output_path, error, error_size) == IGI1VM_OK;
}

static int compare_files(const char *left_path, const char *right_path)
{
    FILE *left = fopen(left_path, "rb");
    FILE *right = fopen(right_path, "rb");
    if (left == NULL || right == NULL) {
        if (left) fclose(left);
        if (right) fclose(right);
        return 0;
    }
    int same = 1;
    for (;;) {
        unsigned char left_block[8192];
        unsigned char right_block[8192];
        size_t left_got = fread(left_block, 1, sizeof left_block, left);
        size_t right_got = fread(right_block, 1, sizeof right_block, right);
        if (left_got != right_got ||
            (left_got > 0 && memcmp(left_block, right_block, left_got) != 0)) {
            same = 0;
            break;
        }
        if (left_got == 0)
            break;
    }
    fclose(left);
    fclose(right);
    return same;
}

static void report_failure(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fprintf(stderr, "FAIL: ");
    vfprintf(stderr, format, arguments);
    fprintf(stderr, "\n");
    va_end(arguments);
    files_failed++;
}

static void check_qvm(const char *path, const char *scratch_dir)
{
    char error[512] = {0};
    char disassembly[1024];
    char reassembled[1024];
    snprintf(disassembly, sizeof disassembly, "%s/roundtrip.qas", scratch_dir);
    snprintf(reassembled, sizeof reassembled, "%s/roundtrip.qvm", scratch_dir);

    igi1vm_image_info info;
    if (igi1vm_read_image_info(path, &info, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: read image info: %s", path, error);
        return;
    }
    if (igi1vm_decompile(path, disassembly, 0, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: decompile: %s", path, error);
        return;
    }
    if (igi1vm_compile(disassembly, reassembled, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: reassemble: %s", path, error);
        return;
    }
    if (!compare_files(path, reassembled)) {
        report_failure("%s: reassembled image differs (input %u bytes)",
                       path, info.file_size);
        return;
    }

    /* The QSC script form is the second text view of the image; every game
     * image must decompose into it without failing. */
    char qsc_path[1024];
    snprintf(qsc_path, sizeof qsc_path, "%s/roundtrip.qsc", scratch_dir);
    if (igi1vm_decompile_qsc(path, qsc_path, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: QSC decompile: %s", path, error);
        return;
    }

    igi1vm_vm_snapshot snapshot;
    igi1vm_status run_status =
        igi1vm_run_snapshot(path, &snapshot, error, sizeof error);
    if (snapshot.code_size == 0) {
        report_failure("%s: VM did not load the image", path);
        return;
    }
    if (run_status == IGI1VM_OK) {
        run_ok++;
    } else if (snapshot.error == 7) {
        run_native_errors++;
    } else {
        run_other_errors++;
        report_failure("%s: VM error %d: %s", path, snapshot.error, error);
        return;
    }
    files_passed++;
    printf("PASS %s (%u instructions, round-trip byte-identical%s)\n",
           path, info.instruction_count,
           run_status == IGI1VM_OK ? ", ran to BRK" : "");
}

static void check_text_script(const char *path, const char *scratch_dir)
{
    char error[512] = {0};
    char first_qvm[1024];
    char first_qas[1024];
    char second_qvm[1024];
    snprintf(first_qvm, sizeof first_qvm, "%s/first.qvm", scratch_dir);
    snprintf(first_qas, sizeof first_qas, "%s/first.qas", scratch_dir);
    snprintf(second_qvm, sizeof second_qvm, "%s/second.qvm", scratch_dir);
    if (!compile_script_source(path, first_qvm, error, sizeof error)) {
        report_failure("%s: compile: %s", path, error);
        return;
    }
    if (igi1vm_decompile(first_qvm, first_qas, 0, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: decompile: %s", path, error);
        return;
    }
    if (igi1vm_compile(first_qas, second_qvm, error, sizeof error) != IGI1VM_OK) {
        report_failure("%s: recompile: %s", path, error);
        return;
    }
    if (!compare_files(first_qvm, second_qvm)) {
        report_failure("%s: compile/decompile round-trip differs", path);
        return;
    }
    igi1vm_vm_snapshot snapshot;
    igi1vm_status run_status =
        igi1vm_run_snapshot(first_qvm, &snapshot, error, sizeof error);
    if (snapshot.code_size == 0) {
        report_failure("%s: VM did not load the assembled image", path);
        return;
    }
    if (run_status == IGI1VM_OK) {
        run_ok++;
    } else if (snapshot.error == 7) {
        run_native_errors++;
    } else {
        run_other_errors++;
        report_failure("%s: VM error %d: %s", path, snapshot.error, error);
        return;
    }
    files_passed++;
    printf("PASS %s (source round-trip byte-identical%s)\n", path,
           run_status == IGI1VM_OK ? ", ran to BRK" : "");
}

static void walk(const char *directory, const char *scratch_dir)
{
    DIR *handle = opendir(directory);
    if (handle == NULL) {
        report_failure("%s: cannot open directory: %s", directory, strerror(errno));
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        char path[2048];
        snprintf(path, sizeof path, "%s/%s", directory, entry->d_name);
        struct stat info;
        if (stat(path, &info) != 0)
            continue;
        if (S_ISDIR(info.st_mode)) {
            walk(path, scratch_dir);
        } else if (S_ISREG(info.st_mode) && has_script_extension(entry->d_name)) {
            files_scanned++;
            pid_t child = fork();
            if (child == 0) {
                files_failed = 0;
                if (igi1vm_init() != IGI1VM_OK) {
                    report_failure("%s: igi1vm_init failed", path);
                    fflush(stdout);
                    fflush(stderr);
                    _exit(1);
                }
                if (is_qvm_image_file(path))
                    check_qvm(path, scratch_dir);
                else
                    check_text_script(path, scratch_dir);
                fflush(stdout);
                fflush(stderr);
                _exit(files_failed == 0 ? 0 : 1);
            } else if (child < 0) {
                report_failure("%s: cannot fork test runner", path);
            } else {
                int status = 0;
                waitpid(child, &status, 0);
                if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                    files_passed++;
                } else {
                    files_failed++;
                    if (WIFSIGNALED(status))
                        fprintf(stderr, "FAIL: %s: test child crashed with signal %d\n",
                                path, WTERMSIG(status));
                    else if (WEXITSTATUS(status) != 1)
                        fprintf(stderr, "FAIL: %s: test child exited %d\n",
                                path, WEXITSTATUS(status));
                }
            }
        }
    }
    closedir(handle);
}

int main(void)
{
    struct stat root;
    if (stat(IGI_GAME_PATH, &root) != 0 || !S_ISDIR(root.st_mode)) {
        fprintf(stderr, "IGI_GAME_PATH '%s' is not a directory\n", IGI_GAME_PATH);
        return 1;
    }

    /* The retail weapon scripts define the ids and model keys the game's
       WeaponType_Find and WeaponType_FindByKey use. */
    static const struct {
        const char *relative_path;
        int id;
        const char *key;
    } retail_weapons[] = {
        { "WEAPONS/AK47/WEAPON.QVM", 5, "100_01_1" },
        { "WEAPONS/M16A2/WEAPON.QVM", 4, "108_01_1" },
        { "WEAPONS/DESERTEAGLE/WEAPON.QVM", 3, "106_01_1" },
    };
    for (size_t index = 0;
         index < sizeof retail_weapons / sizeof retail_weapons[0]; index++) {
        char weapon_path[2048];
        snprintf(weapon_path, sizeof weapon_path, "%s/%s", IGI_GAME_PATH,
                 retail_weapons[index].relative_path);
        igi1vm_weapon_info weapon;
        char weapon_error[512] = "";
        if (igi1vm_resolve_weapon_id(weapon_path, &weapon, weapon_error,
                                     sizeof weapon_error) != IGI1VM_OK) {
            fprintf(stderr, "FAIL: %s: weapon resolver: %s\n", weapon_path,
                    weapon_error);
            return 1;
        }
        if (weapon.id != retail_weapons[index].id ||
            strcmp(weapon.key, retail_weapons[index].key) != 0) {
            fprintf(stderr, "FAIL: %s: resolved id %d key '%s'\n", weapon_path,
                    (int)weapon.id, weapon.key);
            return 1;
        }
        printf("PASS %s -> weapon id %d key %s\n", weapon_path,
               (int)weapon.id, weapon.key);
    }
    char scratch_dir[128];
    snprintf(scratch_dir, sizeof scratch_dir, "/tmp/igi1vm-game-tests-%ld",
             (long)getpid());
    if (mkdir(scratch_dir, 0700) != 0) {
        fprintf(stderr, "cannot create scratch directory %s\n", scratch_dir);
        return 1;
    }
    walk(IGI_GAME_PATH, scratch_dir);
    printf("game files scanned=%d passed=%d failed=%d\n",
           files_scanned, files_passed, files_failed);
    if (files_scanned == 0) {
        fprintf(stderr, "no .qvm, .qsc or .qas files found under %s\n", IGI_GAME_PATH);
        return 1;
    }
    return files_failed == 0 ? 0 : 1;
}
