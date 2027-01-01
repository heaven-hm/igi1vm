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
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
    if (igi1vm_logging_enabled())
        fputs(text, stderr);
    return written;
}
