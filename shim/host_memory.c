/*
 * Host memory manager behind the recovered QVM natives.
 *
 * The recovered bodies allocate through the game's memory manager (Mem_Alloc,
 * Mem_Free and the mode stack).  This unit answers those boundary symbols with
 * the guest heap; the mode stack is a no-op because nothing in the recovered
 * QVM path reads it.
 */
#include <stdint.h>

#include "igi1vm_internal.h"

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
