/*
 * Native dispatch between the recovered QVM bodies.
 *
 * The game's handler tables hold 32-bit code pointers.  Qvm_SetHandler stores
 * the address that igi_guest_function() resolves from a name; Qvm_CallHandler
 * and Reader_Refill read that address back and call it through
 * igi1vm_call_recovered(), which looks the address up in the generated table
 * and invokes the recovered C function directly.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "igi.h"
#include "igi1vm_internal.h"

void rt_native_method_enter(uint32_t address, const char *name,
                            unsigned argument_count, ...)
{
    (void)address;
    (void)name;
    (void)argument_count;
}

uint32_t igi1vm_lookup_symbol(const char *name)
{
    if (name == NULL)
        return 0u;
    for (size_t index = 0; index < QVM_RECOVERED_SYMBOL_COUNT; index++) {
        if (strcmp(QVM_RECOVERED_SYMBOLS[index].name, name) == 0)
            return QVM_RECOVERED_SYMBOLS[index].address;
    }
    return 0u;
}

const qvm_recovered_symbol *igi1vm_find_symbol_by_address(uint32_t address)
{
    for (size_t index = 0; index < QVM_RECOVERED_SYMBOL_COUNT; index++) {
        if (QVM_RECOVERED_SYMBOLS[index].address == address)
            return &QVM_RECOVERED_SYMBOLS[index];
    }
    return NULL;
}

uint32_t igi_guest_function(const char *function_name)
{
    uint32_t address = igi1vm_lookup_symbol(function_name);
    if (address == 0u)
        fprintf(stderr, "igi1vm: no recovered function named %s\n",
                function_name ? function_name : "(null)");
    return address;
}

uint32_t igi1vm_call_recovered(uint32_t address, size_t argument_count,
                                const uintptr_t *arguments)
{
    const qvm_recovered_symbol *symbol = igi1vm_find_symbol_by_address(address);
    if (symbol == NULL) {
        fprintf(stderr, "igi1vm: no recovered handler at 0x%08X\n", address);
        return 0u;
    }
    uintptr_t call_arguments[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    for (size_t index = 0; index < argument_count && index < 8; index++)
        call_arguments[index] = arguments[index];
    return symbol->call(call_arguments);
}

uint32_t igi_call_guest(uint32_t guest_address, uint32_t argument_count,
                        const uint32_t *argument_words)
{
    uintptr_t arguments[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    for (uint32_t index = 0; index < argument_count && index < 8; index++)
        arguments[index] = argument_words[index];
    return igi1vm_call_recovered(guest_address, argument_count, arguments);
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
