/*
 * Tool runtime: version metadata, the guest-stack boundary and initialisation
 * of the recovered native runtime.
 */
#include <errno.h>
#include <fcntl.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"

static const char *PRODUCT_BANNER =
    "igi1vm " IGI1VM_VERSION_DEFINED_STRING " - Project I.G.I. (2000) QVM tool";

const char *igi1vm_version(void)
{
    return IGI1VM_VERSION_DEFINED_STRING;
}

const char *igi1vm_banner(void)
{
    return PRODUCT_BANNER;
}

const char *igi1vm_description(void)
{
    return
        "Standalone assembler, disassembler and VM for Project I.G.I. (2000) QVM\n"
        "scripts, built from the original game's own recovered source code with\n"
        "native addresses (retail IGI.EXE v1.0, SHA-256\n"
        "dea34892d417715873ea61d7b2ba5556655f1ad65385148104348146f9679915a01):\n"
        "  QvmAsm_Assemble  0x004BB270  QVM assembly text -> .qvm binary\n"
        "  QvmDis_*         0x004C10E0  .qvm binary -> QVM assembly text\n"
        "  Qvm_Load/Run     0x004BD220  QVM loader and bytecode interpreter\n"
        "  Qvm_DumpStack    0x004BC960  VM error stack dump\n"
        "  Script_Load/Compile/Run  0x004B80B0 / 0x004B8410 / 0x004B85B0\n"
        "plus the qtask/script lexer, parser, assembler and VM handlers they call.";
}

jmp_buf igi1vm_fatal_jump;
int igi1vm_fatal_jump_armed;

static int runtime_initialised;
static uint32_t heap_mark_after_init;

/* ---- small helpers ------------------------------------------------------ */

void set_error(char *buffer, size_t size, const char *format, ...)
{
    if (buffer == NULL || size == 0)
        return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
}

void *read_entire_file(const char *path, size_t *length, char *error,
                       size_t error_size)
{
#ifdef _WIN32
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        set_error(error, error_size, "cannot open '%s': %s", path,
                  strerror(errno));
        return NULL;
    }
    if (fseek(stream, 0, SEEK_END) != 0) {
        set_error(error, error_size, "cannot seek '%s'", path);
        fclose(stream);
        return NULL;
    }
    long size = ftell(stream);
    if (size < 0) {
        set_error(error, error_size, "cannot measure '%s'", path);
        fclose(stream);
        return NULL;
    }
    rewind(stream);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size + 1u);
    if (bytes == NULL) {
        set_error(error, error_size, "out of memory reading '%s'", path);
        fclose(stream);
        return NULL;
    }
    size_t got = fread(bytes, 1, (size_t)size, stream);
    fclose(stream);
    if (got != (size_t)size) {
        set_error(error, error_size, "short read on '%s'", path);
        free(bytes);
        return NULL;
    }
    bytes[got] = 0;
    if (length != NULL)
        *length = got;
    return bytes;
#else
    int handle = open(path, O_RDONLY);
    if (handle < 0) {
        set_error(error, error_size, "cannot open '%s': %s", path,
                  strerror(errno));
        return NULL;
    }
    off_t size = lseek(handle, 0, SEEK_END);
    if (size < 0) {
        set_error(error, error_size, "cannot measure '%s'", path);
        close(handle);
        return NULL;
    }
    lseek(handle, 0, SEEK_SET);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size + 1u);
    if (bytes == NULL) {
        set_error(error, error_size, "out of memory reading '%s'", path);
        close(handle);
        return NULL;
    }
    size_t got = 0;
    while (got < (size_t)size) {
        ssize_t chunk = read(handle, bytes + got, (size_t)size - got);
        if (chunk <= 0) {
            set_error(error, error_size, "short read on '%s'", path);
            close(handle);
            free(bytes);
            return NULL;
        }
        got += (size_t)chunk;
    }
    close(handle);
    bytes[got] = 0;
    if (length != NULL)
        *length = got;
    return bytes;
#endif
}

/* A recovered writer opens its output with fopen and faults when that returns
 * NULL, so the missing output directory is reported here as an I/O error.  A
 * probe file beside the output tests writability without truncating an
 * existing image. */
int output_file_is_writable(const char *path, char *error, size_t error_size)
{
    if (path == NULL || path[0] == '\0') {
        set_error(error, error_size, "no output file given");
        return 0;
    }
    char directory[1024];
    const char *separator = strrchr(path, '/');
#ifdef _WIN32
    const char *windows_separator = strrchr(path, '\\');
    if (windows_separator != NULL &&
        (separator == NULL || windows_separator > separator))
        separator = windows_separator;
#endif
    if (separator == NULL) {
        snprintf(directory, sizeof directory, ".");
    } else if (separator == path) {
        snprintf(directory, sizeof directory, "/");
    } else {
        size_t length = (size_t)(separator - path);
        if (length >= sizeof directory)
            length = sizeof directory - 1;
        memcpy(directory, path, length);
        directory[length] = '\0';
    }
    struct stat status;
    if (stat(directory, &status) != 0 || !S_ISDIR(status.st_mode)) {
        set_error(error, error_size,
                  "cannot write '%s': directory '%s' does not exist", path,
                  directory);
        return 0;
    }
    char probe_path[1100];
    snprintf(probe_path, sizeof probe_path, "%s.igi1vm-write-probe", path);
    FILE *probe = fopen(probe_path, "wb");
    if (probe == NULL) {
        set_error(error, error_size, "cannot write '%s': %s", path,
                  strerror(errno));
        return 0;
    }
    fclose(probe);
    remove(probe_path);
    return 1;
}

const char *game_path(const char *host_path, char *buffer,
                             size_t buffer_size)
{
    if (host_path == NULL)
        return NULL;
    if (strncasecmp(host_path, "LOCAL:", 6) == 0 ||
        strncasecmp(host_path, "RESOURCE:", 9) == 0)
        snprintf(buffer, buffer_size, "%s", host_path);
    else
        snprintf(buffer, buffer_size, "LOCAL:%s", host_path);
    return buffer;
}

void replace_extension(const char *path, const char *extension,
                              char *output, size_t output_size)
{
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *base = slash > backslash ? slash : backslash;
    const char *dot = strrchr(path, '.');
    if (dot == NULL || (base != NULL && dot < base)) {
        snprintf(output, output_size, "%s%s", path, extension);
        return;
    }
    size_t prefix = (size_t)(dot - path);
    snprintf(output, output_size, "%.*s%s", (int)prefix, path, extension);
}

/* Guest image pointers handed to the recovered natives. */
void *guest_text(const char *host_path)
{
    return igi_ptr(guest_strdup(host_path));
}

/* ---- stack-switch wrapper ---------------------------------------------- */

extern int igi1vm_call_on_guest_stack(uintptr_t stack_top,
                                       int (*body)(void *), void *context);

int run_on_guest_stack(int (*body)(void *), void *context)
{
    igi1vm_guest_mapping_init();
    if (getenv("IGI1VM_HOST_STACK") != NULL)
        return body(context);
    return igi1vm_call_on_guest_stack(igi1vm_guest_stack_top(), body, context);
}

/* ---- initialisation ----------------------------------------------------- */

static int initialise_recovered_runtime(void *ignored)
{
    (void)ignored;
    igi1vm_guest_data_init();
    igi1vm_clear_recovered_error();
    igi1vm_start_recovered_runtime();
    igi1vm_heap_arena_mark(&heap_mark_after_init);
    return 0;
}

igi1vm_status igi1vm_init(void)
{
    if (runtime_initialised)
        return IGI1VM_OK;
    if (run_on_guest_stack(initialise_recovered_runtime, NULL) != 0)
        return IGI1VM_ERROR_INTERNAL;
    runtime_initialised = 1;
    return IGI1VM_OK;
}

void prepare_command(void)
{
    if (runtime_initialised)
        igi1vm_heap_arena_restore(heap_mark_after_init);
    vm_session_detach();
    igi1vm_clear_recovered_error();
    igi1vm_fatal_jump_armed = 1;
}

/* Initialise the recovered QVM handler tables. */
void igi1vm_start_recovered_runtime(void)
{
    /* Script configuration normally set by Script_Init: line buffer length,
       argument limit and warning level. */
    *(uint32_t *)(g_mem + 0x00A969C4u) = 0x800u;
    *(uint32_t *)(g_mem + 0x00A969C0u) = 0x2000u;
    *(uint32_t *)(g_mem + 0x00A96598u) = 1u;
    *(uint32_t *)(g_mem + 0x00A9659Cu) = 0x100u;
    Script_InitSymbols();
    Qvm_Init();
    QvmAsm_Init();
}
