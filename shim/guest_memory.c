/*
 * Guest memory image for the standalone QVM tool.
 *
 * The recovered natives address the game's 32-bit address space directly.  We
 * map a 4 GiB-aligned 1 GiB image (the same layout the game runtime uses), so a
 * host pointer inside the image has the same low 32 bits as the guest address
 * the recovered code expects.  The tool's C stack is switched into the image's
 * stack region (see guest_stack.c), which means stack locals also round-trip
 * through the recovered code's 32-bit pointer stores.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "igi1vm_internal.h"

uint8_t *g_mem;
uint32_t g_guest_mem_size;

#define GUEST_NULL_GUARD     0x00010000u
#define GUEST_SCRATCH_BASE   0x00010000u
#define GUEST_SCRATCH_END    0x003FF000u
#define GUEST_STACK_BASE     0x01000000u
#define GUEST_STACK_TOP      0x017FF000u
#define GUEST_FRAME_BASE     0x01800000u
#define GUEST_FRAME_TOP      0x01EFF000u
#define GUEST_HEAP_BASE      0x02000000u
#define GUEST_HEAP_LIMIT     0x3F000000u

static uint32_t scratch_top = GUEST_SCRATCH_BASE;
static uint32_t frame_top = GUEST_FRAME_TOP;
static uint32_t heap_top = GUEST_HEAP_BASE;

#if defined(_WIN32)
static void map_guest_memory(void)
{
    void *raw = VirtualAlloc(NULL, 0x200000000ull, MEM_RESERVE, PAGE_NOACCESS);
    if (!raw) {
        fprintf(stderr, "igi1vm: VirtualAlloc failed\n");
        exit(2);
    }
    uintptr_t aligned = ((uintptr_t)raw + 0xFFFFFFFFull) & ~(uintptr_t)0xFFFFFFFFull;
    VirtualFree(raw, 0, MEM_RELEASE);
    void *base = VirtualAlloc((void *)aligned, (size_t)g_guest_mem_size,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base) {
        fprintf(stderr, "igi1vm: aligned VirtualAlloc failed\n");
        exit(2);
    }
    g_mem = (uint8_t *)base;
    if (((uintptr_t)g_mem & 0xFFFFFFFFull) != 0) {
        fprintf(stderr, "igi1vm: guest memory is not 4 GiB aligned\n");
        exit(2);
    }
}
#else
static void map_guest_memory(void)
{
    void *map = mmap(NULL, 0x200000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (map == MAP_FAILED) {
        perror("igi1vm: mmap guest space");
        exit(2);
    }
    uintptr_t raw = (uintptr_t)map;
    uintptr_t aligned = (raw + 0xFFFFFFFFull) & ~(uintptr_t)0xFFFFFFFFull;
    if (aligned > raw)
        munmap((void *)raw, (size_t)(aligned - raw));
    uintptr_t suffix = aligned + 0x100000000ull;
    uintptr_t end = raw + 0x200000000ull;
    if (end > suffix)
        munmap((void *)suffix, (size_t)(end - suffix));
    g_mem = (uint8_t *)aligned;
    if (((uintptr_t)g_mem & 0xFFFFFFFFull) != 0) {
        fprintf(stderr, "igi1vm: guest memory is not 4 GiB aligned\n");
        exit(2);
    }
    if (mprotect(g_mem + GUEST_NULL_GUARD, g_guest_mem_size - GUEST_NULL_GUARD,
                 PROT_READ | PROT_WRITE) != 0) {
        perror("igi1vm: mprotect guest space");
        exit(2);
    }
}
#endif

void igi1vm_guest_mapping_init(void)
{
    if (g_mem != NULL)
        return;
    g_guest_mem_size = 0x40000000u;
    map_guest_memory();
}

uintptr_t igi1vm_guest_stack_top(void)
{
    return (uintptr_t)(g_mem + GUEST_STACK_TOP);
}

uint32_t igi1vm_guest_stack_base(void)
{
    return GUEST_STACK_BASE;
}

/* ---- scratch arena ------------------------------------------------------ */

uint32_t scratch_alloc(uint32_t size, uint32_t align)
{
    if (align == 0)
        align = 4;
    uint32_t address = (scratch_top + align - 1u) & ~(align - 1u);
    if (address + size > GUEST_SCRATCH_END) {
        fprintf(stderr, "igi1vm: scratch arena exhausted (%u bytes)\n", size);
        exit(2);
    }
    scratch_top = address + size;
    memset(g_mem + address, 0, size);
    return address;
}

uint32_t scratch_top_address(void)
{
    return scratch_top;
}

void scratch_release(uint32_t mark)
{
    if (mark >= GUEST_SCRATCH_BASE && mark <= scratch_top)
        scratch_top = mark;
}

/* ---- recovered body stack frames ---------------------------------------- */

uint32_t src_guest_stack_alloc(uint32_t size)
{
    if (size > frame_top - GUEST_FRAME_BASE) {
        fprintf(stderr, "igi1vm: guest frame stack exhausted\n");
        exit(2);
    }
    frame_top -= size;
    return frame_top;
}

void src_guest_stack_free(uint32_t size)
{
    if (frame_top + size <= GUEST_FRAME_TOP)
        frame_top += size;
}

/* ---- guest heap --------------------------------------------------------- */

uint32_t guest_alloc(uint32_t size, uint32_t align)
{
    if (align < 4)
        align = 4;
    uint32_t address = (heap_top + align - 1u) & ~(align - 1u);
    if (size > GUEST_HEAP_LIMIT - address) {
        fprintf(stderr, "igi1vm: guest heap exhausted (%u bytes)\n", size);
        exit(2);
    }
    heap_top = address + size;
    memset(g_mem + address, 0, size);
    return address;
}

uint32_t guest_strdup(const char *text)
{
    size_t length = strlen(text) + 1;
    uint32_t address = guest_alloc((uint32_t)length, 4);
    memcpy(g_mem + address, text, length);
    return address;
}

void guest_heap_save(uint32_t *mark)
{
    *mark = heap_top;
}

void guest_heap_restore(uint32_t mark)
{
    if (mark >= GUEST_HEAP_BASE && mark <= heap_top)
        heap_top = mark;
}

void guest_heap_reset(void)
{
    heap_top = GUEST_HEAP_BASE;
    scratch_top = GUEST_SCRATCH_BASE;
    frame_top = GUEST_FRAME_TOP;
}

void igi1vm_heap_arena_mark(uint32_t *mark)
{
    *mark = heap_top;
}

void igi1vm_heap_arena_restore(uint32_t mark)
{
    if (mark >= GUEST_HEAP_BASE && mark <= heap_top)
        heap_top = mark;
    scratch_top = GUEST_SCRATCH_BASE;
    frame_top = GUEST_FRAME_TOP;
}

/* ---- host views of recovered addresses ---------------------------------- */

void *igi1vm_host_pointer(const void *pointer)
{
    uintptr_t value = (uintptr_t)pointer;
    if (value == 0)
        return NULL;
    if (value < 0x100000000ull)
        return (void *)(g_mem + (uint32_t)value);
    return (void *)value;
}
