/*
 * Project I.G.I. (2000) - decompiled function 004BB270
 *
 * Name      : QvmAsm_Assemble
 * Module    : qtask
 * Signature : int QvmAsm_Assemble(const char * text, const char * text2)
 * Evidence  : CFG gate PASS, structural score 0.967, confidence 5/6
 * Naming    : reference-verified-callgraph (callgraph)
 * Target    : IGI.EXE, US retail v1.0
 * Binary    : SHA-256 dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01
 *
 * Recovered with Ghidra 12.2 and BinaryNinja from the retail executable. The C below is a
 * reading aid for the original machine code, not the original source.
 * See docs/EVIDENCE.md for how each function was recovered and named.
 */
#include "qtask.h"
#include <string.h>

int QvmAsm_Assemble(const char * text, const char * text2)
{
  text = (const char *)igi_ptr((uintptr_t)(text));
  text2 = (const char *)igi_ptr((uintptr_t)(text2));
  uint32_t path = (uint32_t)igi_guest_addr(((const void *)igi_ptr((uintptr_t)((text)))));
  uint32_t source = (uint32_t)igi_guest_addr(((const void *)igi_ptr((uintptr_t)((text2)))));
  uint8_t * uintPtr1;
  char charValue2;
  uint32_t * uintPtr3;
  uint8_t byteValue4;
  int32_t open_004B1510;
  int32_t intValue6;
  uint32_t uintValue7;
  uint8_t * bytePtr8;
  uint32_t uintValue9;
  uint32_t uintValue10;
  int32_t intValue11;
  uint8_t * bytePtr12;
  uint8_t * bytePtr13;
  uint32_t * uintPtr14;
  int32_t * ptrVal15;
  int32_t * ptrVal16;
  uint32_t * uintPtr17;
  char * charPtr18;
  bool byteValue19;
  int32_t localVar_644;
  int32_t * localVar_640;
  int32_t localVar_63c;
  int32_t localVar_638;
  uint8_t localVar_634 [12];
  int32_t localVar_628 [2];
  int32_t localVar_620 [20];
  uint8_t * localVar_60c;
  uint8_t * localVar_608;
  uint32_t create;
  int32_t * localVar_600;
  int32_t localVar_5fc;
  int32_t ** localVar_5f8;
  uint32_t * localVar_5f4;
  uint32_t localVar_5f0;
  uint32_t ** localVar_5ec;
  uint32_t * localVar_5e8;
  uint32_t localVar_5e4;
  uint32_t ** localVar_5e0;
  uint32_t * localVar_5dc;
  uint32_t localVar_5d8;
  uint32_t ** localVar_5d4;
  uint32_t localVar_5d0;
  int32_t localVar_5cc;
  uint32_t localVar_5c8;
  uint8_t localVar_header [0x3c] __attribute__((aligned(4)));
#define localVar_5c4 localVar_header[0]
#define localVar_5c3 localVar_header[1]
#define localVar_5c localVar_header[2]
#define localVar_5c1 localVar_header[3]
#define localVar_5c0 (*(uint32_t *)(localVar_header + 4))
#define localVar_5bc (*(uint32_t *)(localVar_header + 8))
#define localVar_5b8 (*(uint32_t *)(localVar_header + 0x0c))
#define localVar_5b4 (*(int32_t *)(localVar_header + 0x10))
#define localVar_5b0 (*(int32_t *)(localVar_header + 0x14))
#define localVar_5ac (*(int32_t *)(localVar_header + 0x18))
#define localVar_5a8 (*(int32_t *)(localVar_header + 0x1c))
#define localVar_5a4 (*(int32_t *)(localVar_header + 0x20))
#define localVar_5a0 (*(int32_t *)(localVar_header + 0x24))
#define localVar_59c (*(int32_t *)(localVar_header + 0x28))
#define localVar_598 (*(int32_t *)(localVar_header + 0x2c))
#define localVar_594 (*(int32_t *)(localVar_header + 0x30))
#define localVar_590 (*(uint32_t *)(localVar_header + 0x34))
#define localVar_58c (*(uint32_t *)(localVar_header + 0x38))
  uint8_t localVar_588 [20];
  uint8_t localVar_574 [32];
  char localVar_554 [0x104];
  char *localVar_550 = localVar_554 + 4;
  char *localVar_54c = localVar_554 + 8;
  char *localVar_548 = localVar_554 + 0xc;
#define localVar_544 localVar_554[0x10]
  uint8_t localVar_token [0x2c8];
  uint8_t *localVar_450 = localVar_token;
  uint8_t *localVar_448 = localVar_token + 8;
  int32_t localVar_18c;
  uint8_t localVar_188 [392];

  intValue11 = 0;
  open_004B1510 = Regex_Match(((int *)igi_ptr((uintptr_t)((0)))), ((int *)igi_ptr((uintptr_t)((0)))), ((const char *)igi_ptr((uintptr_t)((string_text_00547970)))), ((const char *)igi_ptr((uintptr_t)((path)))), (int)(0));
  if (open_004B1510 == 0) {
    localVar_554[0] = string_LOCAL_qvmbin_tmp_0054794c[0];
    localVar_554[1] = string_LOCAL_qvmbin_tmp_0054794c[1];
    localVar_554[2] = string_LOCAL_qvmbin_tmp_0054794c[2];
    localVar_554[3] = string_LOCAL_qvmbin_tmp_0054794c[3];
    localVar_550[0] = string_LOCAL_qvmbin_tmp_0054794c[4];
    localVar_550[1] = string_LOCAL_qvmbin_tmp_0054794c[5];
    localVar_550[2] = string_LOCAL_qvmbin_tmp_0054794c[6];
    localVar_550[3] = string_LOCAL_qvmbin_tmp_0054794c[7];
    localVar_54c[0] = string_LOCAL_qvmbin_tmp_0054794c[8];
    localVar_54c[1] = string_LOCAL_qvmbin_tmp_0054794c[9];
    localVar_54c[2] = string_LOCAL_qvmbin_tmp_0054794c[10];
    localVar_54c[3] = string_LOCAL_qvmbin_tmp_0054794c[0xb];
    localVar_548[0] = string_LOCAL_qvmbin_tmp_0054794c[0xc];
    localVar_548[1] = string_LOCAL_qvmbin_tmp_0054794c[0xd];
    localVar_548[2] = string_LOCAL_qvmbin_tmp_0054794c[0xe];
    localVar_548[3] = string_LOCAL_qvmbin_tmp_0054794c[0xf];
    localVar_544 = string_LOCAL_qvmbin_tmp_0054794c[0x10];
  }
  else {
    Regex_Substitute(((char *)igi_ptr((uintptr_t)((localVar_554)))), (int)(0x104), ((const char *)igi_ptr((uintptr_t)((string_0qvmbin_tmp_00547960)))), ((const char *)igi_ptr((uintptr_t)((path)))));
  }
  globalData_00a43ed0 = 0;
  open_004B1510 = File_Open_004B1510(path,&globalData_00538354);
  localVar_644 = open_004B1510;
  if (open_004B1510 == 0) {
    Asm_Error(localVar_620,string_Failed_to_open_file_s_for_wri_0054775c,path);
    return (int)(globalData_00a43ed0);
  }
  intValue6 = Resource_Exists(((const char *)igi_ptr((uintptr_t)((source)))));
  if (intValue6 == 0) {
    Asm_Error(localVar_620,string_Failed_to_load_assembler_source_f_00547784,source);
    File_Close(((File *)igi_ptr((uintptr_t)((localVar_644)))));
    return (int)(globalData_00a43ed0);
  }
  uintValue7 = Resource_Load(source,&localVar_5c8);
  localVar_5d0 = uintValue7;
  QvmAsm_Log(string_Initialising_parser_00547934);
  QvmLex_InitRules(((List *)igi_ptr((uintptr_t)((localVar_634)))));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_t_n_r_00547928)))), (int)(1), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_text_00547914)))), (int)(2), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_a_zA_Z_a_zA_Z0_9_005478fc)))), (int)(10), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_0_9_0_9_005478e8)))), (int)(5), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((&globalData_005478e4)))), (int)(6), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((&globalData_005478e0)))), (int)(7), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((&globalData_005478dc)))), (int)(8), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_0x_0_9a_fA_F_005478cc)))), (int)(3), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_0_9a_zA_Z_005478bc)))), (int)(0xb), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_0_9a_zA_Z_005478ac)))), (int)(0xc), (int)(1));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_a_zA_Z_a_zA_Z0_9_00547894)))), (int)(9), (int)(0));
  QvmLex_AddRule(((List *)igi_ptr((uintptr_t)((localVar_634)))), ((const char *)igi_ptr((uintptr_t)((string_0_9_00547888)))), (int)(4), (int)(0));
  Reader_InitMem(localVar_574,uintValue7,localVar_5c8);
  QvmLex_Init(((QvmLexer *)igi_ptr((uintptr_t)((localVar_588)))), ((List *)igi_ptr((uintptr_t)((localVar_634)))), ((QvmReader *)igi_ptr((uintptr_t)((localVar_574)))));
  localVar_60c = localVar_450;
  ptrVal16 = localVar_620;
  for (intValue6 = 0x14; intValue6 != 0; intValue6 = intValue6 + -1) {
    *ptrVal16 = 0;
    ptrVal16 = ptrVal16 + 1;
  }
  localVar_608 = localVar_588;
  localVar_600 = localVar_620 + 8;
  localVar_5f8 = &localVar_600;
  localVar_5e8 = (uint32_t *)(localVar_620 + 0x0b);
  localVar_5e0 = &localVar_5e8;
  localVar_5f4 = (uint32_t *)(localVar_620 + 0x0e);
  localVar_5ec = &localVar_5f4;
  localVar_5dc = (uint32_t *)(localVar_620 + 0x11);
  localVar_5d4 = &localVar_5dc;
  localVar_638 = 0;
  localVar_620[0] = 0;
  localVar_5fc = 0;
  localVar_5e4 = 0;
  localVar_5f0 = 0;
  localVar_5d8 = 0;
  localVar_620[4] = open_004B1510;
  localVar_620[5] = (uint32_t)igi_guest_addr(localVar_450);
  localVar_620[6] = (uint32_t)igi_guest_addr(localVar_588);
  for (int list_offset = 0x20; list_offset <= 0x44; list_offset += 0xc) {
    uint8_t *list_bytes = (uint8_t *)localVar_620 + list_offset;
    *(uint32_t *)(list_bytes + 0) = (uint32_t)igi_guest_addr(list_bytes + 4);
    *(uint32_t *)(list_bytes + 4) = 0;
    *(uint32_t *)(list_bytes + 8) = (uint32_t)igi_guest_addr(list_bytes);
  }
  create = SymbolTable_Create((unsigned int)(0x12ccb));
  /* The symbol table is the assembler's label table: Asm_FindLabel and
     Asm_DefineLabel read it from the QvmAsm struct at +0x1c. */
  localVar_620[7] = create;
  bytePtr12 = localVar_188;
  do {
    Qvm_CallHandler((int)(intValue11), (int)(1), ((void *)igi_ptr((uintptr_t)((localVar_628)))), ((void *)igi_ptr((uintptr_t)((0)))));
    uintValue9 = 0xffffffff;
    ptrVal16 = localVar_628;
    do {
      ptrVal15 = ptrVal16;
      if (uintValue9 == 0) break;
      uintValue9 = uintValue9 - 1;
      ptrVal15 = (int32_t *)igi_ptr((uintptr_t)(((int32_t)ptrVal16 + 1)));
      open_004B1510 = *ptrVal16;
      ptrVal16 = ptrVal15;
    } while ((char)open_004B1510 != '\0');
    uintValue9 = ~uintValue9;
    bytePtr8 = (uint8_t *)igi_ptr((uintptr_t)(((int32_t)ptrVal15 - uintValue9)));
    bytePtr13 = bytePtr12;
    for (uintValue10 = uintValue9 >> 2; uintValue10 != 0; uintValue10 = uintValue10 - 1) {
      *((uint32_t *)igi_ptr((uintptr_t)(bytePtr13))) = *((uint32_t *)igi_ptr((uintptr_t)(bytePtr8)));
      bytePtr8 = bytePtr8 + 4;
      bytePtr13 = bytePtr13 + 4;
    }
    intValue11 = intValue11 + 1;
    for (uintValue9 = uintValue9 & 3; uintValue9 != 0; uintValue9 = uintValue9 - 1) {
      *bytePtr13 = *bytePtr8;
      bytePtr8 = bytePtr8 + 1;
      bytePtr13 = bytePtr13 + 1;
    }
    bytePtr12 = bytePtr12 + 8;
  } while (intValue11 < 0x31);
  open_004B1510 = File_Open_004B1510(localVar_554,&globalData_00538354);
  localVar_640 = ((int32_t *)igi_ptr((uintptr_t)(open_004B1510)));
  if (open_004B1510 == 0) {
    Asm_Error(localVar_620,string_Failed_to_create_temporary_file_005477c0,localVar_554);
  }
  else {
    QvmAsm_Log(string_Assembling_0054787c);
    localVar_620[3] = 2;
    localVar_620[4] = open_004B1510;
    open_004B1510 = Asm_NextToken(((void *)igi_ptr((uintptr_t)((localVar_450)))), ((void *)igi_ptr((uintptr_t)((localVar_588)))));
      localVar_18c = *(int32_t *)(localVar_token + 0x2c4);
    byteValue4 = localVar_448[0];
    while ((open_004B1510 != 0 && (localVar_620[1] == 0))) {
      localVar_448[0] = byteValue4;
      if (localVar_18c == 10) {
        open_004B1510 = Asm_DefineLabel(((QvmAsm *)igi_ptr((uintptr_t)((localVar_620)))), ((const char *)igi_ptr((uintptr_t)((localVar_448)))));
        if (open_004B1510 != 0) {
          *((uint32_t *)igi_ptr((uintptr_t)((open_004B1510 + 0x14)))) = 1;
          *((int32_t *)igi_ptr((uintptr_t)((open_004B1510 + 0x18)))) = localVar_638;
        }
      }
      else if ((localVar_18c != 0xb) && (localVar_18c == 9)) {
        if (byteValue4 != 0) {
          bytePtr12 = localVar_448;
          do {
            byteValue4 = Crt_CharToUpper((int32_t)(char)byteValue4);
            *bytePtr12 = byteValue4;
            byteValue4 = bytePtr12[1];
            bytePtr12 = bytePtr12 + 1;
          } while (byteValue4 != 0);
        }
        open_004B1510 = 0;
        bytePtr12 = localVar_188;
        do {
          bytePtr8 = localVar_448;
          bytePtr13 = bytePtr12;
          do {
            byteValue4 = *bytePtr8;
            byteValue19 = byteValue4 < *bytePtr13;
            if (byteValue4 != *bytePtr13) {
label_004bb690:
              intValue11 = (1 - (uint32_t)byteValue19) - (uint32_t)(byteValue19 != 0);
              goto label_004bb695;
            }
            if (byteValue4 == 0) break;
            byteValue4 = bytePtr8[1];
            byteValue19 = byteValue4 < bytePtr13[1];
            if (byteValue4 != bytePtr13[1]) goto label_004bb690;
            bytePtr8 = bytePtr8 + 2;
            bytePtr13 = bytePtr13 + 2;
          } while (byteValue4 != 0);
          intValue11 = 0;
label_004bb695:
          if (intValue11 == 0) {
            if (open_004B1510 < 0x31) {
              localVar_63c = 0;
              Qvm_CallHandler((int)(open_004B1510), (int)(localVar_620[3]), ((void *)igi_ptr((uintptr_t)((&localVar_63c)))), ((void *)igi_ptr((uintptr_t)((localVar_620)))));
              localVar_638 = localVar_638 + localVar_63c;
              localVar_620[0] = localVar_638;
              goto label_004bb6c4;
            }
            break;
          }
          open_004B1510 = open_004B1510 + 1;
          bytePtr12 = bytePtr12 + 8;
        } while (open_004B1510 < 0x31);
        localVar_620[1] = 1;
        Asm_Error(localVar_620,string_Unknown_opcode_s_00547868,localVar_448);
      }
label_004bb6c4:
      open_004B1510 = Asm_NextToken(((void *)igi_ptr((uintptr_t)((localVar_450)))), ((void *)igi_ptr((uintptr_t)((localVar_588)))));
      localVar_18c = *(int32_t *)(localVar_token + 0x2c4);
      byteValue4 = localVar_448[0];
    }
    File_Close(((File *)igi_ptr((uintptr_t)((localVar_640)))));
    if (localVar_620[1] == 0) {
      open_004B1510 = File_Load(((const char *)igi_ptr((uintptr_t)((localVar_554)))), ((int *)igi_ptr((uintptr_t)((&localVar_5cc)))));
      localVar_63c = open_004B1510;
      if (open_004B1510 != 0) {
        if (localVar_5cc != localVar_638) {
          Error_Show(((const char *)igi_ptr((uintptr_t)((string_INTERNAL_ERROR_QVMAsm_bin_file_s_00547818)))));
          do {
                    // WARNING: Do nothing block with infinite loop
          } while( true );
        }
        QvmAsm_Log(string_Patching_code_00547808);
        {
            uint8_t *patch_base = (uint8_t *)igi_ptr((uint32_t)localVar_63c);
            uint32_t qvm_lists_base = (uint32_t)igi_guest_addr(localVar_620);
            /* Patching code: resolve label references and argument counts. */
            {
                uint32_t label_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x20);
                uint32_t labels_sentinel = qvm_lists_base + 0x24u;
                while (label_address != 0 && label_address != labels_sentinel) {
                    uint32_t next_label = *(uint32_t *)igi_ptr(label_address);
                    uint32_t defined = *(uint32_t *)igi_ptr(label_address + 0x14u);
                    uint32_t label_pc = *(uint32_t *)igi_ptr(label_address + 0x18u);
                    uint32_t ref_address = *(uint32_t *)igi_ptr(label_address + 8u);
                    uint32_t refs_sentinel = label_address + 0x0cu;
                    while (ref_address != 0 && ref_address != refs_sentinel) {
                        uint32_t next_ref = *(uint32_t *)igi_ptr(ref_address);
                        uint32_t ref_offset = *(uint32_t *)igi_ptr(ref_address + 8u);
                        if (defined == 0)
                            Asm_Error(localVar_620, string_Unknown_label_s_at_PC_08x_005477e8,
                                      (const char *)igi_ptr(label_address + 0x1cu), ref_offset);
                        uint32_t patch_value = label_pc - *(uint32_t *)igi_ptr(ref_address + 0x0cu);
                        memcpy(patch_base + ref_offset, &patch_value, 4);
                        List_Remove((Node *)igi_ptr(ref_address));
                        Mem_Free((void *)igi_ptr(ref_address));
                        ref_address = next_ref;
                    }
                    SymbolTable_Remove((SymbolTable *)igi_ptr(create),
                                       (const char *)igi_ptr(label_address + 0x1cu));
                    List_Remove((Node *)igi_ptr(label_address));
                    Mem_Free((void *)igi_ptr(label_address));
                    label_address = next_label;
                }
                *(uint32_t *)((uint8_t *)localVar_620 + 0x20) = 0;
            }
            {
                uint32_t fixup_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x44);
                uint32_t fixups_sentinel = qvm_lists_base + 0x48u;
                while (fixup_address != 0 && fixup_address != fixups_sentinel) {
                    uint32_t next_fixup = *(uint32_t *)igi_ptr(fixup_address);
                    uint32_t fixup_offset = *(uint32_t *)igi_ptr(fixup_address + 8u);
                    uint32_t fixup_value = *(uint32_t *)igi_ptr(fixup_address + 0x0cu);
                    memcpy(patch_base + fixup_offset, &fixup_value, 4);
                    List_Remove((Node *)igi_ptr(fixup_address));
                    Mem_Free((void *)igi_ptr(fixup_address));
                    fixup_address = next_fixup;
                }
                *(uint32_t *)((uint8_t *)localVar_620 + 0x44) = 0;
            }
            {
                uint32_t string_count = 0, string_bytes = 0;
                uint32_t symbol_count = 0, symbol_bytes = 0;
                uint32_t address = *(uint32_t *)((uint8_t *)localVar_620 + 0x38);
                while (address != 0 && address != qvm_lists_base + 0x3cu) {
                    string_count += 1;
                    string_bytes += (uint32_t)strlen((const char *)igi_ptr(address + 8u)) + 1u;
                    address = *(uint32_t *)igi_ptr(address);
                }
                address = *(uint32_t *)((uint8_t *)localVar_620 + 0x2c);
                while (address != 0 && address != qvm_lists_base + 0x30u) {
                    symbol_count += 1;
                    symbol_bytes += (uint32_t)strlen((const char *)igi_ptr(address + 8u)) + 1u;
                    address = *(uint32_t *)igi_ptr(address);
                }
                memset(localVar_header, 0, 0x3c);
                localVar_header[0] = 'L'; localVar_header[1] = 'O';
                localVar_header[2] = 'O'; localVar_header[3] = 'P';
                *(uint32_t *)(localVar_header + 0x04) = 8;
                *(uint32_t *)(localVar_header + 0x08) = 5;
                *(uint32_t *)(localVar_header + 0x0c) = 0x3c;
                *(uint32_t *)(localVar_header + 0x10) = 0x3c + symbol_count * 4u;
                *(uint32_t *)(localVar_header + 0x14) = symbol_count * 4u;
                *(uint32_t *)(localVar_header + 0x18) = symbol_bytes;
                *(uint32_t *)(localVar_header + 0x1c) = 0x3c + symbol_count * 4u + symbol_bytes;
                *(uint32_t *)(localVar_header + 0x20) = 0x3c + symbol_count * 4u + symbol_bytes + string_count * 4u;
                *(uint32_t *)(localVar_header + 0x24) = string_count * 4u;
                *(uint32_t *)(localVar_header + 0x28) = string_bytes;
                *(uint32_t *)(localVar_header + 0x2c) = 0x3c + symbol_count * 4u + symbol_bytes + string_count * 4u + string_bytes;
                *(uint32_t *)(localVar_header + 0x30) = (uint32_t)localVar_638;
            }
            File_Write(localVar_644, localVar_header, 0x3c);
            {
                uint32_t table_offset = 0;
                uint32_t symbol_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x2c);
                uint32_t symbols_sentinel = qvm_lists_base + 0x30u;
                while (symbol_address != 0 && symbol_address != symbols_sentinel) {
                    File_Write(localVar_644, &table_offset, 4);
                    table_offset += (uint32_t)strlen((const char *)igi_ptr(symbol_address + 8u)) + 1u;
                    symbol_address = *(uint32_t *)igi_ptr(symbol_address);
                }
                symbol_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x2c);
                while (symbol_address != 0 && symbol_address != symbols_sentinel) {
                    uint32_t next_symbol = *(uint32_t *)igi_ptr(symbol_address);
                    uint32_t text_length = (uint32_t)strlen((const char *)igi_ptr(symbol_address + 8u)) + 1u;
                    File_Write(localVar_644, igi_ptr(symbol_address + 8u), (int)text_length);
                    List_Remove((Node *)igi_ptr(symbol_address));
                    Mem_Free((void *)igi_ptr(symbol_address));
                    symbol_address = next_symbol;
                }
                *(uint32_t *)((uint8_t *)localVar_620 + 0x2c) = 0;
            }
            {
                uint32_t table_offset = 0;
                uint32_t string_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x38);
                uint32_t strings_sentinel = qvm_lists_base + 0x3cu;
                while (string_address != 0 && string_address != strings_sentinel) {
                    File_Write(localVar_644, &table_offset, 4);
                    table_offset += (uint32_t)strlen((const char *)igi_ptr(string_address + 8u)) + 1u;
                    string_address = *(uint32_t *)igi_ptr(string_address);
                }
                string_address = *(uint32_t *)((uint8_t *)localVar_620 + 0x38);
                while (string_address != 0 && string_address != strings_sentinel) {
                    uint32_t next_string = *(uint32_t *)igi_ptr(string_address);
                    uint32_t text_length = (uint32_t)strlen((const char *)igi_ptr(string_address + 8u)) + 1u;
                    File_Write(localVar_644, igi_ptr(string_address + 8u), (int)text_length);
                    List_Remove((Node *)igi_ptr(string_address));
                    Mem_Free((void *)igi_ptr(string_address));
                    string_address = next_string;
                }
                *(uint32_t *)((uint8_t *)localVar_620 + 0x38) = 0;
            }
            File_Write(localVar_644, patch_base, localVar_638);
            File_Unload((void *)igi_ptr((uint32_t)localVar_63c));
        }
        goto label_004bbaa2;
      }
    }
  }
  intValue11 = localVar_644;
label_004bbaa2:
  QvmAsm_Log(string_Cleaning_up_005477b0);
  /* Each list is an intrusive ring: the head field holds the first node and the
     tail node links to an embedded sentinel whose own link is 0.  Retail walks
     node by node and tests the *next* link before removing the current node, so
     the sentinel is never removed (it lives inside the assembler frame). */
  {
    uint32_t node_address = *(uint32_t *)localVar_5f4;
    uint32_t next_address = node_address != 0 ? *(uint32_t *)igi_ptr(node_address) : 0;
    while (next_address != 0) {
      List_Remove((Node *)igi_ptr(node_address));
      Mem_Free((void *)igi_ptr(node_address));
      node_address = next_address;
      next_address = *(uint32_t *)igi_ptr(node_address);
    }
  }
  {
    uint32_t node_address = *(uint32_t *)localVar_5e8;
    uint32_t next_address = node_address != 0 ? *(uint32_t *)igi_ptr(node_address) : 0;
    while (next_address != 0) {
      List_Remove((Node *)igi_ptr(node_address));
      Mem_Free((void *)igi_ptr(node_address));
      node_address = next_address;
      next_address = *(uint32_t *)igi_ptr(node_address);
    }
  }
  {
    uint32_t node_address = *(uint32_t *)localVar_5dc;
    uint32_t next_address = node_address != 0 ? *(uint32_t *)igi_ptr(node_address) : 0;
    while (next_address != 0) {
      List_Remove((Node *)igi_ptr(node_address));
      Mem_Free((void *)igi_ptr(node_address));
      node_address = next_address;
      next_address = *(uint32_t *)igi_ptr(node_address);
    }
  }
  {
    uint32_t label_address = *(uint32_t *)localVar_600;
    uint32_t next_label = label_address != 0 ? *(uint32_t *)igi_ptr(label_address) : 0;
    while (next_label != 0) {
      uint32_t ref_address = *(uint32_t *)igi_ptr(label_address + 8u);
      uint32_t next_ref = ref_address != 0 ? *(uint32_t *)igi_ptr(ref_address) : 0;
      while (next_ref != 0) {
        List_Remove((Node *)igi_ptr(ref_address));
        Mem_Free((void *)igi_ptr(ref_address));
        ref_address = next_ref;
        next_ref = *(uint32_t *)igi_ptr(ref_address);
      }
      SymbolTable_Remove((SymbolTable *)igi_ptr(create),
                         (const char *)igi_ptr(label_address + 0x1cu));
      List_Remove((Node *)igi_ptr(label_address));
      Mem_Free((void *)igi_ptr(label_address));
      label_address = next_label;
      next_label = *(uint32_t *)igi_ptr(label_address);
    }
  }
  SymbolTable_Destroy(((SymbolTable *)igi_ptr((uintptr_t)((create)))));
  File_Delete(((const char *)igi_ptr((uintptr_t)((localVar_554)))));
  Reader_Free(((Reader *)igi_ptr((uintptr_t)((localVar_574)))));
  QvmLex_Free(((QvmLexer *)igi_ptr((uintptr_t)((localVar_588)))));
  ParamEnum_Free(((ParamEnum *)igi_ptr((uintptr_t)((localVar_634)))));
  Resource_Flush(((void *)igi_ptr((uintptr_t)((localVar_5d0)))));
  File_Close(((File *)igi_ptr((uintptr_t)((intValue11)))));
  return (int)(globalData_00a43ed0);

}
