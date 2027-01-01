/*
 * Host stub for an unrecovered retail helper.
 *
 * Unresolved_004A54A0 is called by Qvm_OpBinary and Qvm_DumpStack but its
 * body was never recovered; the call sites need the symbol to link and the
 * helper has no observable effect on the VM state they use.
 */
#include <stdint.h>

uint32_t Unresolved_004A54A0(void)
{
    return 0;
}
