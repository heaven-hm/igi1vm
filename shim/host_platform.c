/*
 * Host platform services behind the recovered QVM natives.
 *
 * The recovered bodies call the game's own file/resource/memory/log entry
 * points (File_Open_004B1510, Resource_Load, Mem_Alloc, Asm_Error, ...).  This
 * file answers those boundary symbols directly from the host C library so the
 * tool runs with no game executable, device and VFS layer, or Win32 runtime.
 */
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "igi1vm_internal.h"

extern uint8_t *g_mem;

static inline void *igi_ptr(uintptr_t value)
{
    if (value == 0)
        return NULL;
    if (value < 0x100000000ull)
        return (void *)(g_mem + (uint32_t)value);
    return (void *)value;
}

/* ---- shared error state ------------------------------------------------- */

static char recovered_error[2048];
static int share_logging;

const char *igi1vm_last_recovered_error(void)
{
    return recovered_error;
}

void igi1vm_clear_recovered_error(void)
{
    recovered_error[0] = '\0';
}

void igi1vm_enable_logging(int enabled)
{
    share_logging = enabled;
}

static void record_error(const char *format, va_list arguments)
{
    vsnprintf(recovered_error, sizeof recovered_error, format, arguments);
    if (share_logging)
        fprintf(stderr, "igi1vm: %s\n", recovered_error);
}

/* Fatal path: the recovered body calls Error_Show and then loops forever.  We
 * abort the current command through the jump buffer instead of hanging. */
extern jmp_buf igi1vm_fatal_jump;
extern int igi1vm_fatal_jump_armed;

void Error_Show(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    record_error(format, arguments);
    va_end(arguments);
    if (igi1vm_fatal_jump_armed)
        longjmp(igi1vm_fatal_jump, 1);
    fprintf(stderr, "igi1vm: fatal: %s\n", recovered_error);
    exit(2);
}

uint32_t Asm_Error(void *assembly_context, const char *format, ...)
{
    (void)assembly_context;
    va_list arguments;
    va_start(arguments, format);
    record_error(format, arguments);
    va_end(arguments);
    *(uint32_t *)(g_mem + 0x00A43ED0u) += 1u;
    return 0;
}

uint32_t QvmAsm_Log(const char *format, ...)
{
    if (share_logging) {
        char text[1024];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(text, sizeof text, format, arguments);
        va_end(arguments);
        fputs(text, stderr);
    }
    return 0;
}

uint32_t QscGen_Error(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    record_error(format, arguments);
    va_end(arguments);
    *(uint32_t *)(g_mem + 0x00A442C8u) += 1u;
    return 0;
}

uint32_t QscGen_Log(const char *format, ...)
{
    if (share_logging) {
        char text[1024];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(text, sizeof text, format, arguments);
        va_end(arguments);
        fputs(text, stderr);
    }
    return 0;
}

uint32_t Script_Error(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    record_error(format, arguments);
    va_end(arguments);
    *(uint32_t *)(g_mem + 0x00A965A8u) = 1u;
    return 0;
}

uint32_t Script_Warning(const char *format, ...)
{
    if (share_logging) {
        char text[1024];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(text, sizeof text, format, arguments);
        va_end(arguments);
        fprintf(stderr, "igi1vm: warning: %s\n", text);
    }
    return 0;
}

/*
 * The recovered callers were compiled against an old-style declaration with no
 * prototype, so their arguments arrive in ordinary integer registers.  Each
 * conversion consumes one 32-bit word (two for %f), the way the 32-bit retail
 * call did.  The fixed parameter list keeps the caller and callee on the same
 * Apple arm64 convention (variadic arguments move to the stack there).
 */
#define IGI1VM_SYMBOL_LOAD_MAX_ARGS 20

static const char *guest_string(uintptr_t value)
{
    if (value == 0)
        return "(null)";
    if (value < 0x100000000ull)
        return (const char *)(g_mem + (uint32_t)value);
    return (const char *)value;
}

/*
 * Rewrite a "%g"-style decimal (possibly with an exponent) as fixed-point text
 * with at least one digit on each side of the point, the only float form the
 * assembler's grammar accepts (`-?[0-9]+\.[0-9]+`).
 */
static int expand_fixed_decimal(char *out, size_t capacity, const char *text)
{
    char digits[128];
    int digit_count = 0;
    int fractional_digits = 0;
    int negative = 0;
    int point_seen = 0;
    size_t at = 0;
    if (text[at] == '-') {
        negative = 1;
        at++;
    } else if (text[at] == '+') {
        at++;
    }
    while (text[at] != '\0' && text[at] != 'e' && text[at] != 'E') {
        if (text[at] == '.') {
            point_seen = 1;
        } else if (isdigit((unsigned char)text[at])) {
            if (digit_count < (int)sizeof digits - 1)
                digits[digit_count++] = text[at];
            if (point_seen)
                fractional_digits++;
        }
        at++;
    }
    digits[digit_count] = '\0';
    int exponent = 0;
    if (text[at] == 'e' || text[at] == 'E') {
        int sign = 1;
        at++;
        if (text[at] == '-') {
            sign = -1;
            at++;
        } else if (text[at] == '+') {
            at++;
        }
        while (isdigit((unsigned char)text[at])) {
            exponent = exponent * 10 + (text[at] - '0');
            at++;
        }
        exponent *= sign;
    }
    int point_position = digit_count + exponent - fractional_digits;
    char result[512];
    int length = 0;
    if (negative)
        result[length++] = '-';
    if (point_position <= 0) {
        result[length++] = '0';
        result[length++] = '.';
        for (int zero = 0; zero < -point_position && length < (int)sizeof result - 2; zero++)
            result[length++] = '0';
        for (int index = 0; index < digit_count && length < (int)sizeof result - 2; index++)
            result[length++] = digits[index];
    } else if (point_position >= digit_count) {
        for (int index = 0; index < digit_count; index++)
            result[length++] = digits[index];
        for (int index = digit_count; index < point_position; index++)
            result[length++] = '0';
        result[length++] = '.';
        result[length++] = '0';
    } else {
        for (int index = 0; index < point_position; index++)
            result[length++] = digits[index];
        result[length++] = '.';
        for (int index = point_position; index < digit_count; index++)
            result[length++] = digits[index];
    }
    result[length] = '\0';
    return snprintf(out, capacity, "%s", result);
}

/*
 * Format a float for the disassembler.  The retail format is "%f", which the
 * assembler's grammar accepts but six decimals both lose the low bits of the
 * value and cannot express values far from 1; a "%g" form would need an
 * exponent the grammar rejects.  Emit the shortest fixed-point decimal that
 * reads back as the same single-precision value.
 */
static int format_single_fixed(char *out, size_t capacity, double value)
{
    float single = (float)value;
    if (isnan(single) || isinf(single))
        return snprintf(out, capacity, "%f", value);
    if (single == 0.0f)
        return snprintf(out, capacity, signbit(single) ? "-0.0" : "0.0");
    char digits[64];
    for (int precision = 1; precision <= 9; precision++) {
        snprintf(digits, sizeof digits, "%.*g", precision, (double)single);
        if ((float)strtod(digits, NULL) == single)
            return expand_fixed_decimal(out, capacity, digits);
    }
    snprintf(digits, sizeof digits, "%.9g", (double)single);
    return expand_fixed_decimal(out, capacity, digits);
}

static uint32_t render_guest_format(char *destination, size_t capacity,
                                    const char *format,
                                    const uintptr_t *arguments,
                                    int argument_count)
{
    size_t length = 0;
    size_t at = 0;
    int next_argument = 0;
    while (format[at] != '\0' && length + 1 < capacity) {
        if (format[at] != '%') {
            destination[length++] = format[at++];
            continue;
        }
        size_t spec_start = at++;
        if (format[at] == '%') {
            destination[length++] = '%';
            at++;
            continue;
        }
        char spec[32];
        size_t spec_length = 0;
        spec[spec_length++] = '%';
        while (format[at] != '\0' && strchr("-+ #0", format[at]) != NULL && spec_length < 24)
            spec[spec_length++] = format[at++];
        while (isdigit((unsigned char)format[at]) && spec_length < 24)
            spec[spec_length++] = format[at++];
        if (format[at] == '.') {
            spec[spec_length++] = format[at++];
            while (isdigit((unsigned char)format[at]) && spec_length < 24)
                spec[spec_length++] = format[at++];
        }
        while (format[at] == 'l' || format[at] == 'h')
            at++;
        char conversion = format[at];
        if (conversion == '\0')
            break;
        at++;
        char piece[512];
        int piece_length = 0;
        if (conversion == 's') {
            uintptr_t value = next_argument < argument_count ? arguments[next_argument++] : 0;
            const char *text = guest_string(value);
            spec[spec_length++] = 's';
            spec[spec_length] = '\0';
            piece_length = snprintf(piece, sizeof piece, spec, text);
        } else if (conversion == 'p') {
            uintptr_t value = next_argument < argument_count ? arguments[next_argument++] : 0;
            if (value >= (uintptr_t)g_mem && value < (uintptr_t)g_mem + 0x40000000ull)
                value -= (uintptr_t)g_mem;
            piece_length = snprintf(piece, sizeof piece, "%08X", (unsigned)(uint32_t)value);
        } else if (conversion == 'd' || conversion == 'i') {
            uintptr_t raw = next_argument < argument_count ? arguments[next_argument++] : 0;
            spec[spec_length++] = 'd';
            spec[spec_length] = '\0';
            piece_length = snprintf(piece, sizeof piece, spec, (int)(int32_t)(uint32_t)raw);
        } else if (conversion == 'u' || conversion == 'x' || conversion == 'X') {
            uintptr_t raw = next_argument < argument_count ? arguments[next_argument++] : 0;
            spec[spec_length++] = conversion;
            spec[spec_length] = '\0';
            piece_length = snprintf(piece, sizeof piece, spec, (unsigned)(uint32_t)raw);
        } else if (conversion == 'c') {
            uintptr_t raw = next_argument < argument_count ? arguments[next_argument++] : 0;
            piece_length = snprintf(piece, sizeof piece, "%c", (int)(uint32_t)raw);
        } else if (conversion == 'f' || conversion == 'g' || conversion == 'e') {
            int low_index = next_argument;
            int high_index = next_argument + 1;
            next_argument += 2;
            uint64_t low = low_index < argument_count ? (uint64_t)(uint32_t)arguments[low_index] : 0;
            uint64_t high = high_index < argument_count ? (uint64_t)(uint32_t)arguments[high_index] : 0;
            double value;
            uint64_t bits = low | (high << 32);
            memcpy(&value, &bits, sizeof value);
            if (conversion == 'f') {
                piece_length = format_single_fixed(piece, sizeof piece, value);
            } else {
                spec[spec_length++] = conversion;
                spec[spec_length] = '\0';
                piece_length = snprintf(piece, sizeof piece, spec, value);
            }
        } else {
            piece_length = 0;
            for (size_t index = 0; index < at - spec_start && piece_length < (int)sizeof piece - 1; index++)
                piece[piece_length++] = format[spec_start + index];
            piece[piece_length] = '\0';
        }
        if (piece_length < 0)
            piece_length = 0;
        for (int index = 0; index < piece_length && length + 1 < capacity; index++)
            destination[length++] = piece[index];
    }
    destination[length] = '\0';
    return (uint32_t)length;
}

uint32_t Game_DataSymbolLoad(uint8_t *destination, const char *format,
                             uintptr_t argument0, uintptr_t argument1,
                             uintptr_t argument2, uintptr_t argument3,
                             uintptr_t argument4, uintptr_t argument5,
                             uintptr_t argument6, uintptr_t argument7,
                             uintptr_t argument8, uintptr_t argument9,
                             uintptr_t argument10, uintptr_t argument11,
                             uintptr_t argument12, uintptr_t argument13,
                             uintptr_t argument14, uintptr_t argument15,
                             uintptr_t argument16, uintptr_t argument17,
                             uintptr_t argument18, uintptr_t argument19)
{
    char text[1024];
    uint32_t written = 0;
    uintptr_t arguments[IGI1VM_SYMBOL_LOAD_MAX_ARGS] = {
        argument0, argument1, argument2, argument3, argument4,
        argument5, argument6, argument7, argument8, argument9,
        argument10, argument11, argument12, argument13, argument14,
        argument15, argument16, argument17, argument18, argument19
    };
    if (format == NULL) {
        if (destination != NULL)
            destination[0] = '\0';
        return 0;
    }
    format = guest_string((uintptr_t)format);
    written = render_guest_format(text, sizeof text, format, arguments,
                                  IGI1VM_SYMBOL_LOAD_MAX_ARGS);
    if (destination != NULL)
        memcpy(destination, text, strlen(text) + 1);
    if (share_logging)
        fputs(text, stderr);
    return written;
}

uint32_t Unresolved_004A54A0(void)
{
    return 0;
}

/* ---- path translation --------------------------------------------------- */

const char *igi1vm_path_translate(const char *game_path, char *buffer,
                                   size_t buffer_size)
{
    const char *path = game_path;
    if (path == NULL)
        path = "";
    if (strncasecmp(path, "LOCAL:", 6) == 0)
        path += 6;
    else if (strncasecmp(path, "RESOURCE:", 9) == 0)
        path += 9;
    size_t used = 0;
    while (*path != '\0' && used + 1 < buffer_size) {
        buffer[used++] = (*path == '\\') ? '/' : *path;
        path++;
    }
    buffer[used] = '\0';
    return buffer;
}

static const char *resolved_path(const void *pointer, char *buffer,
                                 size_t buffer_size)
{
    const char *text = (const char *)igi1vm_host_pointer(pointer);
    return igi1vm_path_translate(text, buffer, buffer_size);
}

/* ---- file handles ------------------------------------------------------- */

#define FILE_HANDLE_BASE 0x00E00000u
#define FILE_HANDLE_STRIDE 16u
#define FILE_HANDLE_COUNT 64u

typedef struct host_file {
    FILE *stream;
    char path[1024];
} host_file;

static host_file host_files[FILE_HANDLE_COUNT];

static host_file *resolve_file(const void *file)
{
    uintptr_t value = (uintptr_t)file;
    if (value >= 0x100000000ull)
        value &= 0xFFFFFFFFull;
    if (value < FILE_HANDLE_BASE)
        return NULL;
    uint32_t index = (uint32_t)(value - FILE_HANDLE_BASE) / FILE_HANDLE_STRIDE;
    if (index >= FILE_HANDLE_COUNT || host_files[index].stream == NULL)
        return NULL;
    return &host_files[index];
}

int32_t *File_Open_004B1510(char *path, uint32_t mode)
{
    char translated[1200];
    const char *resolved = resolved_path(path, translated, sizeof translated);
    const char *mode_text = (const char *)igi1vm_host_pointer((const void *)(uintptr_t)mode);
    if (mode_text == NULL || mode_text[0] == '\0')
        mode_text = "rb";
    for (uint32_t index = 0; index < FILE_HANDLE_COUNT; index++) {
        if (host_files[index].stream != NULL)
            continue;
        FILE *stream = fopen(resolved, mode_text);
        if (stream == NULL)
            return NULL;
        host_files[index].stream = stream;
        snprintf(host_files[index].path, sizeof host_files[index].path, "%s", resolved);
        return (int32_t *)igi_ptr(FILE_HANDLE_BASE + index * FILE_HANDLE_STRIDE);
    }
    return NULL;
}

void File_Close(void *file)
{
    host_file *handle = resolve_file(file);
    if (handle == NULL)
        return;
    fclose(handle->stream);
    handle->stream = NULL;
}

void igi1vm_close_host_files(void)
{
    for (uint32_t index = 0; index < FILE_HANDLE_COUNT; index++) {
        if (host_files[index].stream != NULL) {
            fclose(host_files[index].stream);
            host_files[index].stream = NULL;
        }
    }
}

int File_Write(void *file, const void *data, int size)
{
    host_file *handle = resolve_file(file);
    if (handle == NULL || size < 0)
        return 0;
    const void *source = igi1vm_host_pointer(data);
    return (int)fwrite(source, 1, (size_t)size, handle->stream);
}

int File_Read(void *file, void *buffer, int size)
{
    host_file *handle = resolve_file(file);
    if (handle == NULL || size < 0)
        return 0;
    void *destination = igi1vm_host_pointer(buffer);
    return (int)fread(destination, 1, (size_t)size, handle->stream);
}

int File_GetSize(void *file)
{
    host_file *handle = resolve_file(file);
    if (handle == NULL)
        return 0;
    long current = ftell(handle->stream);
    fseek(handle->stream, 0, SEEK_END);
    long size = ftell(handle->stream);
    fseek(handle->stream, current, SEEK_SET);
    return (int)size;
}

int File_GetError(void *file)
{
    host_file *handle = resolve_file(file);
    return (handle == NULL) ? -1 : ferror(handle->stream);
}

int File_Control(void *file, int value)
{
    (void)value;
    host_file *handle = resolve_file(file);
    if (handle == NULL)
        return -1;
    fflush(handle->stream);
    return 0;
}

void File_Delete(const char *text)
{
    char translated[1200];
    remove(resolved_path(text, translated, sizeof translated));
}

int File_Exists(const char *text)
{
    char translated[1200];
    struct stat info;
    return stat(resolved_path(text, translated, sizeof translated), &info) == 0;
}

int File_ParseMode(const char *text)
{
    (void)text;
    return 0;
}

void *File_Load(const char *text, int *size_out)
{
    char translated[1200];
    const char *resolved = resolved_path(text, translated, sizeof translated);
    FILE *stream = fopen(resolved, "rb");
    if (stream == NULL) {
        if (size_out != NULL)
            *size_out = 0;
        return NULL;
    }
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    fseek(stream, 0, SEEK_SET);
    if (size < 0) {
        fclose(stream);
        return NULL;
    }
    uint32_t block = guest_alloc((uint32_t)size + 1u, 4);
    size_t read = fread(g_mem + block, 1, (size_t)size, stream);
    fclose(stream);
    g_mem[block + read] = 0;
    if (size_out != NULL)
        *size_out = (int)read;
    return igi_ptr(block);
}

void File_Unload(void *data)
{
    (void)data;
}

char *File_GetExpandedPath(void)
{
    return NULL;
}

int File_GetTime(void *time_out, const char *text)
{
    char translated[1200];
    struct stat info;
    if (time_out == NULL)
        return 0;
    uint32_t *words = (uint32_t *)igi1vm_host_pointer(time_out);
    if (stat(resolved_path(text, translated, sizeof translated), &info) != 0) {
        words[0] = 0;
        words[1] = 0;
        return 0;
    }
    words[0] = (uint32_t)info.st_mtime;
    words[1] = 0;
    return 1;
}

int32_t File_CompareTime(const void *first, const void *second)
{
    const uint32_t *left = (const uint32_t *)igi1vm_host_pointer(first);
    const uint32_t *right = (const uint32_t *)igi1vm_host_pointer(second);
    if (left[0] < right[0])
        return -1;
    if (left[0] > right[0])
        return 1;
    return 0;
}

int32_t File_ResolvePath(void)
{
    return 0;
}

uint32_t File_WriteUnused(void)
{
    return 0;
}

/* ---- resources ---------------------------------------------------------- */

int Resource_Exists(const char *text)
{
    char translated[1200];
    struct stat info;
    if (stat(resolved_path(text, translated, sizeof translated), &info) != 0)
        return 0;
    return S_ISREG(info.st_mode) ? 1 : 0;
}

uint32_t Resource_Load(uint32_t name, uint32_t *size_out)
{
    char translated[1200];
    const char *resolved = resolved_path((const void *)(uintptr_t)name, translated,
                                         sizeof translated);
    FILE *stream = fopen(resolved, "rb");
    if (stream == NULL) {
        if (size_out != NULL)
            *size_out = 0;
        return 0;
    }
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    fseek(stream, 0, SEEK_SET);
    if (size < 0) {
        fclose(stream);
        return 0;
    }
    uint32_t block = guest_alloc((uint32_t)size + 1u, 4);
    size_t read = fread(g_mem + block, 1, (size_t)size, stream);
    fclose(stream);
    g_mem[block + read] = 0;
    if (size_out != NULL)
        *size_out = (uint32_t)read;
    return block;
}

uint32_t Resource_Unload(uint32_t name)
{
    (void)name;
    return 0;
}

uint32_t Resource_Flush(uint32_t handle)
{
    (void)handle;
    return 0;
}

int Resource_GetTime(int *out, const char *text)
{
    return File_GetTime(out, text);
}

int32_t Resource_CompareTime(const int *first, const int *second)
{
    return File_CompareTime(first, second);
}

/* ---- memory ------------------------------------------------------------- */

uint32_t Mem_Alloc(uint32_t size, uint32_t align)
{
    return guest_alloc(size, align);
}

void Mem_Free(void *data)
{
    (void)data;
}

void Mem_Init(void)
{
}

void Mem_SetDefaultMode(void)
{
}

void Mem_ClearMode(void)
{
}

uint32_t Mem_PushMode(uint8_t mode)
{
    (void)mode;
    return 0;
}

void Mem_PopMode(void)
{
}

char Mem_GetMode(void)
{
    return 0;
}

/* ---- CRT helpers used by the parser ------------------------------------ */

uint32_t Crt_CharToUpper(char character)
{
    return (uint32_t)(uint8_t)toupper((unsigned char)character);
}

uint32_t Crt_AsciiToInt(const char *text)
{
    return (uint32_t)atoi((const char *)igi1vm_host_pointer(text));
}

size_t Crt_StringLength(const char *text)
{
    return strlen((const char *)igi1vm_host_pointer(text));
}

char *Crt_StringCopyBounded(char *destination, const char *source, size_t count)
{
    char *dest = (char *)igi1vm_host_pointer(destination);
    const char *src = (const char *)igi1vm_host_pointer(source);
    if (count == 0)
        return dest;
    size_t index = 0;
    for (; index < count; index++) {
        dest[index] = src[index];
        if (src[index] == '\0')
            break;
    }
    for (; index < count; index++)
        dest[index] = '\0';
    return dest;
}

double crt_atof(const char *text)
{
    return strtod((const char *)igi1vm_host_pointer(text), NULL);
}

char *crt_strncat(char *destination, const char *source, uint32_t count)
{
    char *dest = (char *)igi1vm_host_pointer(destination);
    const char *src = (const char *)igi1vm_host_pointer(source);
    strncat(dest, src, (size_t)count);
    return dest;
}

double ROUND(double value)
{
    return rint(value);
}

uint32_t CARRY4(uint32_t left, uint32_t right)
{
    return (uint32_t)(left + right) < left ? 1u : 0u;
}

/* ---- application context getters --------------------------------------- */

int AppContext_GetCompileScripts(void)
{
    return 0;
}

int AppContext_GetQvmOnly(void)
{
    return 0;
}
