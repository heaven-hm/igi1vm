/*
 * igi1vm GTK4 editor document tests.
 *
 * These cover the non-GUI half of the GTK editor window (file loading,
 * content sniffing, QSC compile, QVM decompile, theme persistence and the
 * status-bar text) so the editor behaviour is verified without a display.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_document.h"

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

int main(void)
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
