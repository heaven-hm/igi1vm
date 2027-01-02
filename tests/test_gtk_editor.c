/*
 * igi1vm GTK4 editor document tests.
 *
 * These cover the non-GUI half of the GTK editor window (file loading,
 * content sniffing, QSC compile, QVM decompile, theme persistence and the
 * status-bar text) so the editor behaviour is verified without a display.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "igi1vm.h"
#include "igi1vm_ini.h"
#include "gtk_document.h"
#include "runtime_view.h"
#include "script_types.h"

static int failures;
static int checks;

#define CHECK(condition, message)                                             \
    do {                                                                      \
        checks++;                                                             \
        if (condition) {                                                      \
            printf("PASS %s\n", message);                                     \
        } else {                                                              \
            printf("FAIL %s (line %d)\n", message, __LINE__);                 \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static void write_text(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    if (stream == NULL) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(2);
    }
    fwrite(text, 1, strlen(text), stream);
    fclose(stream);
}

static char *read_text(const char *path)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return NULL;
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    char *text = (char *)malloc((size_t)size + 1);
    if (text == NULL) {
        fclose(stream);
        return NULL;
    }
    size_t got = fread(text, 1, (size_t)size, stream);
    fclose(stream);
    text[got] = '\0';
    return text;
}

static int ends_with(const char *text, const char *suffix)
{
    size_t text_length = strlen(text);
    size_t suffix_length = strlen(suffix);
    if (text_length < suffix_length)
        return 0;
    return strcmp(text + text_length - suffix_length, suffix) == 0;
}

int main(int argc, char **argv)
{
    igi1vm_init();
    const char *qsc_path = "/tmp/igi1vm_gtk_editor_sample.qsc";
    const char *qvm_path = "/tmp/igi1vm_gtk_editor_sample.qvm";
    const char *saved_path = "/tmp/igi1vm_gtk_editor_saved.qsc";
    const char *qas_path = "/tmp/igi1vm_gtk_editor_sample.qas";
    const char *qas_qvm_path = "/tmp/igi1vm_gtk_editor_sample_qas.qvm";
    const char *ini_path = "/tmp/igi1vm_gtk_editor_settings.ini";
    remove(qsc_path);
    remove(qvm_path);
    remove(saved_path);
    remove(qas_path);
    remove(qas_qvm_path);
    remove(ini_path);

    char message[IGI_GTK_MESSAGE_CHARS] = "";

    char status[128];
    igi_gtk_status_text(status, sizeof(status), 3, 12, "QSC", 22);
    CHECK(strcmp(status, "Ln 3, Col 12   UTF-8 - QSC - 22 lines") == 0,
          "status text carries line, column, language and line count");

    const char *sample_source =
        "Task_New(2001, \"HumanSoldier\", FALSE, -1);\n"
        "GOStart(0);\n";
    write_text(qsc_path, sample_source);
    CHECK(!igi_gtk_file_is_qvm_image(qsc_path),
          "a QSC source is not mistaken for a QVM image");

    IgiGtkDocument document;
    igi_gtk_document_init(&document);
    CHECK(igi_gtk_document_open(&document, qsc_path, message, sizeof(message)) == 1,
          "open reads a QSC source");
    CHECK(document.text_length == strlen(sample_source) &&
              strcmp(document.text, sample_source) == 0,
          "the editor buffer holds the file contents");
    CHECK(document.is_qsc == 1 && document.dirty == 0 && document.has_image == 0 &&
              ends_with(document.source_path, "igi1vm_gtk_editor_sample.qsc"),
          "a source document records its path and starts clean");
    CHECK(strcmp(igi_gtk_document_language_name(&document), "QSC") == 0,
          "a QSC document reports the QSC language");

    const char *edited_source =
        "Task_New(2001, \"HumanSoldier\", TRUE, 2);\n"
        "GOStart(1);\n";
    CHECK(igi_gtk_document_update_text(&document, edited_source, strlen(edited_source)) == 1 &&
              document.dirty == 1,
          "editing the buffer marks the document dirty");
    CHECK(igi_gtk_document_save(&document, saved_path, message, sizeof(message)) == 1,
          "save writes the edited buffer");
    char *saved_text = read_text(saved_path);
    CHECK(saved_text != NULL && strcmp(saved_text, edited_source) == 0 &&
              document.dirty == 0 && ends_with(document.source_path, "saved.qsc"),
          "the saved file matches the buffer and the document path follows it");
    free(saved_text);

    CHECK(igi_gtk_document_compile(&document, qvm_path, message, sizeof(message)) == 1,
          "compile turns the edited QSC buffer into a QVM image");
    CHECK(igi_gtk_file_is_qvm_image(qvm_path),
          "the compiled output starts with the LOOP magic");
    CHECK(document.has_image == 1 && document.image_path[0] != '\0' &&
              strstr(message, "instructions") != NULL,
          "compile records the image and reports its summary");
    igi1vm_image_info info;
    char info_message[IGI_GTK_MESSAGE_CHARS] = "";
    CHECK(igi1vm_read_image_info(qvm_path, &info, info_message, sizeof(info_message)) ==
                  IGI1VM_OK &&
              info.version_major == 8 && info.instruction_count > 0,
          "the compiled image parses through the public image reader");

    IgiGtkDocument reopened;
    igi_gtk_document_init(&reopened);
    CHECK(igi_gtk_document_open(&reopened, qvm_path, message, sizeof(message)) == 1,
          "opening a QVM image decompiles it into the editor");
    CHECK(reopened.is_qsc == 1 && reopened.has_image == 1 &&
              strcmp(reopened.image_path, qvm_path) == 0 &&
              ends_with(reopened.source_path, ".qsc") &&
              strstr(reopened.text, "Task_New") != NULL,
          "a LOOP image opens as QSC text and remembers its image path");
    igi_gtk_document_release(&reopened);

    const char *assembly_source = "PUSH 1234\nPUSH1\nADD\nPOP\nBRK\n";
    write_text(qas_path, assembly_source);
    IgiGtkDocument assembly;
    igi_gtk_document_init(&assembly);
    CHECK(igi_gtk_document_open(&assembly, qas_path, message, sizeof(message)) == 1 &&
              assembly.is_qsc == 0 &&
              strcmp(igi_gtk_document_language_name(&assembly), "QVM assembly") == 0,
          "a .qas file opens as QVM assembly");
    CHECK(igi_gtk_document_compile(&assembly, qas_qvm_path, message, sizeof(message)) == 1 &&
              igi_gtk_file_is_qvm_image(qas_qvm_path),
          "compile assembles a QVM assembly buffer");
    igi_gtk_document_release(&assembly);

    IgiGtkDocument missing;
    igi_gtk_document_init(&missing);
    message[0] = '\0';
    CHECK(igi_gtk_document_open(&missing, "/tmp/igi1vm_gtk_editor_missing.qsc",
                                message, sizeof(message)) == 0 &&
              message[0] != '\0',
          "opening a missing file fails with a message");
    igi_gtk_document_release(&missing);

    const char *resource_path = "/tmp/igi1vm_gtk_editor_LEVEL1.RES";
    const char *control_path = "/tmp/igi1vm_gtk_editor_control.bin";
    remove(resource_path);
    remove(control_path);
    {
        const unsigned char resource_header[] = {
            'I', 'L', 'F', 'F', ' ', 0xaa, 0x65, 0x00, 0x04, 0x00, 0x00, 0x00,
        };
        FILE *stream = fopen(resource_path, "wb");
        if (stream == NULL) {
            fprintf(stderr, "cannot write %s\n", resource_path);
            exit(2);
        }
        fwrite(resource_header, 1, sizeof(resource_header), stream);
        fclose(stream);
    }
    CHECK(igi_gtk_file_is_binary(resource_path),
          "an ILFF resource header marks a file as binary");
    IgiGtkDocument resource;
    igi_gtk_document_init(&resource);
    message[0] = '\0';
    CHECK(igi_gtk_document_open(&resource, resource_path, message,
                                sizeof(message)) == 0 &&
              resource.text == NULL && resource.text_length == 0 &&
              resource.source_path[0] == '\0',
          "a binary resource is refused and stays out of the script document");
    CHECK(strstr(message, "binary resource") != NULL &&
              strstr(message, "LEVEL1.RES") != NULL,
          "the refusal message names the file as a binary resource");
    igi_gtk_document_release(&resource);

    {
        const char nul_sample[] = "Task_New(1, 2);\0GOStart(0);\n";
        FILE *stream = fopen(control_path, "wb");
        if (stream == NULL) {
            fprintf(stderr, "cannot write %s\n", control_path);
            exit(2);
        }
        fwrite(nul_sample, 1, sizeof(nul_sample) - 1, stream);
        fclose(stream);
    }
    CHECK(igi_gtk_file_is_binary(control_path),
          "a NUL byte marks a file as binary without any container magic");
    {
        unsigned char control_sample[64];
        for (size_t index = 0; index < sizeof(control_sample); index++)
            control_sample[index] = 0x01;
        FILE *stream = fopen(control_path, "wb");
        if (stream == NULL) {
            fprintf(stderr, "cannot write %s\n", control_path);
            exit(2);
        }
        fwrite(control_sample, 1, sizeof(control_sample), stream);
        fclose(stream);
    }
    CHECK(igi_gtk_file_is_binary(control_path),
          "a sample that is mostly control bytes is treated as binary");

    IgiGtkDocument prior;
    igi_gtk_document_init(&prior);
    CHECK(igi_gtk_document_open(&prior, qsc_path, message, sizeof(message)) == 1,
          "a text document opens before the binary refusal");
    CHECK(igi_gtk_document_open(&prior, resource_path, message,
                                sizeof(message)) == 0 &&
              prior.text != NULL && strcmp(prior.text, sample_source) == 0 &&
              ends_with(prior.source_path, "igi1vm_gtk_editor_sample.qsc"),
          "a refused binary keeps the open document's text and path");
    igi_gtk_document_release(&prior);

    CHECK(igi_gtk_document_refuse_binary(qvm_path, message, sizeof(message)) == 0,
          "a LOOP QVM image is not refused by the binary guard");
    remove(resource_path);
    remove(control_path);

    IgiGtkDocument unnamed;
    igi_gtk_document_init(&unnamed);
    igi_gtk_document_update_text(&unnamed, "GOStart(0);\n", 12);
    message[0] = '\0';
    const char *temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0')
        temp_dir = "/tmp";
    CHECK(igi_gtk_document_compile(&unnamed, NULL, message, sizeof(message)) == 1 &&
              strncmp(unnamed.image_path, temp_dir, strlen(temp_dir)) == 0,
          "compiling an unnamed document writes its image to scratch, not beside a source");
    igi_gtk_document_release(&unnamed);
    igi_gtk_document_release(&document);

    remove(ini_path);
    CHECK(strcmp(igi_gtk_settings_load_theme(), "light") == 0,
          "the default theme is light when no setting is saved");
    write_text(ini_path, "[weapon]\nscript = weapons.qvm\n\n[gui]\ntheme = dark\nkeep = yes\n");
    setenv("IGI1VM_INI", ini_path, 1);
    CHECK(strcmp(igi_gtk_settings_load_theme(), "dark") == 0,
          "the persisted dark theme is read back");
    CHECK(igi_gtk_settings_save_theme("light") == 1 &&
              strcmp(igi_gtk_settings_load_theme(), "light") == 0,
          "saving the light theme persists it");
    char *settings_text = read_text(ini_path);
    CHECK(settings_text != NULL && strstr(settings_text, "[weapon]") != NULL &&
              strstr(settings_text, "script = weapons.qvm") != NULL &&
              strstr(settings_text, "keep = yes") != NULL &&
              strstr(settings_text, "theme = light") != NULL &&
              strstr(settings_text, "theme = dark") == NULL,
          "saving a theme preserves the other sections and keys");
    free(settings_text);
    CHECK(igi_gtk_settings_save_theme("dark") == 1 &&
              strcmp(igi_gtk_settings_load_theme(), "dark") == 0,
          "saving the dark theme switches it back");

    write_text(ini_path, "[weapon]\nscript = weapons.qvm\n");
    CHECK(igi_gtk_settings_save_theme("light") == 1 &&
              strcmp(igi_gtk_settings_load_theme(), "light") == 0,
          "a settings file without a [gui] section gains one");
    settings_text = read_text(ini_path);
    CHECK(settings_text != NULL && strstr(settings_text, "[weapon]") != NULL &&
              strstr(settings_text, "[gui]") != NULL &&
              strstr(settings_text, "theme = light") != NULL,
          "the appended [gui] section keeps the existing sections");
    free(settings_text);

    IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
    char ini_value[IGI_GTK_INI_VALUE_CHARS] = "";
    write_text(ini_path, "[gui]\ntheme = dark\nframe = /tmp/frame.png\n\n[weapon]\nscript = weapons.qvm\n");
    int row_count = igi_gtk_settings_read_rows(ini_path, rows,
                                               (int)(sizeof(rows) / sizeof(rows[0])));
    CHECK(row_count == 3 && strcmp(rows[0].section, "gui") == 0 &&
              strcmp(rows[0].key, "theme") == 0 &&
              strcmp(rows[0].value, "dark") == 0 &&
              strcmp(rows[1].key, "frame") == 0 &&
              strcmp(rows[1].value, "/tmp/frame.png") == 0 &&
              strcmp(rows[2].section, "weapon") == 0 &&
              strcmp(rows[2].key, "script") == 0,
          "the settings reader enumerates every section and key fresh from disk");
    CHECK(igi_gtk_settings_read_rows("/tmp/igi1vm_gtk_editor_missing.ini", rows,
                                     (int)(sizeof(rows) / sizeof(rows[0]))) == 0 &&
              igi_gtk_settings_read_value("/tmp/igi1vm_gtk_editor_missing.ini",
                                          "gui", "frame", ini_value,
                                          sizeof(ini_value)) == 0,
          "a missing ini file has no rows or values");
    CHECK(igi_gtk_settings_read_value(ini_path, "gui", "frame", ini_value,
                                      sizeof(ini_value)) == 1 &&
              strcmp(ini_value, "/tmp/frame.png") == 0,
          "a frame path is read back from [gui]");
    CHECK(igi_gtk_settings_write_value(ini_path, "gui", "frame", "/tmp/other.png") == 1 &&
              igi_gtk_settings_read_value(ini_path, "gui", "frame", ini_value,
                                          sizeof(ini_value)) == 1 &&
              strcmp(ini_value, "/tmp/other.png") == 0,
          "writing an existing key updates it in the same file");
    settings_text = read_text(ini_path);
    CHECK(settings_text != NULL && strstr(settings_text, "theme = dark") != NULL &&
              strstr(settings_text, "script = weapons.qvm") != NULL &&
              strstr(settings_text, "/tmp/frame.png") == NULL,
          "writing a key preserves the other sections and keys");
    free(settings_text);
    CHECK(igi_gtk_settings_write_value(ini_path, "preview", "enabled", "true") == 1 &&
              igi_gtk_settings_read_value(ini_path, "preview", "enabled", ini_value,
                                          sizeof(ini_value)) == 1 &&
              strcmp(ini_value, "true") == 0,
          "writing a key in a missing section appends the section");
    settings_text = read_text(ini_path);
    CHECK(settings_text != NULL && strstr(settings_text, "[preview]") != NULL &&
              strstr(settings_text, "enabled = true") != NULL &&
              strstr(settings_text, "script = weapons.qvm") != NULL,
          "an appended section keeps the existing file contents");
    free(settings_text);

    write_text(ini_path, "[weapon]\nmode = stub\nscript = guns.qvm\n"
                         "description = Guns.\n\n[ui]\nmode = stub\n");
    CHECK(igi_gtk_settings_write_value(ini_path, "weapon", "script", "rifles.qvm") == 1,
          "writing the middle key of a section updates it");
    settings_text = read_text(ini_path);
    const char *mode_line = settings_text != NULL ? strstr(settings_text, "mode = stub") : NULL;
    const char *script_line = settings_text != NULL ? strstr(settings_text, "script = rifles.qvm") : NULL;
    const char *description_line = settings_text != NULL ? strstr(settings_text, "description = Guns.") : NULL;
    CHECK(mode_line != NULL && script_line != NULL && description_line != NULL &&
              mode_line < script_line && script_line < description_line,
          "writing a key keeps its position inside its section");
    free(settings_text);

    const char *bad_qas_path = "/tmp/igi1vm_gtk_editor_bad.qas";
    const char *bad_qas_qvm = "/tmp/igi1vm_gtk_editor_bad_qas.qvm";
    const char *bad_qsc_path = "/tmp/igi1vm_gtk_editor_bad.qsc";
    const char *bad_qsc_qvm = "/tmp/igi1vm_gtk_editor_bad_qsc.qvm";
    remove(bad_qas_path);
    remove(bad_qas_qvm);
    remove(bad_qsc_path);
    remove(bad_qsc_qvm);
    const char *bad_buffers[] = {
        "PUSH\n",
        "FROBNICATE 1\nPUSH1\nBRK\n",
        "POP NOPE\nBRK\n",
    };
    int malformed_count = (int)(sizeof(bad_buffers) / sizeof(bad_buffers[0]));
    for (int index = 0; index < malformed_count; index++) {
        write_text(bad_qas_path, bad_buffers[index]);
        IgiGtkDocument bad_assembly;
        igi_gtk_document_init(&bad_assembly);
        CHECK(igi_gtk_document_open(&bad_assembly, bad_qas_path, message,
                                    sizeof(message)) == 1,
              "a malformed QAS script still opens in the editor");
        message[0] = '\0';
        CHECK(igi_gtk_document_compile(&bad_assembly, bad_qas_qvm, message,
                                       sizeof(message)) == 0 &&
                  message[0] != '\0' && bad_assembly.has_image == 0,
              "compiling a malformed QAS script fails with a message and no image");
        igi_gtk_document_release(&bad_assembly);
        remove(bad_qas_qvm);
    }
    const char *loose_buffers[] = {
        "",
        "PUSH 99999999999999999999\nBRK\n",
    };
    for (int index = 0; index < 2; index++) {
        write_text(bad_qas_path, loose_buffers[index]);
        IgiGtkDocument loose_assembly;
        igi_gtk_document_init(&loose_assembly);
        CHECK(igi_gtk_document_open(&loose_assembly, bad_qas_path, message,
                                    sizeof(message)) == 1,
              "an empty or oversized QAS script still opens in the editor");
        message[0] = '\0';
        int compiled = igi_gtk_document_compile(&loose_assembly, bad_qas_qvm,
                                                message, sizeof(message));
        CHECK(message[0] != '\0' &&
                  ((compiled == 1 && loose_assembly.has_image == 1) ||
                   (compiled == 0 && loose_assembly.has_image == 0)),
              "compiling an empty or oversized QAS script reports a consistent result");
        igi_gtk_document_release(&loose_assembly);
        remove(bad_qas_qvm);
    }
    const char *bad_qsc_buffers[] = {
        "Task_New(2001, \"unterminated",
        "This_Is_Not_A_Function(;\n",
    };
    int bad_qsc_count = (int)(sizeof(bad_qsc_buffers) / sizeof(bad_qsc_buffers[0]));
    for (int index = 0; index < bad_qsc_count; index++) {
        write_text(bad_qsc_path, bad_qsc_buffers[index]);
        IgiGtkDocument bad_source;
        igi_gtk_document_init(&bad_source);
        CHECK(igi_gtk_document_open(&bad_source, bad_qsc_path, message,
                                    sizeof(message)) == 1,
              "a malformed QSC script still opens in the editor");
        message[0] = '\0';
        CHECK(igi_gtk_document_compile(&bad_source, bad_qsc_qvm, message,
                                       sizeof(message)) == 0 &&
                  message[0] != '\0' && bad_source.has_image == 0,
              "compiling a malformed QSC script fails with a message and no image");
        igi_gtk_document_release(&bad_source);
        remove(bad_qsc_qvm);
    }
    write_text(bad_qsc_path, "");
    IgiGtkDocument empty_source;
    igi_gtk_document_init(&empty_source);
    CHECK(igi_gtk_document_open(&empty_source, bad_qsc_path, message,
                                sizeof(message)) == 1,
          "an empty QSC script still opens in the editor");
    message[0] = '\0';
    int empty_compiled = igi_gtk_document_compile(&empty_source, bad_qsc_qvm,
                                                  message, sizeof(message));
    CHECK(message[0] != '\0' &&
              ((empty_compiled == 1 && empty_source.has_image == 1) ||
               (empty_compiled == 0 && empty_source.has_image == 0)),
          "compiling an empty QSC script reports a consistent result");
    igi_gtk_document_release(&empty_source);
    remove(bad_qsc_qvm);
    remove(bad_qas_path);
    remove(bad_qas_qvm);
    remove(bad_qsc_path);
    remove(bad_qsc_qvm);

    CHECK(igi_script_type_for_path("/games/IGI/WEAPONS/AK47/WEAPON.QVM") == 0 &&
              strcmp(igi_script_type_at(0)->kind, "hud") == 0,
          "a weapon script is auto-detected as Weapon (HUD view)");
    CHECK(igi_script_type_for_path("/games/IGI/COMMON/SOUNDS/SOUNDS.QVM") == 1 &&
              strcmp(igi_script_type_at(1)->kind, "sound") == 0,
          "a sounds script is auto-detected as Sound");
    CHECK(igi_script_type_for_path("/games/IGI/config.qvm") == 7,
          "config.qvm is auto-detected as Config");
    CHECK(igi_script_type_for_path("/games/IGI/MISSIONS/location0/LEVEL12/MISSION.QVM") == 6 &&
              strcmp(igi_script_type_at(6)->kind, "level") == 0,
          "a level mission script is auto-detected as Map/Level (level view)");
    CHECK(igi_script_type_for_path(
              "/games/IGI/MISSIONS/location0/LEVEL1/physicsobj/CARS/cutscene_truck/CAR.QVM") == 10 &&
              strcmp(igi_script_type_at(10)->kind, "vehicle") == 0,
          "a vehicle script is auto-detected as Vehicle");
    CHECK(igi_script_type_for_path("/games/IGI/humanplayer/humanplayer.qvm") == 4,
          "a human script is auto-detected as Human");
    CHECK(igi_script_type_for_path("/games/IGI/COMMON/AI/SETTINGS.QVM") == 2,
          "an AI script is auto-detected as AI");
    CHECK(igi_script_type_for_path("/tmp/unknown.qvm") == igi_script_type_count() - 1,
          "an unknown script falls back to Script/misc");
    CHECK(igi_script_kind_count() == 10 &&
              igi_script_kind_at(igi_script_kind_count() - 1) != NULL,
          "the Settings kind list carries the section kinds");
    CHECK(igi_script_type_for_kind("status") >= 0 &&
              strcmp(igi_script_type_at(igi_script_type_for_kind("status"))->kind,
                     "status") == 0,
          "a Status script type selects the status message kind");
    {
        int all_kinds_listed = 1;
        for (int index = 0; index < igi_script_kind_count(); index++) {
            const char *kind = igi_script_kind_at(index);
            if (kind == NULL || igi_runtime_kind_find(kind) == NULL)
                all_kinds_listed = 0;
        }
        CHECK(all_kinds_listed,
              "the script type kinds are the runtime's kind catalog");
        CHECK(igi_runtime_kind_keys("human") != NULL &&
                  igi_runtime_kind_keys("human")[0] != NULL &&
                  igi_runtime_kind_keys("status") != NULL &&
                  igi_runtime_kind_keys("nonsense") == NULL,
              "a kind names the keys it needs");
    }
    {
        int types_dispatch = 1;
        for (int index = 0; index < igi_script_type_count(); index++) {
            const IgiScriptType *type = igi_script_type_at(index);
            if (type == NULL || igi_runtime_kind_find(type->kind) == NULL)
                types_dispatch = 0;
        }
        CHECK(types_dispatch,
              "every script type selects a kind the runtime dispatches");
    }

    const char *rt_ini_path = "/tmp/igi1vm_gtk_runtime.ini";
    const char *rt_game_dir = "/tmp/igi1vm_gtk_game";
    const char *rt_compiled = "/tmp/igi1vm_gtk_compiled.qvm";
    write_text(rt_ini_path,
               "[hud]\nkind = hud\nweapon = 5\n\n[runtime]\ngame_path = ${IGI_GAME_PATH}\n");
    char rt_section[64] = "";
    CHECK(igi_runtime_find_section_kind(rt_ini_path, "hud", rt_section,
                                        sizeof(rt_section)) == 1 &&
              strcmp(rt_section, "hud") == 0,
          "the runtime section is found by its kind key");
    mkdir(rt_game_dir, 0700);
    char rt_weapons[IGI_GTK_PATH_CHARS];
    snprintf(rt_weapons, sizeof(rt_weapons), "%s/WEAPONS", rt_game_dir);
    mkdir(rt_weapons, 0700);
    char rt_ak47[IGI_GTK_PATH_CHARS];
    snprintf(rt_ak47, sizeof(rt_ak47), "%s/WEAPONS/AK47", rt_game_dir);
    mkdir(rt_ak47, 0700);
    char rt_missions[IGI_GTK_PATH_CHARS];
    snprintf(rt_missions, sizeof(rt_missions), "%s/MISSIONS", rt_game_dir);
    mkdir(rt_missions, 0700);
    char rt_common[IGI_GTK_PATH_CHARS];
    snprintf(rt_common, sizeof(rt_common), "%s/COMMON", rt_game_dir);
    mkdir(rt_common, 0700);
    char rt_exe[IGI_GTK_PATH_CHARS];
    snprintf(rt_exe, sizeof(rt_exe), "%s/IGI.EXE", rt_game_dir);
    write_text(rt_exe, "MZ");
    write_text(rt_compiled, "LOOP-COMPILED-IMAGE");
    setenv("IGI_GAME_PATH", rt_game_dir, 1);
    char rt_dir[IGI_GTK_PATH_CHARS] = "";
    char rt_message[IGI_GTK_MESSAGE_CHARS] = "";
    CHECK(igi_runtime_game_dir(rt_ini_path, rt_dir, sizeof(rt_dir), rt_message,
                               sizeof(rt_message)) == 1 &&
              strcmp(rt_dir, rt_game_dir) == 0,
          "the game folder resolves from IGI_GAME_PATH");

    /* The [runtime] game_path setting wins over the environment, persists in
     * the ini, and a folder without the game is reported, not used. */
    char rt_setting_ini[IGI_GTK_PATH_CHARS];
    snprintf(rt_setting_ini, sizeof(rt_setting_ini),
             "/tmp/igi1vm_gtk_setting_game.ini");
    remove(rt_setting_ini);
    CHECK(igi1vm_settings_set_game_path(rt_setting_ini, rt_game_dir, rt_message,
                                        sizeof(rt_message)) == 1,
          "a valid IGI folder is accepted as the game path setting");
    char rt_saved[IGI_GTK_PATH_CHARS] = "";
    CHECK(igi1vm_settings_read_value(rt_setting_ini, "runtime", "game_path",
                                     rt_saved, sizeof(rt_saved)) == 1 &&
              strcmp(rt_saved, rt_game_dir) == 0,
          "the game path setting persists in igi1vm.ini");
    CHECK(igi1vm_settings_set_game_path(rt_setting_ini, "/tmp", rt_message,
                                        sizeof(rt_message)) == 0 &&
              strstr(rt_message, "IGI.EXE") != NULL,
          "a folder without IGI.EXE is refused with a clear reason");
    CHECK(igi1vm_settings_read_value(rt_setting_ini, "runtime", "game_path",
                                     rt_saved, sizeof(rt_saved)) == 1 &&
              strcmp(rt_saved, rt_game_dir) == 0,
          "a refused folder leaves the saved setting untouched");

    char rt_other_dir[IGI_GTK_PATH_CHARS];
    snprintf(rt_other_dir, sizeof(rt_other_dir), "/tmp/igi1vm_gtk_other_game");
    mkdir(rt_other_dir, 0700);
    char rt_other_weapons[IGI_GTK_PATH_CHARS];
    snprintf(rt_other_weapons, sizeof(rt_other_weapons), "%s/WEAPONS",
             rt_other_dir);
    mkdir(rt_other_weapons, 0700);
    char rt_other_missions[IGI_GTK_PATH_CHARS];
    snprintf(rt_other_missions, sizeof(rt_other_missions), "%s/MISSIONS",
             rt_other_dir);
    mkdir(rt_other_missions, 0700);
    char rt_other_common[IGI_GTK_PATH_CHARS];
    snprintf(rt_other_common, sizeof(rt_other_common), "%s/COMMON",
             rt_other_dir);
    mkdir(rt_other_common, 0700);
    char rt_other_exe[IGI_GTK_PATH_CHARS];
    snprintf(rt_other_exe, sizeof(rt_other_exe), "%s/IGI.EXE", rt_other_dir);
    write_text(rt_other_exe, "MZ");
    setenv("IGI_GAME_PATH", rt_other_dir, 1);
    rt_dir[0] = '\0';
    CHECK(igi_runtime_game_dir(rt_setting_ini, rt_dir, sizeof(rt_dir),
                               rt_message, sizeof(rt_message)) == 1 &&
              strcmp(rt_dir, rt_game_dir) == 0,
          "the ini game_path setting resolves ahead of IGI_GAME_PATH");
    write_text(rt_setting_ini, "[runtime]\ngame_path = /tmp\n");
    rt_dir[0] = '\0';
    rt_message[0] = '\0';
    CHECK(igi_runtime_game_dir(rt_setting_ini, rt_dir, sizeof(rt_dir),
                               rt_message, sizeof(rt_message)) == 0 &&
              strstr(rt_message, "IGI.EXE") != NULL,
          "a configured folder that is not an IGI install is reported, not replaced by the environment");
    remove(rt_setting_ini);
    remove(rt_other_exe);
    rmdir(rt_other_common);
    rmdir(rt_other_missions);
    rmdir(rt_other_weapons);
    rmdir(rt_other_dir);
    setenv("IGI_GAME_PATH", rt_game_dir, 1);
    char rt_shadow[IGI_GTK_PATH_CHARS];
    CHECK(igi_runtime_make_shadow(rt_shadow, sizeof(rt_shadow)) == 1,
          "a shadow directory can be created");
    char rt_origin[IGI_GTK_PATH_CHARS];
    snprintf(rt_origin, sizeof(rt_origin), "%s/WEAPONS/AK47/WEAPON.QVM", rt_game_dir);
    char rt_relative[IGI_GTK_PATH_CHARS] = "";
    CHECK(igi_runtime_prepare_shadow(rt_game_dir, rt_origin, rt_compiled,
                                     rt_shadow, rt_relative, sizeof(rt_relative),
                                     rt_message, sizeof(rt_message)) == 1 &&
              strcmp(rt_relative, "WEAPONS/AK47/WEAPON.QVM") == 0,
          "the edited image is staged at its game-relative path in the shadow");
    char rt_shadow_file[IGI_GTK_PATH_CHARS];
    snprintf(rt_shadow_file, sizeof(rt_shadow_file), "%s/%s", rt_shadow,
             rt_relative);
    char *rt_shadow_text = read_text(rt_shadow_file);
    CHECK(rt_shadow_text != NULL &&
              strcmp(rt_shadow_text, "LOOP-COMPILED-IMAGE") == 0,
          "the shadow copy holds the compiled image");
    free(rt_shadow_text);
    char rt_qsc_origin[IGI_GTK_PATH_CHARS];
    snprintf(rt_qsc_origin, sizeof(rt_qsc_origin), "%s/WEAPONS/AK47/WEAPON.QSC",
             rt_game_dir);
    CHECK(igi_runtime_prepare_shadow(rt_game_dir, rt_qsc_origin, rt_compiled,
                                     rt_shadow, rt_relative, sizeof(rt_relative),
                                     rt_message, sizeof(rt_message)) == 1 &&
              strcmp(rt_relative, "WEAPONS/AK47/WEAPON.QVM") == 0,
          "a .qsc source maps to its .qvm game path in the shadow");
    /* Safe Mode: on when [runtime] leaves the key out, written to the same ini
     * as true/false, and the staged copy of the changed files is removed when
     * the run ends. */
    {
        const char *safe_ini = "/tmp/igi1vm_gtk_safe_mode.ini";
        write_text(safe_ini, "[runtime]\nmode = stub\ngame_path = ${IGI_GAME_PATH}\n");
        CHECK(igi_runtime_safe_mode(safe_ini) == 1,
              "Safe Mode is on when the ini sets no safe_mode key");
        CHECK(igi_runtime_set_safe_mode(safe_ini, 0) == 1 &&
                  igi_runtime_safe_mode(safe_ini) == 0,
              "Safe Mode off is written to [runtime] safe_mode");
        char *safe_text = read_text(safe_ini);
        CHECK(safe_text != NULL && strstr(safe_text, "safe_mode = false") != NULL &&
                  strstr(safe_text, "game_path = ${IGI_GAME_PATH}") != NULL,
              "the Safe Mode write keeps the other [runtime] keys");
        free(safe_text);
        CHECK(igi_runtime_set_safe_mode(safe_ini, 1) == 1 &&
                  igi_runtime_safe_mode(safe_ini) == 1,
              "Safe Mode on is written to [runtime] safe_mode");
        char safe_stage[IGI_GTK_PATH_CHARS];
        CHECK(igi_runtime_make_shadow(safe_stage, sizeof(safe_stage)) == 1,
              "the changed-file staging folder is created for the run");
        char safe_relative[IGI_GTK_PATH_CHARS] = "";
        CHECK(igi_runtime_prepare_shadow(rt_game_dir, rt_origin, rt_compiled,
                                         safe_stage, safe_relative,
                                         sizeof(safe_relative), rt_message,
                                         sizeof(rt_message)) == 1,
              "the changed file is copied into the staging folder at its game-relative path");
        igi_runtime_remove_shadow(safe_stage);
        CHECK(access(safe_stage, F_OK) != 0,
              "the staging folder is removed when the run ends");
        remove(safe_ini);
    }

    unsetenv("IGI_GAME_PATH");
    write_text(ini_path, "[weapon]\nscript = weapons.qvm\n");
    setenv("IGI1VM_INI", ini_path, 1);
    remove(rt_ini_path);
    remove(rt_compiled);
    char rt_cleanup[IGI_GTK_PATH_CHARS];
    snprintf(rt_cleanup, sizeof(rt_cleanup), "%s/WEAPONS/AK47/WEAPON.QVM", rt_shadow);
    remove(rt_cleanup);
    snprintf(rt_cleanup, sizeof(rt_cleanup), "%s/WEAPONS/AK47", rt_shadow);
    rmdir(rt_cleanup);
    snprintf(rt_cleanup, sizeof(rt_cleanup), "%s/WEAPONS", rt_shadow);
    rmdir(rt_cleanup);
    rmdir(rt_shadow);
    rmdir(rt_ak47);
    rmdir(rt_weapons);
    rmdir(rt_missions);
    rmdir(rt_common);
    remove(rt_exe);
    rmdir(rt_game_dir);

    /* Section kinds: the catalog lists every kind the runtime knows, and a
     * section of any kind can be added or switched in the same igi1vm.ini. */
    const char *kinds_ini = "/tmp/igi1vm_gtk_section_kinds.ini";
    remove(kinds_ini);
    CHECK(igi_runtime_kind_count() >= 7,
          "the runtime catalog lists every section kind");
    int saw_model = 0;
    int saw_human = 0;
    int saw_hud = 0;
    int saw_sound = 0;
    int saw_script = 0;
    int saw_game = 0;
    int saw_status = 0;
    int saw_menu = 0;
    int labels_present = 1;
    for (int index = 0; index < igi_runtime_kind_count(); index++) {
        const IgiRuntimeKind *kind = igi_runtime_kind_at(index);
        if (kind == NULL || kind->kind == NULL || kind->label == NULL ||
            kind->label[0] == '\0') {
            labels_present = 0;
            continue;
        }
        if (strcmp(kind->kind, "model") == 0)
            saw_model = 1;
        else if (strcmp(kind->kind, "human") == 0)
            saw_human = 1;
        else if (strcmp(kind->kind, "hud") == 0)
            saw_hud = 1;
        else if (strcmp(kind->kind, "sound") == 0)
            saw_sound = 1;
        else if (strcmp(kind->kind, "script") == 0)
            saw_script = 1;
        else if (strcmp(kind->kind, "game") == 0)
            saw_game = 1;
        else if (strcmp(kind->kind, "status") == 0)
            saw_status = 1;
        else if (strcmp(kind->kind, "menu") == 0)
            saw_menu = 1;
    }
    CHECK(saw_model && saw_human && saw_hud && saw_sound && saw_script &&
              saw_game && saw_status && saw_menu,
          "the catalog carries every kind the runtime dispatches");
    CHECK(labels_present, "every section kind has a non-empty label");
    CHECK(igi_runtime_kind_find("nonsense") == NULL &&
              igi_runtime_kind_find("hud") != NULL,
          "an unknown kind is not in the catalog");
    CHECK(igi_runtime_kind_find("level") != NULL &&
              igi_runtime_kind_find("vehicle") != NULL &&
              igi_runtime_kind_find("config") == NULL,
          "the catalog lists the level kind and no kind the runtime would only present as its model default");
    CHECK(igi_runtime_kind_is_playable("game") == 1 &&
              igi_runtime_kind_is_playable("hud") == 0 &&
              igi_runtime_kind_is_playable(NULL) == 0,
          "the playable kind runs without a frame budget, viewer kinds capture");
    CHECK(igi_runtime_viewer_frames_for_kind("status") == 120 &&
              igi_runtime_viewer_frames_for_kind("hud") == 2 &&
              igi_runtime_viewer_frames_for_kind("model") == 2,
          "the status kind captures enough frames for its message to show");
    CHECK(igi_runtime_kind_at(-1) == NULL &&
              igi_runtime_kind_at(igi_runtime_kind_count()) == NULL,
          "out-of-range kind indexes return NULL");

    write_text(kinds_ini,
               "[weapon]\nmode = stub\nscript = weapons.qvm\n\n"
               "[runtime]\nmode = stub\ngame_path = ${IGI_GAME_PATH}\n");
    char ensured[IGI_GTK_INI_SECTION_CHARS] = "";
    CHECK(igi_runtime_section_ensure(kinds_ini, "sound", ensured,
                                     sizeof(ensured)) == 1 &&
              strcmp(ensured, "sound") == 0,
          "a missing section kind is added under its kind name");
    char *kinds_text = read_text(kinds_ini);
    CHECK(kinds_text != NULL && strstr(kinds_text, "[sound]") != NULL &&
              strstr(kinds_text, "kind = sound") != NULL &&
              strstr(kinds_text, "script = weapons.qvm") != NULL &&
              strstr(kinds_text, "game_path = ${IGI_GAME_PATH}") != NULL,
          "adding a section kind keeps the other sections and keys");
    free(kinds_text);
    CHECK(igi_runtime_section_ensure(kinds_ini, "sound", ensured,
                                     sizeof(ensured)) == 1 &&
              strcmp(ensured, "sound") == 0,
          "ensuring an existing kind reuses its section");
    kinds_text = read_text(kinds_ini);
    int sound_sections = 0;
    if (kinds_text != NULL) {
        for (const char *scan = kinds_text;
             (scan = strstr(scan, "[sound]")) != NULL; scan++)
            sound_sections++;
    }
    CHECK(sound_sections == 1, "ensuring the same kind twice adds one section");
    free(kinds_text);

    write_text(kinds_ini,
               "[sound]\nmode = stub\nscript = sounds.qvm\n\n[runtime]\nmode = stub\n");
    CHECK(igi_runtime_section_ensure(kinds_ini, "sound", ensured,
                                     sizeof(ensured)) == 1 &&
              strcmp(ensured, "sound-viewer") == 0,
          "a taken section name gets a viewer section instead");
    kinds_text = read_text(kinds_ini);
    CHECK(kinds_text != NULL && strstr(kinds_text, "script = sounds.qvm") != NULL &&
              strstr(kinds_text, "[sound-viewer]") != NULL &&
              strstr(kinds_text, "kind = sound") != NULL,
          "the existing section of that name keeps its keys");
    free(kinds_text);

    write_text(kinds_ini,
               "[hud]\nkind = hud\nweapon = 5\nmag = 120\n\ndescription = HUD.\n\n"
               "[weapon]\nmode = stub\n");
    CHECK(igi_runtime_section_switch(kinds_ini, "hud", "human") == 1,
          "a section's kind switches to another kind the runtime knows");
    char switched_kind[IGI_GTK_INI_VALUE_CHARS] = "";
    kinds_text = read_text(kinds_ini);
    CHECK(igi_gtk_settings_read_value(kinds_ini, "hud", "kind", switched_kind,
                                      sizeof(switched_kind)) == 1 &&
              strcmp(switched_kind, "human") == 0,
          "the switched kind is written to the same ini");
    CHECK(kinds_text != NULL && strstr(kinds_text, "weapon = 5") != NULL &&
              strstr(kinds_text, "mag = 120") != NULL &&
              strstr(kinds_text, "mode = stub") != NULL &&
              strstr(kinds_text, "kind = human") != NULL &&
              strstr(kinds_text, "kind = hud") == NULL,
          "switching a kind keeps the section's other keys and the file's other sections");
    free(kinds_text);
    CHECK(igi_runtime_section_switch(kinds_ini, "hud", "nonsense") == 0,
          "a kind the runtime does not know is refused");
    CHECK(igi_runtime_section_activate(kinds_ini, "hud") == 1,
          "a section is switched to active in [runtime]");
    char active_value[IGI_GTK_INI_VALUE_CHARS] = "";
    CHECK(igi_gtk_settings_read_value(kinds_ini, "runtime", "active", active_value,
                                      sizeof(active_value)) == 1 &&
              strcmp(active_value, "hud") == 0,
          "the active section is written to the same ini");
    CHECK(igi_gtk_settings_read_value(kinds_ini, "weapon", "mode", active_value,
                                      sizeof(active_value)) == 1 &&
              strcmp(active_value, "stub") == 0,
          "switching the active section keeps the other sections");
    remove(kinds_ini);

    {
        const char *weapon_qsc = "/tmp/igi1vm_gtk_run_weapon.qsc";
        const char *weapon_qvm = "/tmp/igi1vm_gtk_run_weapon.qvm";
        const char *plain_qsc = "/tmp/igi1vm_gtk_run_plain.qsc";
        const char *plain_qvm = "/tmp/igi1vm_gtk_run_plain.qvm";
        remove(weapon_qsc);
        remove(weapon_qvm);
        remove(plain_qsc);
        remove(plain_qvm);
        write_text(weapon_qsc,
                   "DefineWeaponType(3, \"WEAPON_ID_DESERTEAGLE\", \"DEagle\", "
                   "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
                   "0, 0, 0, 0, 0, 0, \"106_01_1\");\n");
        write_text(plain_qsc, "Task_New(2001, \"AI\", FALSE, -1);\nGOStart(0);\n");
        char image_message[IGI_GTK_MESSAGE_CHARS] = "";
        int weapon_compiled =
            igi1vm_compile_qsc(weapon_qsc, weapon_qvm, image_message,
                               sizeof(image_message)) == IGI1VM_OK;
        int plain_compiled =
            igi1vm_compile_qsc(plain_qsc, plain_qvm, image_message,
                               sizeof(image_message)) == IGI1VM_OK;
        CHECK(weapon_compiled && plain_compiled,
              "the run-section fixtures compile to QVM images");

        const char *run_ini = "/tmp/igi1vm_gtk_run_section.ini";
        remove(run_ini);
        write_text(run_ini,
                   "[viewer]\nkind = script\nweapon = 5\nmag = 120\n\n"
                   "[weapon]\nmode = stub\n");
        char run_weapon[16] = "";
        CHECK(igi_runtime_section_prepare_run(
                  run_ini, "viewer", "hud", "WEAPONS/DESERTEAGLE/WEAPON.QVM",
                  weapon_qvm, run_weapon, sizeof(run_weapon)) == 1 &&
                  strcmp(run_weapon, "3") == 0,
              "the run section takes the weapon the compiled image defines");
        char run_value[IGI_GTK_INI_VALUE_CHARS] = "";
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "kind", run_value,
                                          sizeof(run_value)) == 1 &&
                  strcmp(run_value, "hud") == 0,
              "the run section carries the script's runtime kind");
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "script", run_value,
                                          sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "a hud run names no script: the HUD loads the weapon definitions itself");
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "weapon", run_value,
                                          sizeof(run_value)) == 1 &&
                  strcmp(run_value, "3") == 0,
              "the run section's weapon is the compiled image's, not the ini default");
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "mag", run_value,
                                          sizeof(run_value)) == 1 &&
                  strcmp(run_value, "120") == 0,
              "the run section keeps its other keys");
        CHECK(igi_runtime_section_prepare_run(
                  run_ini, "viewer", "script", "COMMON/AI/SETTINGS.QVM",
                  plain_qvm, run_weapon, sizeof(run_weapon)) == 0 &&
                  run_weapon[0] == '\0',
              "a script that defines no weapon leaves the run section without one");
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "weapon", run_value,
                                          sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "the previous run's weapon is cleared from the section");
        CHECK(igi_gtk_settings_read_value(run_ini, "viewer", "script", run_value,
                                          sizeof(run_value)) == 1 &&
                  strcmp(run_value, "LOCAL:COMMON/AI/SETTINGS.QVM") == 0,
              "the run section runs the compiled script at its game-relative path");
        CHECK(igi_gtk_settings_read_value(run_ini, "weapon", "mode", run_value,
                                          sizeof(run_value)) == 1 &&
                  strcmp(run_value, "stub") == 0,
              "preparing the run section keeps the other sections");
        remove(run_ini);
        remove(weapon_qsc);
        remove(weapon_qvm);
        remove(plain_qsc);
        remove(plain_qvm);
    }

    /* A run started from a file takes its identity from that file, never from
     * the viewer section's defaults or a previous run. */
    {
        const char *identity_ini = "/tmp/igi1vm_gtk_run_identity.ini";
        remove(identity_ini);
        write_text(identity_ini,
                   "[viewer]\nkind = model\nasset = mapcomputer\n"
                   "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
                   "model_file = location0\n\n[weapon]\nmode = stub\n");
        char identity_summary[IGI_GTK_INI_VALUE_CHARS] = "";
        char run_value[IGI_GTK_INI_VALUE_CHARS] = "";

        /* config.qvm runs its own script; the viewer's model default is cleared */
        const char *config_text = "GOStart(0);\nGOPlayer(\"Joe\");\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "script", "config.qvm",
                  "/games/IGI/config.qvm", config_text, identity_summary,
                  sizeof(identity_summary)) == 1,
              "a compiled config script prepares its run section");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "kind",
                                          run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "script") == 0,
              "the config run keeps the script kind");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "script",
                                          run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "LOCAL:config.qvm") == 0,
              "the config run runs the file at its game-relative path");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                          run_value, sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "the config run clears the viewer's default model asset");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "model_dir",
                                          run_value, sizeof(run_value)) == 1 &&
                  run_value[0] == '\0' &&
                  igi_gtk_settings_read_value(identity_ini, "viewer",
                                              "model_file", run_value,
                                              sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "the config run clears the viewer's default model container");
        CHECK(igi_gtk_settings_read_value(identity_ini, "weapon", "mode",
                                          run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "stub") == 0,
              "preparing the run section keeps the other sections");

        /* a sound script names the sound it defines */
        const char *sound_text =
            "DefineGroup(\"GUN SHOTS\",\n"
            "\tDefineSound(\"ak47_loop\", \"AK47_LOOP\", 0, 0, 0, 1, 5.0, 65.0, -1, -1, -1, -1, TRUE));\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "sound",
                  "COMMON/SOUNDS/SOUNDS.QVM",
                  "/games/IGI/COMMON/SOUNDS/SOUNDS.QVM", sound_text,
                  identity_summary, sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "ak47_loop") == 0,
              "a sound script's sound is the one its DefineSound names");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "script",
                                          run_value, sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "the sound run runs no viewer script; it plays the named sound");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "model_dir",
                                          run_value, sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "the sound run clears the model container");

        /* a level script is a script run, not the model default */
        const char *level_text =
            "DefineMission(3, \"Mission 3\", \"\", \"\", 2, \"missions/location0/level3\");\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "script",
                  "MISSIONS/location0/LEVEL3/MISSION.QVM",
                  "/games/IGI/MISSIONS/location0/LEVEL3/MISSION.QVM",
                  level_text, identity_summary, sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "script",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value,
                         "LOCAL:MISSIONS/location0/LEVEL3/MISSION.QVM") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  run_value[0] == '\0',
              "a level script runs itself and leaves the model default cleared");

        /* a vehicle script names its level and runs the level's OBJECTS script */
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "vehicle",
                  "MISSIONS/location0/LEVEL2/physicsobj/CARS/cutscene_truck/CAR.QVM",
                  "/games/IGI/MISSIONS/location0/LEVEL2/physicsobj/CARS/cutscene_truck/CAR.QVM",
                  "DefinePhysicsObjType(1, \"CAR\", 0, 3000.0);\n", identity_summary,
                  sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "level",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "2") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "script",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value,
                         "LOCAL:MISSIONS/location0/LEVEL2/OBJECTS.QVM") == 0,
              "a vehicle script selects its level and runs the level's OBJECTS script");

        /* a human script selects the human view with the skeleton and view */
        const char *human_text =
            "DefineHumanPlayerGeneral(1.75, 17.5, 27, 0.5, 0.85, 0.85, 0.25, 3.0);\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "human", "humanplayer/humanplayer.qvm",
                  "/games/IGI/humanplayer/humanplayer.qvm", human_text,
                  identity_summary, sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "kind",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "human") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "000_01_1") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "view",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "third") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "model_dir",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "LOCAL:MISSIONS/location0/LEVEL1/") == 0,
              "a human script selects the human view with the skeleton and view");

        /* a mission script names the status message a task shows */
        const char *status_text =
            "Task_New(4010, \"StatusMessage\", \"\", 1.0, \"nTick == 60\", "
            "\"CAMERASOFFLINE_1MIN\", \"\", \"message\", FALSE);\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "status",
                  "MISSIONS/location0/LEVEL1/OBJECTS.QVM",
                  "/games/IGI/MISSIONS/location0/LEVEL1/OBJECTS.QVM", status_text,
                  identity_summary, sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "CAMERASOFFLINE_1MIN") == 0,
              "a status run shows the message id its task names");

        /* a resource id before the first StatusMessage task is not its message */
        const char *status_weapon_text =
            "Task_New(-1, \"Gun\", \"\", \"WEAPON_ID_AK47\", 0);\n"
            "Task_DeclareParameters(\"StatusMessage\", \"Position\", \"ObjectPos\");\n"
            "Task_New(998, \"StatusMessage\", \"\", 1.0, \"nTick > 1\", "
            "\"M2_CUT_01\", \"\", \"\", TRUE, TRUE, 3.5);\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "status",
                  "MISSIONS/location0/LEVEL2/OBJECTS.QVM",
                  "/games/IGI/MISSIONS/location0/LEVEL2/OBJECTS.QVM",
                  status_weapon_text, identity_summary,
                  sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "M2_CUT_01") == 0,
              "a status run reads the message id from its StatusMessage task, "
              "not a weapon id before it");

        /* a human mission script names the skeleton it shows */
        const char *human_soldier_text =
            "Task_New(1505, \"HumanSoldier\", \"\", 0, \"000_01_1\", 1, 0);\n";
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "human",
                  "MISSIONS/location0/LEVEL1/OBJECTS.QVM",
                  "/games/IGI/MISSIONS/location0/LEVEL1/OBJECTS.QVM",
                  human_soldier_text, identity_summary,
                  sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "000_01_1") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "model_dir",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "LOCAL:MISSIONS/location0/LEVEL1/") == 0,
              "a human mission script names the skeleton and its container");

        /* a model pack names the model it contains, its directory and container */
        const char *pack_path = "/tmp/igi1vm_gtk_model_pack.mtp";
        remove(pack_path);
        FILE *pack = fopen(pack_path, "wb");
        if (pack != NULL) {
            static const unsigned char pack_bytes[] = {
                'F', 'O', 'R', 'M', 'M', 'T', 'P', 'S', 'V', 'O', 'L',
                'M', 'O', 'D', 'S', 0, 0, 6, (unsigned char)0xb4,
                (unsigned char)0xbd, 0, 0, 0,
                's', 'w', 'i', 't', 'c', 'h', 0,
                'm', 'a', 'p', 'c', 'o', 'm', 'p', 'u', 't', 'e', 'r', 0 };
            fwrite(pack_bytes, 1, sizeof(pack_bytes), pack);
            fclose(pack);
        }
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "model",
                  "MISSIONS/location0/COMMON/location0.mtp", pack_path, "",
                  identity_summary, sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "switch") == 0,
              "a model pack's first model is its asset");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "model_dir",
                                          run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "LOCAL:MISSIONS/location0/COMMON/") == 0 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer",
                                              "model_file", run_value,
                                              sizeof(run_value)) == 1 &&
                  strcmp(run_value, "location0") == 0,
              "a model pack's directory and container come from the pack");
        remove(pack_path);

        /* a value the file does not name keeps the section's own (Settings) */
        write_text(identity_ini,
                   "[viewer]\nkind = model\nasset = switch\n"
                   "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
                   "model_file = location0\n");
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "model", "config.qvm",
                  "/games/IGI/config.qvm", config_text, identity_summary,
                  sizeof(identity_summary)) == 1 &&
                  igi_gtk_settings_read_value(identity_ini, "viewer", "asset",
                                              run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "switch") == 0,
              "a value the file does not name keeps the section's own value");

        /* a kind the runtime does not dispatch is refused, not defaulted */
        CHECK(igi_runtime_section_prepare_identity(
                  identity_ini, "viewer", "nonsense",
                  "MISSIONS/location0/LEVEL3/MISSION.QVM", "/games/IGI/MISSION.QVM",
                  level_text, identity_summary, sizeof(identity_summary)) == 0,
              "a kind the runtime does not dispatch is refused");
        CHECK(igi_gtk_settings_read_value(identity_ini, "viewer", "kind",
                                          run_value, sizeof(run_value)) == 1 &&
                  strcmp(run_value, "model") == 0,
              "a refused kind leaves the previous section untouched");

        CHECK(igi_runtime_string_argument_from_script(
                  sound_text, "DefineSound", run_value,
                  sizeof(run_value)) == 1 &&
                  strcmp(run_value, "ak47_loop") == 0,
              "a script argument is read from the file's own call");
        CHECK(igi_runtime_number_argument_from_script(
                  level_text, "DefineMission", run_value,
                  sizeof(run_value)) == 1 &&
                  strcmp(run_value, "3") == 0,
              "a script's numeric argument is read from the file's own call");
        remove(identity_ini);
    }


    /* A .mtp model pack lists every model in its MODS chunk, and its path
     * gives the game folder that holds it (a scratch copy works the same). */
    {
        const char *pack_names_file = "/tmp/igi1vm_model_pack_list.mtp";
        const char *pack_text_file = "/tmp/igi1vm_model_pack_text.txt";
        const char *pack_root = "/tmp/igi1vm_pack_game";
        const char *pack_folder = "/tmp/igi1vm_pack_game/MISSIONS/location0/COMMON";
        const char *nested_pack = "/tmp/igi1vm_pack_game/MISSIONS/location0/COMMON/location0.mtp";
        const char *select_ini = "/tmp/igi1vm_pack_select.ini";
        remove(pack_names_file);
        remove(pack_text_file);
        remove(select_ini);
        mkdir(pack_root, 0700);
        mkdir("/tmp/igi1vm_pack_game/MISSIONS", 0700);
        mkdir("/tmp/igi1vm_pack_game/MISSIONS/location0", 0700);
        mkdir(pack_folder, 0700);
        const char *pack_models[] = { "switch", "mapcomputer", "108_04_1" };
        unsigned char body[128];
        size_t body_length = 4;
        body[0] = 3;
        body[1] = 0;
        body[2] = 0;
        body[3] = 0;
        for (int index = 0; index < 3; index++) {
            size_t length = strlen(pack_models[index]);
            memcpy(body + body_length, pack_models[index], length);
            body_length += length;
            body[body_length++] = 0;
        }
        unsigned char form[4096];
        size_t form_length = 0;
        long form_size = (long)(4 + 8 + body_length + (body_length & 1));
        memcpy(form, "FORM", 4);
        form[4] = (unsigned char)(form_size >> 24);
        form[5] = (unsigned char)(form_size >> 16);
        form[6] = (unsigned char)(form_size >> 8);
        form[7] = (unsigned char)form_size;
        memcpy(form + 8, "MTP ", 4);
        memcpy(form + 12, "MODS", 4);
        form[16] = (unsigned char)(body_length >> 24);
        form[17] = (unsigned char)(body_length >> 16);
        form[18] = (unsigned char)(body_length >> 8);
        form[19] = (unsigned char)body_length;
        memcpy(form + 20, body, body_length);
        form_length = 20 + body_length + (body_length & 1);
        FILE *pack_stream = fopen(pack_names_file, "wb");
        if (pack_stream != NULL) {
            fwrite(form, 1, form_length, pack_stream);
            fclose(pack_stream);
        }
        write_text(pack_text_file, "not a pack\n");
        char listed[8][64];
        int listed_count = igi_runtime_model_pack_models(
            pack_names_file, (char *)listed, 64, 8);
        CHECK(listed_count == 3 && strcmp(listed[0], "switch") == 0 &&
                  strcmp(listed[1], "mapcomputer") == 0 &&
                  strcmp(listed[2], "108_04_1") == 0,
              "a .mtp pack lists every model in its MODS chunk");
        CHECK(igi_runtime_model_pack_models(pack_text_file, (char *)listed, 64,
                                            8) == -1,
              "a file that is not a .mtp pack lists nothing");
        remove(pack_names_file);
        remove(pack_text_file);
        remove(nested_pack);
        char pack_game_dir[IGI_GTK_PATH_CHARS] = "";
        char pack_relative[IGI_GTK_PATH_CHARS] = "";
        pack_stream = fopen(nested_pack, "wb");
        if (pack_stream != NULL) {
            fwrite(form, 1, form_length, pack_stream);
            fclose(pack_stream);
        }
        CHECK(igi_runtime_model_pack_game(nested_pack, pack_game_dir,
                                          sizeof pack_game_dir, pack_relative,
                                          sizeof pack_relative) == 1 &&
                  strcmp(pack_game_dir, pack_root) == 0 &&
                  strcmp(pack_relative,
                         "MISSIONS/location0/COMMON/location0.mtp") == 0,
              "a pack inside a game folder resolves that folder and its relative path");
        CHECK(igi_runtime_pack_relative("/tmp/igi1vm_other_game", nested_pack,
                                        pack_relative,
                                        sizeof pack_relative) == 0,
              "a pack outside a folder has no relative path in it");
        write_text(select_ini,
                   "[viewer]\nkind = human\nasset = 000_01_1\nview = first\n"
                   "model_dir = LOCAL:old/\nmodel_file = old\nlevel = 4\n"
                   "weapon = 5\nscript = LOCAL:old.qvm\n");
        CHECK(igi_runtime_model_pack_select(select_ini, "viewer", nested_pack,
                                            "MISSIONS/location0/COMMON/location0.mtp",
                                            "108_04_1") == 1,
              "a model pick writes the model run section");
        char pack_value[IGI_GTK_INI_VALUE_CHARS] = "";
        CHECK(igi_gtk_settings_read_value(select_ini, "viewer", "kind",
                                          pack_value, sizeof(pack_value)) == 1 &&
                  strcmp(pack_value, "model") == 0 &&
                  igi_gtk_settings_read_value(select_ini, "viewer", "asset",
                                              pack_value, sizeof(pack_value)) == 1 &&
                  strcmp(pack_value, "108_04_1") == 0 &&
                  igi_gtk_settings_read_value(select_ini, "viewer", "model_dir",
                                              pack_value, sizeof(pack_value)) == 1 &&
                  strcmp(pack_value, "LOCAL:MISSIONS/location0/COMMON/") == 0 &&
                  igi_gtk_settings_read_value(select_ini, "viewer", "model_file",
                                              pack_value, sizeof(pack_value)) == 1 &&
                  strcmp(pack_value, "location0") == 0,
              "the model pick names the picked model, its directory and container");
        CHECK(igi_gtk_settings_read_value(select_ini, "viewer", "view",
                                          pack_value, sizeof(pack_value)) == 0 ||
                  pack_value[0] == '\0',
              "the model pick clears the previous kind's keys");
        remove(select_ini);
        remove(nested_pack);
        rmdir(pack_folder);
        rmdir("/tmp/igi1vm_pack_game/MISSIONS/location0");
        rmdir("/tmp/igi1vm_pack_game/MISSIONS");
        rmdir(pack_root);
    }

    /* The window must stay up with a broken script's compile error visible. */
    const char *broken_path = "/tmp/igi1vm_gtk_broken.qas";
    const char *broken_shot = "/tmp/igi1vm_gtk_broken.png";
    remove(broken_shot);
    write_text(broken_path, "POP NOPE\nBRK\n");
    char gui_command[IGI_GTK_PATH_CHARS * 2];
    const char *slash = strrchr(argv[0], '/');
    char gui_path[IGI_GTK_PATH_CHARS];
    if (slash != NULL) {
        snprintf(gui_path, sizeof(gui_path), "%.*s/igi1vm-gui",
                 (int)(slash - argv[0]), argv[0]);
    } else {
        snprintf(gui_path, sizeof(gui_path), "igi1vm-gui");
    }
    if (access(gui_path, X_OK) == 0) {
        snprintf(gui_command, sizeof(gui_command),
                 "GTK_A11Y=none '%s' '%s' --actions compile,run --frames 30 --shot '%s' >/dev/null 2>&1",
                 gui_path, broken_path, broken_shot);
        int status = system(gui_command);
        CHECK(status == 0 && access(broken_shot, R_OK) == 0,
              "a broken script leaves the GUI window up with the error visible");
    }
    remove(broken_path);
    remove(broken_shot);

    /* While a viewer section runs, its log lines stream into OUTPUT. */
    char game_path[IGI_GTK_PATH_CHARS];
    const char *configured_game = getenv("IGI_GAME_PATH");
    if (configured_game != NULL && configured_game[0] != '\0') {
        snprintf(game_path, sizeof(game_path), "%s", configured_game);
    } else {
        const char *home = getenv("HOME");
        snprintf(game_path, sizeof(game_path), "%s/Downloads/IGI",
                 home != NULL ? home : "");
    }
    char weapon_path[IGI_GTK_PATH_CHARS * 2];
    snprintf(weapon_path, sizeof(weapon_path), "%s/WEAPONS/AK47/WEAPON.QVM",
             game_path);
    const char *stream_out = "/tmp/igi1vm_gtk_stream.txt";
    const char *stream_shot = "/tmp/igi1vm_gtk_stream.png";
    if (access(gui_path, X_OK) == 0 && access(weapon_path, R_OK) == 0) {
        remove(stream_out);
        remove(stream_shot);
        snprintf(gui_command, sizeof(gui_command),
                 "GTK_A11Y=none '%s' '%s' --actions vm-start,show-screen --frames 120 "
                 "--dump-output-at 25 --shot '%s' > '%s' 2>&1",
                 gui_path, weapon_path, stream_shot, stream_out);
        int status = system(gui_command);
        char *stream_text = read_text(stream_out);
        CHECK(status == 0 && stream_text != NULL &&
                  strstr(stream_text, "IGI_OUTPUT_BEGIN") != NULL &&
                  strstr(stream_text, "runtime: viewer: section") != NULL,
              "the runtime's start line streams into OUTPUT while the VM runs");
        CHECK(stream_text != NULL &&
                  (strstr(stream_text, "runtime: viewer: frame") != NULL ||
                   strstr(stream_text, "runtime: viewer-hud") != NULL),
              "a runtime frame or asset line streams into OUTPUT while the VM runs");
        free(stream_text);
    }
    remove(stream_out);
    remove(stream_shot);

    /* Console runtime mode starts the runtime headless without a capture. */
    const char *fake_runtime = "/tmp/igi1vm_fake_runtime.sh";
    const char *fake_args = "/tmp/igi1vm_fake_runtime_args.txt";
    if (access(gui_path, X_OK) == 0 && access(weapon_path, R_OK) == 0) {
        write_text(fake_runtime,
                   "#!/bin/sh\necho \"$@\" > /tmp/igi1vm_fake_runtime_args.txt\nexit 0\n");
        chmod(fake_runtime, 0755);
        remove(fake_args);
        snprintf(gui_command, sizeof(gui_command),
                 "GTK_A11Y=none IGI1VM_RUNTIME='%s' '%s' '%s' --runtime-mode console "
                 "--actions vm-start --frames 10 --shot /tmp/igi1vm_mode.png > /dev/null 2>&1",
                 fake_runtime, gui_path, weapon_path);
        int status = system(gui_command);
        char *runtime_args = read_text(fake_args);
        CHECK(status == 0 && runtime_args != NULL &&
                  strstr(runtime_args, "--mode console") != NULL &&
                  strstr(runtime_args, "--capture") == NULL,
              "Console runtime mode runs the VM Runtime without a capture path");
        free(runtime_args);
    }
    remove(fake_args);
    remove(fake_runtime);

    /* Opening a model pack shows its model list, and the picked model is the
     * one the runtime is asked to draw, from the pack's own game folder. */
    if (access(gui_path, X_OK) == 0) {
        const char *pack_gui_root = "/tmp/igi1vm_gui_pack_game";
        const char *pack_gui_dir = "/tmp/igi1vm_gui_pack_game/MISSIONS/location0/COMMON";
        const char *pack_gui_file = "/tmp/igi1vm_gui_pack_game/MISSIONS/location0/COMMON/location0.mtp";
        const char *pack_gui_ini = "/tmp/igi1vm_gui_pack.ini";
        const char *pack_gui_runtime = "/tmp/igi1vm_pack_fake_runtime.sh";
        const char *pack_gui_args = "/tmp/igi1vm_pack_args.txt";
        const char *pack_gui_shot = "/tmp/igi1vm_gui_pack.png";
        remove(pack_gui_ini);
        remove(pack_gui_args);
        remove(pack_gui_runtime);
        remove(pack_gui_shot);
        mkdir(pack_gui_root, 0700);
        mkdir("/tmp/igi1vm_gui_pack_game/MISSIONS", 0700);
        mkdir("/tmp/igi1vm_gui_pack_game/MISSIONS/location0", 0700);
        mkdir(pack_gui_dir, 0700);
        {
            static const unsigned char pack_gui_bytes[] = {
                'F', 'O', 'R', 'M', 0, 0, 0, 46, 'M', 'T', 'P', ' ',
                'M', 'O', 'D', 'S', 0, 0, 0, 33,
                3, 0, 0, 0,
                's', 'w', 'i', 't', 'c', 'h', 0,
                'm', 'a', 'p', 'c', 'o', 'm', 'p', 'u', 't', 'e', 'r', 0,
                '1', '0', '8', '_', '0', '4', '_', '1', 0, 0 };
            FILE *stream = fopen(pack_gui_file, "wb");
            if (stream != NULL) {
                fwrite(pack_gui_bytes, 1, sizeof(pack_gui_bytes), stream);
                fclose(stream);
            }
        }
        write_text(pack_gui_ini,
                   "[viewer]\nkind = model\n\n"
                   "[runtime]\ngame_path = ${IGI_GAME_PATH}\n");
        write_text(pack_gui_runtime,
                   "#!/bin/sh\necho \"$@\" > /tmp/igi1vm_pack_args.txt\nexit 0\n");
        chmod(pack_gui_runtime, 0755);
        snprintf(gui_command, sizeof(gui_command),
                 "GTK_A11Y=none IGI1VM_RUNTIME='%s' IGI1VM_INI='%s' '%s' '%s' "
                 "--model mapcomputer --frames 20 --shot '%s' > /dev/null 2>&1",
                 pack_gui_runtime, pack_gui_ini, gui_path, pack_gui_file,
                 pack_gui_shot);
        int status = system(gui_command);
        char *pack_args = read_text(pack_gui_args);
        CHECK(status == 0 && pack_args != NULL &&
                  strstr(pack_args, "--viewer viewer") != NULL &&
                  strstr(pack_args, "--game-dir /tmp/igi1vm_gui_pack_game") != NULL &&
                  strstr(pack_args, "--shadow") == NULL,
              "a pack model run points the runtime at the pack's own game folder");
        free(pack_args);
        char pack_saved[IGI_GTK_INI_VALUE_CHARS] = "";
        CHECK(igi_gtk_settings_read_value(pack_gui_ini, "viewer", "asset",
                                          pack_saved, sizeof(pack_saved)) == 1 &&
                  strcmp(pack_saved, "mapcomputer") == 0 &&
                  igi_gtk_settings_read_value(pack_gui_ini, "viewer", "model_dir",
                                              pack_saved, sizeof(pack_saved)) == 1 &&
                  strcmp(pack_saved, "LOCAL:MISSIONS/location0/COMMON/") == 0,
              "the GUI writes the picked model and its container to the run section");
        remove(pack_gui_ini);
        remove(pack_gui_args);
        remove(pack_gui_runtime);
        remove(pack_gui_shot);
        remove(pack_gui_file);
        rmdir(pack_gui_dir);
        rmdir("/tmp/igi1vm_gui_pack_game/MISSIONS/location0");
        rmdir("/tmp/igi1vm_gui_pack_game/MISSIONS");
        rmdir(pack_gui_root);
    }

    /* A console command shares the OUTPUT stream and reports its result. */
    const char *console_out = "/tmp/igi1vm_gtk_console.txt";
    const char *console_shot = "/tmp/igi1vm_gtk_console.png";
    if (access(gui_path, X_OK) == 0) {
        remove(console_out);
        remove(console_shot);
        snprintf(gui_command, sizeof(gui_command),
                 "GTK_A11Y=none '%s' --console help --frames 5 --dump-output-at 1 "
                 "--shot '%s' > '%s' 2>&1",
                 gui_path, console_shot, console_out);
        int status = system(gui_command);
        char *console_text = read_text(console_out);
        CHECK(status == 0 && console_text != NULL &&
                  strstr(console_text, "igi1vm> help") != NULL &&
                  strstr(console_text, "console help: compile") != NULL,
              "a bottom-console command runs and reports into the shared OUTPUT stream");
        free(console_text);
    }
    remove(console_out);
    remove(console_shot);
    /* Playable kind: Start VM launches the real game with no frame or time
     * budget and no capture, and the run stays up until the window closes.
     * A fake runtime records its own argv and stays alive until killed. */
    if (access(gui_path, X_OK) == 0) {
        const char *play_game_dir = "/tmp/igi1vm_playable_game";
        const char *play_script = "/tmp/igi1vm_playable_game/game_playable.qas";
        const char *play_ini = "/tmp/igi1vm_playable.ini";
        const char *play_fake = "/tmp/igi1vm_playable_runtime.sh";
        const char *play_args = "/tmp/igi1vm_playable_args.txt";
        const char *play_pid = "/tmp/igi1vm_playable_pid.txt";
        const char *play_shot = "/tmp/igi1vm_playable_shot.png";
        mkdir(play_game_dir, 0700);
        {
            char folder[IGI_GTK_PATH_CHARS];
            snprintf(folder, sizeof(folder), "%s/WEAPONS", play_game_dir);
            mkdir(folder, 0700);
            snprintf(folder, sizeof(folder), "%s/MISSIONS", play_game_dir);
            mkdir(folder, 0700);
            snprintf(folder, sizeof(folder), "%s/COMMON", play_game_dir);
            mkdir(folder, 0700);
            snprintf(folder, sizeof(folder), "%s/IGI.EXE", play_game_dir);
            write_text(folder, "MZ");
        }
        remove(play_script);
        remove(play_ini);
        remove(play_fake);
        remove(play_args);
        remove(play_pid);
        remove(play_shot);
        write_text(play_script, "PUSH 1\nPOP\nBRK\n");
        write_text(play_ini,
                   "[viewer]\nkind = script\nframes = 5\nseconds = 0\n"
                   "capture = /tmp/igi1vm_playable_old.png\n\n"
                   "[runtime]\ngame_path = ${IGI_GAME_PATH}\n");
        write_text(play_fake,
                   "#!/bin/sh\n"
                   "printf '%s\\n' \"$@\" > /tmp/igi1vm_playable_args.txt\n"
                   "echo $$ > /tmp/igi1vm_playable_pid.txt\n"
                   "trap 'exit 0' TERM\n"
                   "while :; do sleep 1; done\n");
        chmod(play_fake, 0755);
        pid_t gui_pid = fork();
        if (gui_pid == 0) {
            setenv("GTK_A11Y", "none", 1);
            setenv("IGI1VM_RUNTIME", play_fake, 1);
            setenv("IGI1VM_INI", play_ini, 1);
            setenv("IGI_GAME_PATH", play_game_dir, 1);
            execl(gui_path, gui_path, play_script, "--actions", "run",
                  "--shot", play_shot, "--frames", "60", (char *)NULL);
            _exit(127);
        }
        int alive_mid = 0;
        int recorded = 0;
        char *args_text = NULL;
        for (int wait_step = 0; wait_step < 30; wait_step++) {
            usleep(100000);
            if (args_text == NULL)
                args_text = read_text(play_args);
            if (wait_step >= 10 && args_text != NULL) {
                char *pid_text = read_text(play_pid);
                if (pid_text != NULL) {
                    long runtime_pid = atol(pid_text);
                    alive_mid = runtime_pid > 0 && kill((pid_t)runtime_pid, 0) == 0;
                    free(pid_text);
                    recorded = 1;
                }
                break;
            }
        }
        CHECK(recorded && args_text != NULL, "the playable runtime was started");
        CHECK(args_text != NULL && strstr(args_text, "--viewer") != NULL,
              "the playable runtime gets the viewer section");
        CHECK(args_text != NULL && strstr(args_text, "--frames") == NULL,
              "the playable runtime passes no frame budget");
        CHECK(args_text != NULL && strstr(args_text, "--capture") == NULL,
              "the playable runtime passes no capture");
        CHECK(alive_mid, "the playable runtime is still running while the VM is up");
        int gui_status = 0;
        for (int wait_step = 0; wait_step < 100; wait_step++) {
            if (waitpid(gui_pid, &gui_status, WNOHANG) == gui_pid)
                break;
            usleep(100000);
        }
        CHECK(WIFEXITED(gui_status) && WEXITSTATUS(gui_status) == 0,
              "the GUI exits cleanly after the playable run");
        int child_gone = 0;
        for (int wait_step = 0; wait_step < 30 && !child_gone; wait_step++) {
            char *pid_text = read_text(play_pid);
            long runtime_pid = pid_text != NULL ? atol(pid_text) : 0;
            free(pid_text);
            if (runtime_pid > 0 && kill((pid_t)runtime_pid, 0) != 0)
                child_gone = 1;
            else
                usleep(100000);
        }
        CHECK(child_gone, "closing the GUI window ends the playable runtime");
        char saved_value[IGI_GTK_INI_VALUE_CHARS] = "";
        CHECK(igi_gtk_settings_read_value(play_ini, "viewer", "frames", saved_value,
                                          sizeof(saved_value)) == 1 &&
              strcmp(saved_value, "0") == 0,
              "Start VM writes a zero frame budget for the playable kind");
        CHECK(igi_gtk_settings_read_value(play_ini, "viewer", "seconds", saved_value,
                                          sizeof(saved_value)) == 1 &&
              strcmp(saved_value, "0") == 0,
              "Start VM writes a zero time budget for the playable kind");
        CHECK(igi_gtk_settings_read_value(play_ini, "viewer", "level", saved_value,
                                          sizeof(saved_value)) == 1 &&
              strcmp(saved_value, "1") == 0,
              "Start VM gives the playable section a mission");
        CHECK(igi_gtk_settings_read_value(play_ini, "viewer", "capture", saved_value,
                                          sizeof(saved_value)) == 0 ||
              saved_value[0] == '\0',
              "Start VM clears the playable section's capture");
        free(args_text);
        remove(play_script);
        remove(play_ini);
        remove(play_fake);
        remove(play_args);
        remove(play_pid);
        remove(play_shot);
        {
            char folder[IGI_GTK_PATH_CHARS];
            snprintf(folder, sizeof(folder), "%s/IGI.EXE", play_game_dir);
            remove(folder);
            snprintf(folder, sizeof(folder), "%s/WEAPONS", play_game_dir);
            rmdir(folder);
            snprintf(folder, sizeof(folder), "%s/MISSIONS", play_game_dir);
            rmdir(folder);
            snprintf(folder, sizeof(folder), "%s/COMMON", play_game_dir);
            rmdir(folder);
        }
        rmdir(play_game_dir);
    }

    /* The CLI saves the setting and the GUI, started with no environment
     * variable, draws the runtime from it after a restart. */
    if (access(gui_path, X_OK) == 0) {
        const char *setting_dir = "/tmp/igi1vm_setting_game";
        const char *setting_ini = "/tmp/igi1vm_setting_game.ini";
        const char *setting_script = "/tmp/igi1vm_setting_game/config.qas";
        const char *setting_shot = "/tmp/igi1vm_setting_shot.png";
        const char *setting_fake = "/tmp/igi1vm_setting_runtime.sh";
        const char *setting_args = "/tmp/igi1vm_setting_args.txt";
        const char *setting_out = "/tmp/igi1vm_setting_out.txt";
        char cli_path[IGI_GTK_PATH_CHARS];
        snprintf(cli_path, sizeof(cli_path), "%s", gui_path);
        {
            char *tail = strstr(cli_path, "igi1vm-gui");
            if (tail != NULL)
                snprintf(tail, (size_t)(cli_path + sizeof(cli_path) - tail),
                         "igi1vm");
        }
        char folder[IGI_GTK_PATH_CHARS];
        mkdir(setting_dir, 0700);
        snprintf(folder, sizeof(folder), "%s/WEAPONS", setting_dir);
        mkdir(folder, 0700);
        snprintf(folder, sizeof(folder), "%s/MISSIONS", setting_dir);
        mkdir(folder, 0700);
        snprintf(folder, sizeof(folder), "%s/COMMON", setting_dir);
        mkdir(folder, 0700);
        snprintf(folder, sizeof(folder), "%s/IGI.EXE", setting_dir);
        write_text(folder, "MZ");
        write_text(setting_script, "PUSH 1\nPOP\nBRK\n");
        write_text(setting_ini, "[viewer]\nkind = script\n");
        remove(setting_args);
        remove(setting_out);
        remove(setting_shot);
        remove(setting_args);
        remove(setting_ini);
        write_text(setting_ini, "[viewer]\nkind = script\n");
        snprintf(gui_command, sizeof(gui_command),
                 "env -u IGI_GAME_PATH -u IGI_DIR -u IGI_PATH '%s' settings "
                 "game-path '%s' --ini '%s' > '%s' 2>&1",
                 cli_path, setting_dir, setting_ini, setting_out);
        int status = system(gui_command);
        char *cli_text = read_text(setting_out);
        CHECK(status == 0 && cli_text != NULL &&
                  strstr(cli_text, "game path set to") != NULL &&
                  strstr(cli_text, setting_dir) != NULL,
              "the CLI validates and saves the game path setting");
        free(cli_text);
        snprintf(gui_command, sizeof(gui_command),
                 "env -u IGI_GAME_PATH -u IGI_DIR -u IGI_PATH '%s' settings show "
                 "--ini '%s' > '%s' 2>&1",
                 cli_path, setting_ini, setting_out);
        status = system(gui_command);
        cli_text = read_text(setting_out);
        CHECK(status == 0 && cli_text != NULL &&
                  strstr(cli_text, setting_dir) != NULL,
              "the CLI shows the saved and resolved game path");
        free(cli_text);
        snprintf(gui_command, sizeof(gui_command),
                 "env -u IGI_GAME_PATH -u IGI_DIR -u IGI_PATH '%s' settings "
                 "game-path /tmp --ini '%s' > '%s' 2>&1",
                 cli_path, setting_ini, setting_out);
        status = system(gui_command);
        char saved_setting[IGI_GTK_PATH_CHARS] = "";
        CHECK(status != 0 &&
                  igi_gtk_settings_read_value(setting_ini, "runtime", "game_path",
                                              saved_setting,
                                              sizeof(saved_setting)) == 1 &&
                  strcmp(saved_setting, setting_dir) == 0,
              "the CLI refuses a folder without the game and keeps the saved setting");
        write_text(setting_fake,
                   "#!/bin/sh\necho \"$@\" > /tmp/igi1vm_setting_args.txt\n"
                   "exit 0\n");
        chmod(setting_fake, 0755);
        snprintf(gui_command, sizeof(gui_command),
                 "env -u IGI_GAME_PATH -u IGI_DIR -u IGI_PATH "
                 "IGI1VM_RUNTIME='%s' IGI1VM_INI='%s' GTK_A11Y=none '%s' '%s' "
                 "--script-type script --actions vm-start --frames 20 "
                 "--dump-output-at 5 --shot '%s' > '%s' 2>&1",
                 setting_fake, setting_ini, gui_path, setting_script,
                 setting_shot, setting_out);
        status = system(gui_command);
        char *runtime_args = read_text(setting_args);
        char *gui_text = read_text(setting_out);
        CHECK(status == 0 && runtime_args != NULL &&
                  strstr(runtime_args, "--game-dir") != NULL &&
                  strstr(runtime_args, setting_dir) != NULL,
              "the GUI draws the runtime from the saved setting after a restart with no env var");
        CHECK(gui_text != NULL &&
                  strstr(gui_text, "runtime: game path") != NULL &&
                  strstr(gui_text, setting_dir) != NULL,
              "the VM run reports the resolved game path");
        free(runtime_args);
        free(gui_text);
        write_text(setting_args, "");
        remove(setting_args);
        snprintf(gui_command, sizeof(gui_command),
                 "env -u IGI_GAME_PATH -u IGI_DIR -u IGI_PATH "
                 "IGI1VM_RUNTIME='%s' IGI1VM_INI='%s' GTK_A11Y=none '%s' '%s' "
                 "--script-type script --console 'start runtime console' "
                 "--frames 20 --shot '%s' > '%s' 2>&1",
                 setting_fake, setting_ini, gui_path, setting_script,
                 setting_shot, setting_out);
        status = system(gui_command);
        runtime_args = read_text(setting_args);
        CHECK(status == 0 && runtime_args != NULL &&
                  strstr(runtime_args, "--mode console") != NULL &&
                  strstr(runtime_args, "--game-dir") != NULL &&
                  strstr(runtime_args, setting_dir) != NULL,
              "a console run takes the game path from the saved setting with no env var");
        free(runtime_args);
        remove(setting_fake);
        remove(setting_args);
        remove(setting_out);
        remove(setting_shot);
        remove(setting_script);
        remove(setting_ini);
        snprintf(folder, sizeof(folder), "%s/IGI.EXE", setting_dir);
        remove(folder);
        snprintf(folder, sizeof(folder), "%s/WEAPONS", setting_dir);
        rmdir(folder);
        snprintf(folder, sizeof(folder), "%s/MISSIONS", setting_dir);
        rmdir(folder);
        snprintf(folder, sizeof(folder), "%s/COMMON", setting_dir);
        rmdir(folder);
        rmdir(setting_dir);
    }

    unsetenv("IGI1VM_INI");
    remove(qsc_path);
    remove(qvm_path);
    remove(saved_path);
    remove(qas_path);
    remove(qas_qvm_path);
    remove(ini_path);
    remove("/tmp/igi1vm_gtk_editor_sample.qvm.qas");

    printf("GTK editor tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
