/*
 * Host file and resource I/O behind the recovered QVM natives.
 *
 * The recovered bodies open, read, write and stat files through the game's own
 * file/resource entry points (File_Open_004B1510, File_Load, Resource_Load,
 * ...).  This unit answers those boundary symbols directly from the host C
 * library, using a small fixed handle table whose entries are guest addresses
 * the recovered code can pass back.
 */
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
    const char *resolved = igi1vm_resolve_host_path(path, translated, sizeof translated);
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
    remove(igi1vm_resolve_host_path(text, translated, sizeof translated));
}

int File_Exists(const char *text)
{
    char translated[1200];
    struct stat info;
    return stat(igi1vm_resolve_host_path(text, translated, sizeof translated), &info) == 0;
}

int File_ParseMode(const char *text)
{
    (void)text;
    return 0;
}

void *File_Load(const char *text, int *size_out)
{
    char translated[1200];
    const char *resolved = igi1vm_resolve_host_path(text, translated, sizeof translated);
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
    if (stat(igi1vm_resolve_host_path(text, translated, sizeof translated), &info) != 0) {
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
    if (stat(igi1vm_resolve_host_path(text, translated, sizeof translated), &info) != 0)
        return 0;
    return S_ISREG(info.st_mode) ? 1 : 0;
}

uint32_t Resource_Load(uint32_t name, uint32_t *size_out)
{
    char translated[1200];
    const char *resolved = igi1vm_resolve_host_path((const void *)(uintptr_t)name, translated,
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
