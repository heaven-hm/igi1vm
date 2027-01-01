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
