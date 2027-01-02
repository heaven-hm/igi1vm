/*
 * Project IGI - VM: the file-backed script document and the QSC/QVM
 * toolchain actions that act on it.  This layer holds no GTK state so the
 * editor's open / save / compile behaviour can be tested without a display.
 * Every QVM operation goes through the public C API in include/igi1vm.h.
 */
#ifndef IGI1VM_GTK_DOCUMENT_H
#define IGI1VM_GTK_DOCUMENT_H

#include <stddef.h>

#define IGI_GTK_PATH_CHARS 1024
#define IGI_GTK_MESSAGE_CHARS 512

typedef struct IgiGtkDocument {
    char source_path[IGI_GTK_PATH_CHARS];
    char image_path[IGI_GTK_PATH_CHARS];
    /* The file as it was opened, before the compiled scratch image replaced
       image_path: maps the edited script back into the game folder. */
    char origin_path[IGI_GTK_PATH_CHARS];
    char *text;
    size_t text_length;
    int dirty;
    int is_qsc;
    int has_image;
} IgiGtkDocument;

void igi_gtk_document_init(IgiGtkDocument *document);
void igi_gtk_document_release(IgiGtkDocument *document);

/* Open a .qsc/.qas source or a .qvm image.  A LOOP image is decompiled to
 * QSC through the public API and remembered as the compiled image of the
 * buffer; every other text file is opened as source.  A binary resource is
 * refused with a message and the document is left untouched.  Returns 1 on
 * success. */
int igi_gtk_document_open(IgiGtkDocument *document, const char *path,
                          char *message, size_t message_size);

/* Replace the text buffer with the editor contents. */
int igi_gtk_document_update_text(IgiGtkDocument *document, const char *text,
                                 size_t text_length);

/* Save the text buffer to `path` (or the document's source path when `path`
 * is NULL).  Returns 1 on success. */
int igi_gtk_document_save(IgiGtkDocument *document, const char *path,
                          char *message, size_t message_size);

/* Compile the text buffer: QSC through igi1vm_compile_qsc, QVM assembly
 * through igi1vm_compile.  `output_path` may be NULL, in which case the
 * image keeps the document's image path or is written to a scratch `.qvm`
 * in the temp directory, never beside the opened source.  On success the
 * message carries the compiled image summary. */
int igi_gtk_document_compile(IgiGtkDocument *document, const char *output_path,
                             char *message, size_t message_size);

/* "QSC" or "QVM assembly", chosen from the document contents. */
const char *igi_gtk_document_language_name(const IgiGtkDocument *document);

/* A .qvm image starts with the LOOP magic; retail trees also ship QSC text
 * under a .QVM name, so the decision is by content, not extension. */
int igi_gtk_file_is_qvm_image(const char *path);

/* True when the first bytes of the file are a binary resource: an IGI
 * resource container magic (ILFF) or a sample full of NUL/control bytes.
 * Used to refuse a resource such as LEVEL1.RES before it is read into the
 * script view.  QVM images are binary too and are opened through
 * igi_gtk_file_is_qvm_image(), so callers check that first. */
int igi_gtk_file_is_binary(const char *path);

/* Refuse `path` when it is a binary resource rather than QSC/QAS source or a
 * QVM image: fills `message` with the refusal and returns 1.  Returns 0 for
 * text files and QVM images. */
int igi_gtk_document_refuse_binary(const char *path, char *message,
                                   size_t message_size);

/* Status-bar text: "Ln 4, Col 12   UTF-8 - QSC - 22 lines". */
void igi_gtk_status_text(char *buffer, size_t size, int line, int column,
                         const char *language, int lines);

/* Settings live in igi1vm.ini (or $IGI1VM_INI), section [gui], key theme. */
void igi_gtk_settings_path(char *path, size_t size);
const char *igi_gtk_settings_load_theme(void);
int igi_gtk_settings_save_theme(const char *theme);

/* The settings dialog reads every key = value row of the ini file fresh from
 * disk and writes edits back to that same file. */
#define IGI_GTK_INI_MAX_ROWS 256
#define IGI_GTK_INI_SECTION_CHARS 64
#define IGI_GTK_INI_KEY_CHARS 128
#define IGI_GTK_INI_VALUE_CHARS 1024

typedef struct IgiGtkIniRow {
    char section[IGI_GTK_INI_SECTION_CHARS];
    char key[IGI_GTK_INI_KEY_CHARS];
    char value[IGI_GTK_INI_VALUE_CHARS];
} IgiGtkIniRow;

int igi_gtk_settings_read_rows(const char *path, IgiGtkIniRow *rows, int max_rows);
int igi_gtk_settings_read_value(const char *path, const char *section,
                                const char *key, char *value, size_t size);
int igi_gtk_settings_write_value(const char *path, const char *section,
                                 const char *key, const char *value);

#endif
