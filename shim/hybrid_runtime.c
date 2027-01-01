/*
 * Hybrid runtime: dispatch script-native calls to the original US retail
 * IGI.EXE code.
 *
 * The standalone VM executes QVM bytecode with the recovered C11 handlers.
 * In hybrid mode the game's own script-symbol table is built by the original
 * IGI.EXE registration routines, and a CALL to a script native is executed by
 * the original x86 function in Unicorn against the same guest image and VM
 * state.  Only the Win32 allocation primitives the engine uses are provided
 * by host shims.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unicorn/unicorn.h>

#include "igi.h"
#include "igi1vm_internal.h"
#include "script.h"
#include "qtask.h"

typedef struct igi1vm_script_registration {
    const char *name;
    uint32_t callback;
    uint32_t argument_count;
    uint32_t type_code;
} igi1vm_script_registration;

extern const igi1vm_script_registration IGI1VM_SCRIPT_REGISTRATIONS[];
extern const size_t IGI1VM_SCRIPT_REGISTRATION_COUNT;

#define HYBRID_STUB_BASE     0x70000000u
#define HYBRID_STUB_SIZE     0x00010000u
#define HYBRID_RETURN_SENTINEL 0x7D000000u
#define HYBRID_CALL_STACK_TOP 0x01FF0000u

typedef struct hybrid_import {
    uint32_t stub_address;
    char name[64];
} hybrid_import;

static uc_engine *hybrid_engine;
static int hybrid_ready;
static int hybrid_attempted;
static uint32_t hybrid_image_base;
static uint32_t hybrid_image_end;
static hybrid_import hybrid_imports[2048];
static int hybrid_import_count;
static uint32_t hybrid_last_error;
static uint32_t hybrid_tls[64];
static uint32_t hybrid_allocator_marker;
static int hybrid_script_initialised;
static uint32_t hybrid_root_task;

static uint32_t read_le16(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8);
}

static uint32_t read_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void write_u32(uint32_t address, uint32_t value)
{
    uint8_t *slot = g_mem + address;
    slot[0] = (uint8_t)value;
    slot[1] = (uint8_t)(value >> 8);
    slot[2] = (uint8_t)(value >> 16);
    slot[3] = (uint8_t)(value >> 24);
}

static uint32_t read_guest_u32(uint32_t address)
{
    return read_le32(g_mem + address);
}

static uint32_t guest_pointer_of(const void *pointer)
{
    uintptr_t address = (uintptr_t)pointer;
    if (address >= (uintptr_t)g_mem && address < (uintptr_t)g_mem + 0x40000000u)
        return (uint32_t)(address - (uintptr_t)g_mem);
    return (uint32_t)address;
}

static const hybrid_import *find_import(uint32_t stub_address)
{
    for (int index = 0; index < hybrid_import_count; index++)
        if (hybrid_imports[index].stub_address == stub_address)
            return &hybrid_imports[index];
    return NULL;
}

static void hybrid_set_register(uc_engine *engine, int register_id,
                                uint32_t value)
{
    (void)uc_reg_write(engine, register_id, &value);
}

static void hybrid_finish_stdcall(uc_engine *engine, uint32_t esp,
                                  uint32_t argument_count, uint32_t result)
{
    uint32_t return_address = read_guest_u32(esp);
    hybrid_set_register(engine, UC_X86_REG_EAX, result);
    hybrid_set_register(engine, UC_X86_REG_ESP, esp + 4u + argument_count * 4u);
    hybrid_set_register(engine, UC_X86_REG_EIP, return_address);
}

static void hybrid_hle_hook(uc_engine *engine, uint64_t address,
                            uint32_t size, void *user_data)
{
    (void)size;
    (void)user_data;
    const hybrid_import *entry = find_import((uint32_t)address);
    if (entry == NULL)
        return;
    uint32_t esp = 0;
    (void)uc_reg_read(engine, UC_X86_REG_ESP, &esp);
    uint32_t argument0 = read_guest_u32(esp + 4u);
    uint32_t argument1 = read_guest_u32(esp + 8u);
    uint32_t argument2 = read_guest_u32(esp + 12u);
    uint32_t argument3 = read_guest_u32(esp + 16u);
    const char *name = entry->name;

    if (strcmp(name, "GetProcessHeap") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 0x50000000u);
    } else if (strcmp(name, "HeapAlloc") == 0) {
        uint32_t wanted = argument2 == 0u ? 16u : argument2;
        uint32_t align = 16u;
        uint32_t result = guest_alloc(wanted + align, align);
        for (uint32_t offset = 0; offset < wanted; offset++)
            g_mem[result + offset] = 0;
        hybrid_finish_stdcall(engine, esp, 3, result);
    } else if (strcmp(name, "HeapFree") == 0) {
        hybrid_finish_stdcall(engine, esp, 3, 1u);
    } else if (strcmp(name, "HeapReAlloc") == 0) {
        uint32_t wanted = argument3 == 0u ? 16u : argument3;
        uint32_t result = guest_alloc(wanted, 16u);
        for (uint32_t offset = 0; offset < wanted; offset++)
            g_mem[result + offset] = 0;
        hybrid_finish_stdcall(engine, esp, 4, result);
    } else if (strcmp(name, "VirtualAlloc") == 0) {
        uint32_t wanted = argument1 == 0u ? 4096u : argument1;
        uint32_t result = guest_alloc(wanted, 4096u);
        for (uint32_t offset = 0; offset < wanted; offset++)
            g_mem[result + offset] = 0;
        hybrid_finish_stdcall(engine, esp, 4, result);
    } else if (strcmp(name, "VirtualFree") == 0) {
        hybrid_finish_stdcall(engine, esp, 3, 1u);
    } else if (strcmp(name, "GetLastError") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, hybrid_last_error);
    } else if (strcmp(name, "SetLastError") == 0) {
        hybrid_last_error = argument0;
        hybrid_finish_stdcall(engine, esp, 1, 0u);
    } else if (strcmp(name, "GetCurrentThreadId") == 0 ||
               strcmp(name, "GetCurrentProcessId") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 1u);
    } else if (strcmp(name, "GetTickCount") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 123456u);
    } else if (strcmp(name, "QueryPerformanceCounter") == 0) {
        if (argument0 != 0u) {
            write_u32(argument0, 123456u);
            write_u32(argument0 + 4u, 0u);
        }
        hybrid_finish_stdcall(engine, esp, 1, 1u);
    } else if (strcmp(name, "QueryPerformanceFrequency") == 0) {
        if (argument0 != 0u) {
            write_u32(argument0, 1000000u);
            write_u32(argument0 + 4u, 0u);
        }
        hybrid_finish_stdcall(engine, esp, 1, 1u);
    } else if (strcmp(name, "TlsAlloc") == 0) {
        uint32_t slot = 0u;
        while (slot < 64u && hybrid_tls[slot] != 0u)
            slot++;
        if (slot < 64u)
            hybrid_tls[slot] = 1u;
        hybrid_finish_stdcall(engine, esp, 0, slot < 64u ? slot : 0xFFFFFFFFu);
    } else if (strcmp(name, "TlsGetValue") == 0) {
        uint32_t slot = argument0 < 64u ? hybrid_tls[argument0] : 0u;
        hybrid_finish_stdcall(engine, esp, 1, slot);
    } else if (strcmp(name, "TlsSetValue") == 0) {
        if (argument0 < 64u)
            hybrid_tls[argument0] = argument1;
        hybrid_finish_stdcall(engine, esp, 2, 1u);
    } else if (strcmp(name, "TlsFree") == 0) {
        if (argument0 < 64u)
            hybrid_tls[argument0] = 0u;
        hybrid_finish_stdcall(engine, esp, 1, 1u);
    } else if (strcmp(name, "InitializeCriticalSection") == 0 ||
               strcmp(name, "EnterCriticalSection") == 0 ||
               strcmp(name, "LeaveCriticalSection") == 0 ||
               strcmp(name, "DeleteCriticalSection") == 0) {
        hybrid_finish_stdcall(engine, esp, 1, 0u);
    } else if (strcmp(name, "InterlockedIncrement") == 0) {
        uint32_t value = argument0 == 0u ? 0u : read_guest_u32(argument0) + 1u;
        if (argument0 != 0u)
            write_u32(argument0, value);
        hybrid_finish_stdcall(engine, esp, 1, value);
    } else if (strcmp(name, "InterlockedDecrement") == 0) {
        uint32_t value = argument0 == 0u ? 0u : read_guest_u32(argument0) - 1u;
        if (argument0 != 0u)
            write_u32(argument0, value);
        hybrid_finish_stdcall(engine, esp, 1, value);
    } else if (strcmp(name, "InterlockedExchange") == 0) {
        uint32_t previous = argument0 == 0u ? 0u : read_guest_u32(argument0);
        if (argument0 != 0u)
            write_u32(argument0, argument1);
        hybrid_finish_stdcall(engine, esp, 2, previous);
    } else if (strcmp(name, "GetLocaleInfoA") == 0) {
        const char *locale = "0409";
        uint32_t capacity = argument3;
        if (argument2 != 0u && capacity > 0u) {
            size_t length = strlen(locale);
            if (length + 1u > capacity)
                length = capacity - 1u;
            memcpy(g_mem + argument2, locale, length);
            g_mem[argument2 + length] = '\0';
        }
        hybrid_finish_stdcall(engine, esp, 4,
                              (uint32_t)strlen(locale) + 1u);
    } else if (strcmp(name, "ShowCursor") == 0) {
        hybrid_finish_stdcall(engine, esp, 1, 0u);
    } else if (strcmp(name, "mciSendCommandA") == 0) {
        hybrid_finish_stdcall(engine, esp, 4, 0u);
    } else if (strcmp(name, "DirectDrawEnumerateExA") == 0) {
        hybrid_finish_stdcall(engine, esp, 3, 0u);
    } else if (strcmp(name, "DirectDrawCreate") == 0) {
        hybrid_finish_stdcall(engine, esp, 3, 0x80004005u);
    } else if (strcmp(name, "DirectDrawCreateEx") == 0) {
        hybrid_finish_stdcall(engine, esp, 4, 0x80004005u);
    } else if (strcmp(name, "ExitProcess") == 0) {
        hybrid_finish_stdcall(engine, esp, 1, 0u);
    } else if (strcmp(name, "GetCurrentProcess") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 0xFFFFFFFFu);
    } else if (strcmp(name, "TerminateProcess") == 0) {
        hybrid_finish_stdcall(engine, esp, 2, 1u);
    } else if (strcmp(name, "FindFirstFileA") == 0) {
        hybrid_finish_stdcall(engine, esp, 2, 0xFFFFFFFFu);
    } else if (strcmp(name, "AVIFileInit") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 0u);
    } else if (strcmp(name, "mixerGetNumDevs") == 0) {
        hybrid_finish_stdcall(engine, esp, 0, 0u);
    } else if (strcmp(name, "ordinal_1") == 0) {
        hybrid_finish_stdcall(engine, esp, 3, 0x80004005u);
    } else if (strcmp(name, "MessageBoxA") == 0) {
        hybrid_finish_stdcall(engine, esp, 4, 1u);
    } else {
        fprintf(stderr, "hybrid: unsupported import %s\n", name);
        hybrid_finish_stdcall(engine, esp, 0, 0u);
    }
}


static void hybrid_unmapped_hook(uc_engine *engine, uc_mem_type type,
                                 uint64_t address, int size, int64_t value,
                                 void *user_data)
{
    (void)engine;
    (void)size;
    (void)value;
    (void)user_data;
    if (getenv("IGI1VM_HYBRID_TRACE") != NULL)
        fprintf(stderr, "hybrid: unmapped %d at 0x%08llX\n", (int)type,
                (unsigned long long)address);
}

static int hybrid_load_executable(const char *path)
{
    size_t length = 0;
    char error[256] = "";
    uint8_t *bytes = (uint8_t *)read_entire_file(path, &length, error,
                                                 sizeof error);
    if (bytes == NULL) {
        fprintf(stderr, "hybrid: %s\n", error);
        return 0;
    }
    if (length < 0x40 || bytes[0] != 'M' || bytes[1] != 'Z') {
        fprintf(stderr, "hybrid: '%s' is not a PE executable\n", path);
        free(bytes);
        return 0;
    }
    uint32_t pe_offset = read_le32(bytes + 0x3c);
    if (pe_offset + 0x18 >= length || memcmp(bytes + pe_offset, "PE\0\0", 4) != 0) {
        fprintf(stderr, "hybrid: '%s' has no PE header\n", path);
        free(bytes);
        return 0;
    }
    uint16_t section_count = (uint16_t)read_le16(bytes + pe_offset + 6);
    uint16_t optional_size = (uint16_t)read_le16(bytes + pe_offset + 20);
    uint8_t *optional = bytes + pe_offset + 24;
    if (read_le16(optional) != 0x10b) {
        fprintf(stderr, "hybrid: '%s' is not a PE32 image\n", path);
        free(bytes);
        return 0;
    }
    uint32_t image_base = read_le32(optional + 28);
    uint32_t image_size = read_le32(optional + 56);
    if (image_base >= 0x40000000u || image_base + image_size > 0x40000000u ||
        image_base + image_size < image_base) {
        fprintf(stderr, "hybrid: image 0x%08X+0x%08X is outside the guest space\n",
                image_base, image_size);
        free(bytes);
        return 0;
    }
    for (uint32_t offset = image_base; offset < image_base + image_size; offset++)
        g_mem[offset] = 0;
    uint8_t *section_table = optional + optional_size;
    for (uint16_t index = 0; index < section_count; index++) {
        uint8_t *section = section_table + (size_t)index * 40u;
        uint32_t virtual_size = read_le32(section + 8);
        uint32_t virtual_address = read_le32(section + 12);
        uint32_t raw_size = read_le32(section + 16);
        uint32_t raw_pointer = read_le32(section + 20);
        if (raw_pointer + raw_size > length)
            raw_size = length > raw_pointer ? (uint32_t)(length - raw_pointer) : 0u;
        uint32_t copy_size = raw_size < virtual_size ? raw_size : virtual_size;
        if (copy_size > 0u)
            memcpy(g_mem + image_base + virtual_address, bytes + raw_pointer,
                   copy_size);
    }
    hybrid_image_base = image_base;
    hybrid_image_end = image_base + image_size;

    uint32_t import_rva = read_le32(optional + 96 + 8);
    if (import_rva != 0u) {
        uint8_t *descriptor = g_mem + image_base + import_rva;
        for (uint32_t descriptor_index = 0; descriptor_index < 256;
             descriptor_index++) {
            uint32_t original_first_thunk = read_le32(descriptor + descriptor_index * 20 + 0);
            uint32_t name_rva = read_le32(descriptor + descriptor_index * 20 + 12);
            uint32_t first_thunk = read_le32(descriptor + descriptor_index * 20 + 16);
            if (original_first_thunk == 0u && name_rva == 0u && first_thunk == 0u)
                break;
            uint32_t thunk_rva = original_first_thunk != 0u ? original_first_thunk : first_thunk;
            if (first_thunk == 0u || thunk_rva == 0u)
                continue;
            for (uint32_t thunk_index = 0; thunk_index < 2048; thunk_index++) {
                uint32_t thunk = read_le32(g_mem + image_base + thunk_rva + thunk_index * 4u);
                if (thunk == 0u)
                    break;
                if (hybrid_import_count >= 2048)
                    break;
                hybrid_import *entry = &hybrid_imports[hybrid_import_count];
                entry->stub_address = HYBRID_STUB_BASE + (uint32_t)hybrid_import_count * 8u;
                if ((thunk & 0x80000000u) != 0u)
                    snprintf(entry->name, sizeof entry->name, "ordinal_%u", thunk & 0xFFFFu);
                else {
                    const char *import_name = (const char *)(g_mem + image_base + thunk + 2u);
                    snprintf(entry->name, sizeof entry->name, "%.63s", import_name);
                }
                write_u32(image_base + first_thunk + thunk_index * 4u,
                          entry->stub_address);
                hybrid_import_count++;
            }
        }
    }
    free(bytes);
    return 1;
}

static int hybrid_call_x86(uint32_t function_address, const uint32_t *arguments,
                           int argument_count, uint32_t *result)
{
    if (!hybrid_ready)
        return 0;
    uint32_t esp = HYBRID_CALL_STACK_TOP;
    for (int index = argument_count - 1; index >= 0; index--) {
        esp -= 4u;
        write_u32(esp, arguments[index]);
    }
    esp -= 4u;
    write_u32(esp, HYBRID_RETURN_SENTINEL);
    hybrid_set_register(hybrid_engine, UC_X86_REG_ESP, esp);
    hybrid_set_register(hybrid_engine, UC_X86_REG_EBP, 0u);
    hybrid_set_register(hybrid_engine, UC_X86_REG_EBX, 0u);
    hybrid_set_register(hybrid_engine, UC_X86_REG_ESI, 0u);
    hybrid_set_register(hybrid_engine, UC_X86_REG_EDI, 0u);
    uc_err status = uc_emu_start(hybrid_engine, function_address,
                                 HYBRID_RETURN_SENTINEL, 2000000u, 50000000u);
    if (status != UC_ERR_OK) {
        uint32_t eip = 0;
        (void)uc_reg_read(hybrid_engine, UC_X86_REG_EIP, &eip);
        fprintf(stderr, "hybrid: 0x%08X stopped: %s at 0x%08X\n",
                function_address, uc_strerror(status), eip);
        return 0;
    }
    uint32_t value = 0;
    (void)uc_reg_read(hybrid_engine, UC_X86_REG_EAX, &value);
    if (result != NULL)
        *result = value;
    return 1;
}

static const uint32_t hybrid_registration_functions[] = {
    0x005183D0u, /* TaskTypes_Open */
    0x00402FF0u, /* Config_RegisterScriptSymbols */
    0x00413DF0u, /* WeaponType_Init */
    0x00407290u, /* WeaponConfig_Init */
    0x0047B4B0u, /* GunShot_Init */
    0x00477E30u, /* Gun_Open */
    0x00477220u, /* GunParts_Open */
    0x00476730u, /* Grenade_Open */
    0x00476110u, /* M203_Open */
    0x00475AC0u, /* Mine_Open */
    0x00475380u, /* ProxMine_Open */
    0x00473ED0u, /* StationaryGun_Open */
    0x004739D0u, /* Mp5sd_Open */
    0x004733F0u, /* M16A2_Open */
    0x00472D00u, /* Dragunov_Open */
    0x00472A70u, /* Spas12_Open */
    0x00472670u, /* GunCA_Open */
    0x00470610u, /* Binocular_Open */
    0x00470410u, /* Medipack_Open */
    0x0046DF10u, /* KnifeStab_Init */
    0x0046DD00u, /* Gunx2_Init */
    0x00489560u, /* AIDetection_Init */
    0x0044EEB0u, /* HumanAI_RegisterConstants */
    0x00427FF0u, /* Missile_Open */
    0x004E6070u, /* SoundSys_Init */
    0x00484F30u, /* Mission_Init */
    0x0044CCA0u, /* HumanAI_RegisterFunctions */
    0x0045E450u, /* Human_Open */
    0x00407D60u, /* Material_Init */
    0x004EBE70u, /* AnimTrigger_Init */
    0x004C3450u, /* RigidDynCubeObj_Open */
    0x00401FC0u, /* Flow_Init */
    0x00488BB0u, /* LevelFlow_Init */
    0x004230A0u, /* ControlsMenu_Init */
    0x00485A40u, /* StatusMessageScreen_Init */
    0x00438390u, /* GunShotEffect_Init */
    0x0043E4F0u, /* GenericPhysicsMagicObj_Open */
    0x0043E8D0u, /* GenericPhysicsObj_Open */
    0x004D9A00u, /* MagicObj_Open */
    0x00449970u, /* Glass_Open */
    0x00449D30u, /* GlassShatter_Open */
    0x004464C0u, /* Door_Open */
    0x004403E0u, /* Ladder_Open */
    0x0042D2B0u, /* Rotor_Init */
    0x0042FF00u, /* Wheel_Init */
    0x00465BC0u, /* DeathZone_Open */
    0x004351E0u, /* CockpitShield_Init */
    0x004361D0u, /* Rudder_Init */
    0x00435D90u, /* Hatch_Init */
    0x00435870u, /* Gear_Init */
    0x0042BEB0u, /* Afterburner_Init */
    0x00427D90u, /* HitZone_Init */
    0x004272A0u, /* HeliDoor_Init */
    0x0046F2B0u, /* AIStationaryGun_Open */
    0x00426D90u, /* HeliWheel_Init */
    0x00426630u, /* CarDoor_Init */
    0x00448D30u, /* RadarDish_Open */
    0x004397C0u, /* AlarmLight_Init */
    0x00440FD0u, /* SCamera_Open */
    0x00427830u, /* RocketPod_Init */
    0x0043BFD0u, /* ExplodeMagicObj_Init */
    0x00443ED0u, /* Cabinet_Open */
    0x00406450u, /* HumanAIConfig_Init */
    0x004170A0u, /* MenuManager_Init */
    0x00424B90u, /* Cursor_Open */
    0x00423FC0u, /* MenuWindow_Init */
    0x00422B40u, /* ModelViewBox_Init */
    0x004223D0u, /* MenuFrame_Init */
    0x00421750u, /* MenuScreen_Init */
    0x00421430u, /* MenuButton_Init */
    0x00420CC0u, /* MenuText_Init */
    0x00420300u, /* MenuTextConditional_Init */
    0x0041F340u, /* SlideBar_Init */
    0x0041E690u, /* ListBox_Init */
    0x0041DC50u, /* ToggleBox_Init */
    0x0041D080u, /* InputBox_Init */
    0x0041C700u, /* AsciiBox_Init */
    0x0041B8E0u, /* ScrollListBox_Init */
    0x0041B310u, /* PictureBox_Init */
    0x0041AAF0u, /* TextBox_Init */
    0x0041A1E0u, /* TypeWriterBox_Init */
    0x004199F0u, /* DialogWindow_Init */
    0x00419760u, /* BackgroundFX_Init */
    0x004190E0u, /* MenuLoader_Init */
};



static int hybrid_symbol_exists(const char *name)
{
    uint32_t name_length = (uint32_t)strlen(name) + 1u;
    uint32_t name_address = guest_alloc(name_length, 1u);
    memcpy(g_mem + name_address, name, name_length);
    ScriptSymbol *symbol = NULL;
    const char *resolved =
        Script_FindSymbol((const char *)(uintptr_t)name_address, &symbol);
    return resolved != NULL && symbol != NULL;
}

static void hybrid_register_function(const igi1vm_script_registration *entry)
{
    if (hybrid_symbol_exists(entry->name))
        return;
    /* MenuManager_Create registers these names when the script creates its manager. */
    if (strncmp(entry->name, "MenuManager_", 12) == 0)
        return;
    uint32_t name_length = (uint32_t)strlen(entry->name) + 1u;
    uint32_t name_address = guest_alloc(name_length, 1u);
    memcpy(g_mem + name_address, entry->name, name_length);
    uint32_t arguments[4] = { name_address, entry->callback, 0u,
                              entry->argument_count };
    uint32_t register_function = 0x004B8890u;
    if (entry->type_code == 1u)
        register_function = 0x004B88C0u;
    else if (entry->type_code == 2u)
        register_function = 0x004B88F0u;
    uint32_t result = 0;
    (void)hybrid_call_x86(register_function, arguments, 4, &result);
}

static void hybrid_register_missing_functions(void)
{
    for (size_t index = 0; index < IGI1VM_SCRIPT_REGISTRATION_COUNT; index++)
        hybrid_register_function(&IGI1VM_SCRIPT_REGISTRATIONS[index]);
}


static const char *const hybrid_weapon_definitions[] = {
    "AK47", "APC", "BINOCULARS", "COLTANACONDA", "DESERTEAGLE",
    "DRAGUNOV", "FLASHBANG", "GLOCK", "GRENADE", "JACKHAMMER", "KNIFE",
    "M16A2", "M2HB", "MEDIPACK", "MIL", "MINIMI", "MP5SD",
    "PROXIMITYMINE", "RPG18", "SENTRYGUN", "SPAS12", "T80", "UZI", "UZIX2",
};

static const char *const hybrid_ammo_definitions[] = {
    "1000", "12", "127", "357", "44", "556", "762", "919",
    "DRAGUNOV", "FLASHBANG", "GRENADE", "M203", "MEDIPACK",
    "PROXIMITYMINE",
};

static void hybrid_preload_definition(const char *game_path, const char *category,
                                      const char *entry, const char *file_name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s/%s/%s", game_path, category, entry,
             file_name);
    Qvm *image = Qvm_Load(path, 0, 0);
    if (image == NULL)
        return;
    (void)Qvm_Run(image);
}

static void hybrid_preload_game_definitions(const char *game_path)
{
    for (size_t index = 0;
         index < sizeof hybrid_weapon_definitions / sizeof hybrid_weapon_definitions[0];
         index++)
        hybrid_preload_definition(game_path, "WEAPONS",
                                  hybrid_weapon_definitions[index], "WEAPON.QVM");
    for (size_t index = 0;
         index < sizeof hybrid_ammo_definitions / sizeof hybrid_ammo_definitions[0];
         index++)
        hybrid_preload_definition(game_path, "AMMO",
                                  hybrid_ammo_definitions[index], "AMMO.QVM");
}

static void hybrid_register_constant(const char *name, uint32_t value)
{
    uint32_t name_length = (uint32_t)strlen(name) + 1u;
    uint32_t name_address = guest_alloc(name_length, 1u);
    memcpy(g_mem + name_address, name, name_length);
    uint32_t arguments[2] = { name_address, value };
    uint32_t result = 0;
    (void)hybrid_call_x86(0x004B8810u, arguments, 2, &result);
}

int igi1vm_hybrid_is_game_address(uint32_t address)
{
    return hybrid_ready && address >= hybrid_image_base &&
           address < hybrid_image_end;
}

int igi1vm_hybrid_ensure_started(void)
{
    if (hybrid_ready)
        return 1;
    if (hybrid_attempted)
        return 0;
    hybrid_attempted = 1;

    const char *game_path = getenv("IGI_GAME_PATH");
    const char *exe_override = getenv("IGI_EXE");
    char executable[1024];
    if (exe_override != NULL && exe_override[0] != '\0')
        snprintf(executable, sizeof executable, "%s", exe_override);
    else if (game_path != NULL && game_path[0] != '\0')
        snprintf(executable, sizeof executable, "%s/IGI.EXE", game_path);
    else {
        fprintf(stderr, "hybrid: set IGI_GAME_PATH (or IGI_EXE) to the US retail game folder\n");
        return 0;
    }

    if (!hybrid_load_executable(executable))
        return 0;

    uc_err status = uc_open(UC_ARCH_X86, UC_MODE_32, &hybrid_engine);
    if (status != UC_ERR_OK) {
        fprintf(stderr, "hybrid: unicorn init failed: %s\n", uc_strerror(status));
        return 0;
    }
    status = uc_mem_map_ptr(hybrid_engine, 0x00010000u, 0x3FFF0000u,
                            UC_PROT_ALL, g_mem + 0x00010000u);
    if (status != UC_ERR_OK) {
        fprintf(stderr, "hybrid: mapping guest image failed: %s\n", uc_strerror(status));
        uc_close(hybrid_engine);
        hybrid_engine = NULL;
        return 0;
    }
    status = uc_mem_map(hybrid_engine, HYBRID_STUB_BASE, HYBRID_STUB_SIZE,
                        UC_PROT_READ | UC_PROT_EXEC);
    if (status != UC_ERR_OK) {
        fprintf(stderr, "hybrid: mapping import stubs failed: %s\n", uc_strerror(status));
        uc_close(hybrid_engine);
        hybrid_engine = NULL;
        return 0;
    }
    for (int index = 0; index < hybrid_import_count; index++)
        uc_mem_write(hybrid_engine, hybrid_imports[index].stub_address,
                     "\x90\x90\x90\x90", 4u);
    uc_hook unmapped_hook;
    uc_hook_add(hybrid_engine, &unmapped_hook, UC_HOOK_MEM_READ_UNMAPPED,
                (void *)hybrid_unmapped_hook, NULL, 0, 0xffffffffu);
    uc_hook_add(hybrid_engine, &unmapped_hook, UC_HOOK_MEM_WRITE_UNMAPPED,
                (void *)hybrid_unmapped_hook, NULL, 0, 0xffffffffu);
    uc_hook stub_hook;
    status = uc_hook_add(hybrid_engine, &stub_hook, UC_HOOK_CODE,
                         (void *)hybrid_hle_hook, NULL,
                         (uint64_t)HYBRID_STUB_BASE,
                         (uint64_t)(HYBRID_STUB_BASE + HYBRID_STUB_SIZE - 1u));
    if (status != UC_ERR_OK) {
        fprintf(stderr, "hybrid: installing import hook failed: %s\n", uc_strerror(status));
        uc_close(hybrid_engine);
        hybrid_engine = NULL;
        return 0;
    }
    hybrid_ready = 1;

    if (!hybrid_script_initialised) {
        uint32_t result = 0;
        /* AppMain_WinMain normally seeds the WinProc list before TaskTypes_Open. */
        for (uint32_t index = 0; index < 0x30u; index++)
            write_u32(0x005C8D28u + index * 4u, 0u);
        write_u32(0x005C8DF0u, 0x005C8DF4u);
        write_u32(0x005C8DF4u, 0u);
        write_u32(0x005C8DF8u, 0x005C8DF0u);
        g_mem[0x0048FDE0u] = 0xC3u; /* Mouse_Open: headless no-op */
        g_mem[0x0048FFF0u] = 0xC3u; /* Keyboard_Open: headless no-op */
        g_mem[0x00509980u] = 0xC3u; /* Joystick_Init: headless no-op */
        if (hybrid_call_x86(0x004B8B20u, NULL, 0, &result))
            hybrid_script_initialised = 1;
        else
            fprintf(stderr, "hybrid: Script_Init failed\n");
        for (size_t index = 0;
             index < sizeof hybrid_registration_functions / sizeof hybrid_registration_functions[0];
             index++) {
            (void)hybrid_call_x86(hybrid_registration_functions[index], NULL, 0,
                                  &result);
        }
        for (int index = 0; index < 0x180; index++) {
            if (g_mem[0x00AF5F05u + (uint32_t)index * 0x30u] != 0u &&
                read_guest_u32(0x00AF5EE0u + (uint32_t)index * 0x30u) == 0u)
                g_mem[0x00AF5F05u + (uint32_t)index * 0x30u] = 0u;
        }
        /* Top-level script natives that expect a current task use this root task. */
        {
            uint32_t root_type = 0;
            uint32_t created = 0;
            if (hybrid_call_x86(0x004018F0u, NULL, 0, &root_type)) {
                uint32_t task_arguments[3] = { 0u, root_type & 0xFFFFu, 0u };
                (void)hybrid_call_x86(0x004012A0u, task_arguments, 3, &created);
                hybrid_root_task = created;
            }
        }
        hybrid_register_constant("TASKTYPE_GUN",
                                 (uint32_t)read_le16(g_mem + 0x005BE3C6u));
        hybrid_register_constant("TASKTYPE_MINE",
                                 (uint32_t)read_le16(g_mem + 0x005BE3A0u));
        hybrid_register_missing_functions();
        if (game_path != NULL && game_path[0] != '\0')
            hybrid_preload_game_definitions(game_path);
        if (getenv("IGI1VM_HYBRID_TRACE") != NULL) {
            for (int index = 0; index < 0x180; index++) {
                if (g_mem[0x00AF5F05u + (uint32_t)index * 0x30u] != 0u) {
                    uint32_t name_pointer = read_guest_u32(0x00AF5EE0u + (uint32_t)index * 0x30u);
                    const char *name_text = name_pointer != 0u && name_pointer < 0x40000000u ?
                        (const char *)(g_mem + name_pointer) : "(null)";
                    fprintf(stderr, "hybrid: task type %d name=0x%08X \"%s\"\n",
                            index, name_pointer, name_text);
                }
            }
        }
    }
    return 1;
}

int igi1vm_hybrid_call_script_native(uint32_t handler, uint32_t *out_words,
                                     uint32_t data, void *args)
{
    if (!hybrid_ready)
        return 0;
    uint32_t arguments[3];
    arguments[0] = guest_pointer_of(out_words);
    arguments[1] = data != 0u ? data : hybrid_root_task;
    arguments[2] = guest_pointer_of(args);
    if (getenv("IGI1VM_HYBRID_TRACE") != NULL)
        fprintf(stderr, "hybrid-call: 0x%08X\n", handler);
    uint32_t returned = 0;
    if (!hybrid_call_x86(handler, arguments, 3, &returned))
        return 0;
    if (returned != 0u && returned < 0x40000000u)
        memcpy(out_words, g_mem + returned, 6u * sizeof(uint32_t));
    else if (returned == 0u)
        memset(out_words, 0, 6u * sizeof(uint32_t));
    else
        return 0;
    return 1;
}
