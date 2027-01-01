/*
 * Host printf-style formatter behind Game_DataSymbolLoad.
 *
 * The recovered bodies hand their format string and up to twenty 32-bit
 * argument words to Game_DataSymbolLoad, the game's script-level formatter.
 * This unit substitutes the guest format dialects (%s reads a guest string,
 * %p prints a guest address, a float arrives as two 32-bit words) the way the
 * 32-bit retail call did and writes the text into the caller's buffer.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "igi1vm_internal.h"

extern uint8_t *g_mem;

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

static uint32_t render_guest_format(char *destination, size_t capacity,
                                    const char *format,
                                    const uintptr_t *arguments,
                                    int argument_count)
{
    size_t length = 0;
    int next_argument = 0;
    const char *cursor = format;
    while (*cursor != '\0' && length + 1 < capacity) {
        if (*cursor != '%') {
            destination[length++] = *cursor++;
            continue;
        }
        const char *spec_start = cursor++;
        if (*cursor == '%') {
            destination[length++] = '%';
            cursor++;
            continue;
        }
        char spec[32];
        size_t spec_length = 0;
        spec[spec_length++] = '%';
        while (*cursor != '\0' && strchr("-+ #0", *cursor) != NULL && spec_length < 24)
            spec[spec_length++] = *cursor++;
        while (isdigit((unsigned char)*cursor) && spec_length < 24)
            spec[spec_length++] = *cursor++;
        if (*cursor == '.') {
            spec[spec_length++] = *cursor++;
            while (isdigit((unsigned char)*cursor) && spec_length < 24)
                spec[spec_length++] = *cursor++;
        }
        while (*cursor == 'l' || *cursor == 'h')
            cursor++;
        char conversion = *cursor;
        if (conversion == '\0')
            break;
        cursor++;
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
            spec[spec_length++] = conversion;
            spec[spec_length] = '\0';
            piece_length = snprintf(piece, sizeof piece, spec, value);
        } else {
            piece_length = snprintf(piece, sizeof piece, "%s", spec_start);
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
    if (igi1vm_logging_enabled())
        fputs(text, stderr);
    return written;
}
