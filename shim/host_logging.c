/*
 * Host logging and error sinks behind the recovered QVM natives.
 *
 * The recovered bodies report through the game's own error and log entry
 * points (Error_Show, Asm_Error, Script_Error, QvmAsm_Log, QscGen_Error,
 * Script_Warning).  This unit answers those boundary symbols from the host C
 * library: the message lands in the shared recovered-error buffer that the
 * command layer surfaces, and is mirrored to stderr when logging is enabled.
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "igi1vm_internal.h"

extern uint8_t *g_mem;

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

int igi1vm_logging_enabled(void)
{
    return share_logging;
}

