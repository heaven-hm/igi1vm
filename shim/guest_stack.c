/*
 * Run the tool on a C stack that lives inside the 4 GiB-aligned guest image.
 *
 * The recovered QVM bodies store stack addresses in 32-bit slots (as the 32-bit
 * retail game does).  When the C stack is inside g_mem, truncating `&local` to
 * 32 bits keeps the offset and igi_ptr(offset) resolves back to the same
 * address, so those stores round-trip exactly as they did in the game.
 */
#include <stdint.h>

#if defined(__aarch64__)
__attribute__((naked)) int igi1vm_call_on_guest_stack(uintptr_t stack_top,
                                                       int (*body)(void *),
                                                       void *context)
{
    __asm__ volatile(
        "stp x19, x30, [sp, #-16]!\n\t"
        "mov x19, sp\n\t"
        "mov sp, x0\n\t"
        "mov x0, x2\n\t"
        "blr x1\n\t"
        "mov sp, x19\n\t"
        "ldp x19, x30, [sp], #16\n\t"
        "ret\n\t");
}
#elif defined(__x86_64__)
__attribute__((naked)) int igi1vm_call_on_guest_stack(uintptr_t stack_top,
                                                       int (*body)(void *),
                                                       void *context)
{
    __asm__ volatile(
        "pushq %%rbx\n\t"
        "movq %%rsp, %%rbx\n\t"
        "movq %%rdi, %%rsp\n\t"
        "movq %%rdx, %%rdi\n\t"
        "call *%%rsi\n\t"
        "movq %%rbx, %%rsp\n\t"
        "popq %%rbx\n\t"
        "ret\n\t");
}
#else
int igi1vm_call_on_guest_stack(uintptr_t stack_top, int (*body)(void *),
                                void *context)
{
    (void)stack_top;
    return body(context);
}
#endif
