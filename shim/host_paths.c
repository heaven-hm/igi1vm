/*
 * Host path translation behind the recovered file entry points.
 *
 * The game addresses files relative to its own device prefixes.  This unit
 * strips the LOCAL:/RESOURCE: device prefixes and converts Windows separators
 * to host separators, so recovered File and Resource calls resolve to plain
 * host paths.
 */
#include <stddef.h>
#include <string.h>
#include <strings.h>

#include "igi1vm_internal.h"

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

const char *igi1vm_resolve_host_path(const void *pointer, char *buffer,
                                      size_t buffer_size)
{
    const char *text = (const char *)igi1vm_host_pointer(pointer);
    return igi1vm_path_translate(text, buffer, buffer_size);
}
