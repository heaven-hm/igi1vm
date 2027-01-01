/*
 * Host C runtime helpers used by the recovered parser.
 *
 * The recovered bodies call the game's own C runtime wrappers (Crt_CharToUpper,
 * Crt_AsciiToInt, Crt_StringLength, Crt_StringCopyBounded, crt_atof,
 * crt_strncat) plus two arithmetic helpers (ROUND, CARRY4).  This unit answers
 * them from the host C library, translating guest string and buffer pointers.
 */
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_internal.h"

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
