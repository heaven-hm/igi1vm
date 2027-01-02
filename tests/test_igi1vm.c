#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/stat.h>
#include "igi1vm.h"
#include "igi1vm_ini.h"
#include "igi1vm_internal.h"
#include "igi1vm_safe_mode.h"

static void write_text(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    assert(stream != NULL);
    fwrite(text, 1, strlen(text), stream);
    fclose(stream);
}

static unsigned char *read_bytes(const char *path, size_t *length)
{
    int handle = open(path, O_RDONLY);
    assert(handle >= 0);
    unsigned char *bytes = (unsigned char *)malloc(1u << 20);
    assert(bytes != NULL);
    ssize_t got = read(handle, bytes, 1u << 20);
    close(handle);
    assert(got >= 0);
    *length = (size_t)got;
    return bytes;
}

int main(void)
{
    char error[512];
    const char *source_path = "/tmp/igi1vm_test_source.qas";
    const char *binary_path = "/tmp/igi1vm_test_image.qvm";
    const char *round_path = "/tmp/igi1vm_test_round.qas";
    const char *second_path = "/tmp/igi1vm_test_second.qvm";

    assert(igi1vm_version() != NULL);
    assert(strlen(igi1vm_version()) > 0);
    assert(strstr(igi1vm_banner(), "Project I.G.I.") != NULL);
    assert(igi1vm_init() == IGI1VM_OK);

    /* Assemble, disassemble and re-assemble a minimal program. */
    write_text(source_path, "PUSH 1234\nPUSH1\nADD\nPOP\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_decompile(binary_path, round_path, 0, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_compile(round_path, second_path, error, sizeof error) == IGI1VM_OK);

    size_t first_length = 0, second_length = 0;
    unsigned char *first = read_bytes(binary_path, &first_length);
    unsigned char *second = read_bytes(second_path, &second_length);
    assert(first_length == second_length);
    assert(memcmp(first, second, first_length) == 0);
    free(first);
    free(second);

    /* The minimal program runs to completion through the recovered VM. */
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);

    /* Floats are written in the only fixed-point form the assembler's number
       grammar accepts, at enough precision to rebuild the identical 32-bit
       value.  These are the shapes that broke a "%g"-style disassembly:
       a small value, a large value with no fraction, a negative value and the
       smallest single-precision denormal. */
    write_text(source_path,
               "PUSHF 0.00001\nBRK\nPUSHF 181059296.0\nBRK\n"
               "PUSHF -3.14159274\nBRK\nPUSHF 0.75\nBRK\n"
               "PUSHF 0.00000000000000000000000000000000000000000000140129846\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_decompile(binary_path, round_path, 0, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_compile(round_path, second_path, error, sizeof error) == IGI1VM_OK);
    first = read_bytes(binary_path, &first_length);
    second = read_bytes(second_path, &second_length);
    assert(first_length == second_length);
    assert(memcmp(first, second, first_length) == 0);
    free(first);
    free(second);

    /* A symbolic label (which the disassembler never writes but the assembler
       accepts) resolves to the instruction that follows the branch. */
    write_text(source_path, "PUSH 1\nBRA done\nBRK\ndone:\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);

    /* A script CALL is answered by the sandbox host's labelled test stub. */
    write_text(source_path, "PUSHIIB    SandboxTestStub\nCALL       ()\nPOP\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_script_native_call_count() == 1);
    assert(strcmp(igi1vm_script_runtime_mode(), "stub") == 0);

    /* A second VM session in the same process must resolve its script symbols
       against a fresh table: the command prologue restores the guest heap, so
       the previous session's symbol nodes no longer exist. */
    igi1vm_vm *repeat_session = NULL;
    igi1vm_vm_snapshot repeat_snapshot;
    for (int attempt = 0; attempt < 2; attempt++) {
        assert(igi1vm_vm_open(binary_path, &repeat_session, error,
                              sizeof error) == IGI1VM_OK);
        assert(igi1vm_vm_run(repeat_session, &repeat_snapshot, 0, error,
                             sizeof error) == IGI1VM_OK);
        assert(repeat_snapshot.stop != 0 && repeat_snapshot.error == 0);
        igi1vm_vm_close(repeat_session);
    }
    /* Many identifiers per image make the stale-node reuse deterministic:
       without a fresh symbol table the second session walks freed records. */
    char many_source[8192];
    int many_used = 0;
    for (int index = 0; index < 48; index++) {
        many_used += snprintf(many_source + many_used,
                              sizeof many_source - (size_t)many_used,
                              "PUSHIIB Stub%03d\nPOP\n", index);
    }
    snprintf(many_source + many_used, sizeof many_source - (size_t)many_used,
             "BRK\n");
    write_text(source_path, many_source);
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    for (int attempt = 0; attempt < 2; attempt++) {
        assert(igi1vm_vm_open(binary_path, &repeat_session, error,
                              sizeof error) == IGI1VM_OK);
        assert(igi1vm_vm_run(repeat_session, &repeat_snapshot, 0, error,
                             sizeof error) == IGI1VM_OK);
        assert(repeat_snapshot.stop != 0 && repeat_snapshot.error == 0);
        igi1vm_vm_close(repeat_session);
    }
    write_text(source_path, "PUSH 1\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);

    /* The single-file INI drives sections and ${IGI_GAME_PATH} expansion. */
    const char *ini_path = "/tmp/igi1vm_test_config.ini";
    write_text(ini_path,
               "[runtime]\n"
               "mode = stub\n"
               "\n"
               "[weapon]\n"
               "mode = stub\n"
               "script = ${IGI_GAME_PATH}/WEAPONS/weaponconfig.qvm\n"
               "description = test section\n");
    assert(igi1vm_ini_load(ini_path) == 1);
    assert(igi1vm_ini_has_section("weapon"));
    assert(strcmp(igi1vm_ini_get("weapon", "mode"), "stub") == 0);
    setenv("IGI_GAME_PATH", "/games/igi", 1);
    char expanded[256];
    igi1vm_ini_expand(igi1vm_ini_get("weapon", "script"), NULL, expanded,
                      sizeof expanded);
    assert(strcmp(expanded, "/games/igi/WEAPONS/weaponconfig.qvm") == 0);

    /* Inspection reports the image header. */
    assert(igi1vm_inspect(binary_path, error, sizeof error) == IGI1VM_OK);

    /* The weapon resolver reads the id and model key from the image's
       DefineWeaponType call: the id is WeaponType_Find's key and the model
       key is what WeaponType_FindByKey compares. */
    const char *weapon_source = "/tmp/igi1vm_test_weapon.qsc";
    const char *weapon_image = "/tmp/igi1vm_test_weapon.qvm";
    write_text(weapon_source,
               "DefineWeaponType(7, \"WEAPON_ID_TEST\", \"Test\", \"Test\", \"Test\", "
               "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
               "\"test_key\", \"test_second\", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);\n");
    assert(igi1vm_compile_qsc(weapon_source, weapon_image, error, sizeof error) == IGI1VM_OK);
    igi1vm_weapon_info weapon;
    error[0] = '\0';
    assert(igi1vm_resolve_weapon_id(weapon_image, &weapon, error, sizeof error) == IGI1VM_OK);
    assert(weapon.id == 7 && strcmp(weapon.key, "test_key") == 0);
    write_text(source_path, "PUSH 1\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    error[0] = '\0';
    assert(igi1vm_resolve_weapon_id(binary_path, &weapon, error, sizeof error) != IGI1VM_OK);
    assert(strstr(error, "DefineWeaponType") != NULL);

    /* Retail weapon images resolve to the values their definitions carry. */
    {
        static const struct {
            const char *relative_path;
            int id;
            const char *key;
        } retail_weapons[] = {
            { "WEAPONS/AK47/WEAPON.QVM", 5, "100_01_1" },
            { "WEAPONS/M16A2/WEAPON.QVM", 4, "108_01_1" },
            { "WEAPONS/DESERTEAGLE/WEAPON.QVM", 3, "106_01_1" },
        };
        const char *game_root = getenv("IGI_GAME_PATH");
        char default_game_root[1024];
        if (game_root == NULL || game_root[0] == '\0') {
            const char *home = getenv("HOME");
            snprintf(default_game_root, sizeof default_game_root, "%s/Downloads/IGI",
                     home != NULL ? home : "");
            game_root = default_game_root;
        }
        int checked = 0;
        for (size_t index = 0;
             index < sizeof retail_weapons / sizeof retail_weapons[0]; index++) {
            char retail_path[1600];
            snprintf(retail_path, sizeof retail_path, "%s/%s", game_root,
                     retail_weapons[index].relative_path);
            FILE *probe = fopen(retail_path, "rb");
            if (probe == NULL)
                continue;
            fclose(probe);
            error[0] = '\0';
            assert(igi1vm_resolve_weapon_id(retail_path, &weapon, error,
                                            sizeof error) == IGI1VM_OK);
            assert(weapon.id == retail_weapons[index].id);
            assert(strcmp(weapon.key, retail_weapons[index].key) == 0);
            checked++;
        }
        if (checked != 0)
            assert(checked == (int)(sizeof retail_weapons / sizeof retail_weapons[0]));
    }

    /* A live session pauses after every instruction and exposes the stack. */
    write_text(source_path, "PUSH 1234\nPUSH1\nADD\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    igi1vm_vm *session = NULL;
    igi1vm_vm_snapshot snapshot;
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_read_snapshot(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.pc == 0 && snapshot.sp == snapshot.stack_size);
    assert(snapshot.stack_depth == 0 && snapshot.stop == 0 && snapshot.error == 0);
    assert(igi1vm_vm_instruction_count(session) == 0);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stack_depth == 1 && snapshot.stack_values[0] == 1234);
    assert(snapshot.stack_types[0] == 1 && snapshot.pc > 0);
    assert(igi1vm_vm_instruction_count(session) == 1);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stack_depth == 1 && snapshot.stack_values[0] == 1235);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop != 0 && snapshot.error == 0);
    assert(igi1vm_vm_instruction_count(session) == 4);
    /* Stepping a machine that already stopped at BRK changes nothing. */
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_ARGUMENT);
    assert(igi1vm_vm_instruction_count(session) == 4);
    igi1vm_vm_close(session);

    /* A run budget pauses before BRK and leaves the session runnable. */
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_run(session, &snapshot, 2, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop == 0 && igi1vm_vm_instruction_count(session) == 2);
    assert(igi1vm_vm_run(session, &snapshot, 0, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop != 0 && igi1vm_vm_instruction_count(session) == 4);
    igi1vm_vm_close(session);

    /* A VM error reports its code and leaves the snapshot in the error state. */
    write_text(source_path, "PUSH 1\nJSR\n");
    const char *illegal_path = "/tmp/igi1vm_test_illegal.qvm";
    assert(igi1vm_compile(source_path, illegal_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_open(illegal_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_RUN);
    assert(snapshot.error == 5 && snapshot.error_pc == snapshot.pc);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_RUN);
    igi1vm_vm_close(session);

    /* Another command resets the guest heap, which invalidates a live session. */
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_ARGUMENT);
    igi1vm_vm_close(session);

    assert(igi1vm_vm_open("/tmp/igi1vm_does_not_exist.qvm", &session,
                          error, sizeof error) != IGI1VM_OK);
    assert(session == NULL);

    /* Invalid input is rejected rather than crashing. */
    assert(igi1vm_compile("/tmp/igi1vm_does_not_exist.qas", NULL,
                          error, sizeof error) != IGI1VM_OK);
    write_text(source_path, "NOT_AN_OPCODE\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) != IGI1VM_OK);

    /* Safe Mode: on when the ini leaves the key out, read from [runtime],
     * and a run folder copies the changed files at their relative layout and
     * is removed at the end. */
    {
        const char *safe_ini = "/tmp/igi1vm_test_safe_mode.ini";
        write_text(safe_ini, "[runtime]\nmode = stub\ngame_path = /tmp/game\n");
        assert(igi1vm_safe_mode_read(safe_ini) == 1);
        assert(igi1vm_safe_mode_read("/tmp/igi1vm_test_no_such.ini") == 1);
        write_text(safe_ini, "[runtime]\nsafe_mode = false\n");
        assert(igi1vm_safe_mode_read(safe_ini) == 0);
        write_text(safe_ini, "[runtime]\nsafe_mode = TRUE\n");
        assert(igi1vm_safe_mode_read(safe_ini) == 1);
        assert(igi1vm_safe_mode_parse("on") == 1 &&
               igi1vm_safe_mode_parse("off") == 0 &&
               igi1vm_safe_mode_parse("nonsense") == -1 &&
               igi1vm_safe_mode_parse(NULL) == -1);
        assert(strcmp(igi1vm_safe_mode_text(1), "on") == 0 &&
               strcmp(igi1vm_safe_mode_text(0), "off") == 0);
        remove(safe_ini);

        const char *changed_root = "/tmp/igi1vm_test_changed";
        const char *changed_weapons = "/tmp/igi1vm_test_changed/WEAPONS";
        const char *changed_ak47 = "/tmp/igi1vm_test_changed/WEAPONS/AK47";
        const char *changed_script = "/tmp/igi1vm_test_changed/WEAPONS/AK47/WEAPON.QVM";
        mkdir(changed_root, 0700);
        mkdir(changed_weapons, 0700);
        mkdir(changed_ak47, 0700);
        write_text(changed_script, "EDITED-AK47");
        char run_folder[1024];
        assert(igi1vm_safe_run_folder_create(run_folder, sizeof(run_folder)) == 1);
        assert(igi1vm_safe_run_folder_copy_tree(run_folder, changed_root) == 1);
        char staged[1200];
        snprintf(staged, sizeof(staged), "%s/WEAPONS/AK47/WEAPON.QVM", run_folder);
        size_t staged_length = 0;
        unsigned char *staged_bytes = read_bytes(staged, &staged_length);
        assert(staged_length == strlen("EDITED-AK47") &&
               memcmp(staged_bytes, "EDITED-AK47", staged_length) == 0);
        free(staged_bytes);
        igi1vm_safe_run_folder_remove(run_folder);
        assert(access(run_folder, F_OK) != 0);
        remove(changed_script);
        rmdir(changed_ak47);
        rmdir(changed_weapons);
        rmdir(changed_root);
    }

    /* The [runtime] game_path setting: validation, ini persistence and
     * precedence over the environment. */
    {
        const char *settings_ini = "/tmp/igi1vm_test_settings.ini";
        const char *install_a = "/tmp/igi1vm_test_install_a";
        const char *install_b = "/tmp/igi1vm_test_install_b";
        const char *bad_dir = "/tmp/igi1vm_test_not_an_install";
        remove(settings_ini);
        write_text(settings_ini,
                   "; keep this comment\n[weapon]\nmode = stub\nscript = weapons.qvm\n\n"
                   "[runtime]\nmode = stub\ngame_path = ${IGI_GAME_PATH}\n");
        mkdir(install_a, 0700);
        mkdir(install_b, 0700);
        mkdir(bad_dir, 0700);
        char path[1024];
        const char *install_roots[2] = { install_a, install_b };
        for (int index = 0; index < 2; index++) {
            snprintf(path, sizeof path, "%s/WEAPONS", install_roots[index]);
            mkdir(path, 0700);
            snprintf(path, sizeof path, "%s/MISSIONS", install_roots[index]);
            mkdir(path, 0700);
            snprintf(path, sizeof path, "%s/COMMON", install_roots[index]);
            mkdir(path, 0700);
            snprintf(path, sizeof path, "%s/IGI.EXE", install_roots[index]);
            write_text(path, "MZ");
        }
        char message[512] = "";
        assert(igi1vm_game_dir_valid(install_a, message, sizeof message) == 1);
        assert(igi1vm_game_dir_valid(bad_dir, message, sizeof message) == 0);
        assert(strstr(message, "IGI.EXE") != NULL);
        assert(igi1vm_game_dir_valid("/tmp/igi1vm_does_not_exist_dir", message,
                                     sizeof message) == 0);

        assert(igi1vm_settings_set_game_path(settings_ini, install_a, message,
                                             sizeof message) == 1);
        char saved[1024] = "";
        assert(igi1vm_settings_read_value(settings_ini, "runtime", "game_path",
                                          saved, sizeof saved) == 1);
        assert(strcmp(saved, install_a) == 0);
        FILE *settings_stream = fopen(settings_ini, "rb");
        assert(settings_stream != NULL);
        char settings_text[4096];
        size_t settings_length = fread(settings_text, 1, sizeof settings_text - 1,
                                       settings_stream);
        fclose(settings_stream);
        settings_text[settings_length] = '\0';
        assert(strstr(settings_text, "; keep this comment") != NULL);
        assert(strstr(settings_text, "script = weapons.qvm") != NULL);
        assert(strstr(settings_text, "game_path = ") != NULL);
        assert(strstr(settings_text, "${IGI_GAME_PATH}") == NULL);

        assert(igi1vm_settings_set_game_path(settings_ini, bad_dir, message,
                                             sizeof message) == 0);
        assert(strstr(message, "IGI.EXE") != NULL);
        assert(igi1vm_settings_read_value(settings_ini, "runtime", "game_path",
                                          saved, sizeof saved) == 1 &&
               strcmp(saved, install_a) == 0);

        setenv("IGI_GAME_PATH", install_b, 1);
        char resolved[1024] = "";
        message[0] = '\0';
        assert(igi1vm_settings_resolve_game_path(settings_ini, resolved,
                                                 sizeof resolved, message,
                                                 sizeof message) == 1);
        assert(strcmp(resolved, install_a) == 0);

        assert(igi1vm_settings_write_value(settings_ini, "runtime", "game_path",
                                           bad_dir) == 1);
        resolved[0] = '\0';
        message[0] = '\0';
        assert(igi1vm_settings_resolve_game_path(settings_ini, resolved,
                                                 sizeof resolved, message,
                                                 sizeof message) == 0);
        assert(strstr(message, "configured game path") != NULL);

        unlink(settings_ini);
        resolved[0] = '\0';
        assert(igi1vm_settings_resolve_game_path(settings_ini, resolved,
                                                 sizeof resolved, message,
                                                 sizeof message) == 1 &&
               strcmp(resolved, install_b) == 0);
        unsetenv("IGI_GAME_PATH");
        for (int index = 0; index < 2; index++) {
            snprintf(path, sizeof path, "%s/IGI.EXE", install_roots[index]);
            unlink(path);
            snprintf(path, sizeof path, "%s/WEAPONS", install_roots[index]);
            rmdir(path);
            snprintf(path, sizeof path, "%s/MISSIONS", install_roots[index]);
            rmdir(path);
            snprintf(path, sizeof path, "%s/COMMON", install_roots[index]);
            rmdir(path);
            rmdir(install_roots[index]);
        }
        rmdir(bad_dir);
    }

    printf("igi1vm unit tests passed (version %s)\n", igi1vm_version());
    return 0;
}
