/*
 * Project I.G.I. (2000) - decompiled function 004BBCB0
 *
 * Name      : QscGen_Compile
 * Module    : script
 * Signature : int QscGen_Compile(const char * text, QscScript * qscScript)
 * Evidence  : CFG gate PASS, structural score 1.0, confidence 5/6
 * Naming    : reference-verified-callgraph (callgraph)
 * Target    : IGI.EXE, US retail v1.0
 * Binary    : SHA-256 dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01
 *
 * Recovered with Ghidra 12.2 and BinaryNinja from the retail executable. The C below is a
 * reading aid for the original machine code, not the original source.
 * See docs/EVIDENCE.md for how each function was recovered and named.
 */
#include "script.h"

int QscGen_Compile(const char * text, QscScript * qscScript)
{
  text = (const char *)igi_ptr((uintptr_t)(text));
  qscScript = (QscScript *)igi_ptr((uintptr_t)(qscScript));
  uint32_t path = (uint32_t)igi_guest_addr(((const void *)igi_ptr((uintptr_t)((text)))));
  int32_t script = (int32_t)igi_guest_addr(((const void *)igi_ptr((uintptr_t)((qscScript)))));
  uint32_t * uintPtr1;
  char charValue2;
  int32_t intValue3;
  char * charPtr4;
  uint32_t * uintPtr5;
  uint32_t * uintPtr6;
  int32_t open_004B1510;
  /* 0x864..0x85c: the opcode text buffer Qvm_OpName fills, also the Block*
     slot Parse_Block writes. */
  uint8_t localVar_864 [8] __attribute__((aligned(4)));
  /* The block list: 12 bytes of 32-bit fields, as the recovered List
     expects (head, null marker node, tail). */
  uint32_t localVar_85c [3];
  uint8_t localVar_850 [32];
  uint8_t localVar_830 [48] __attribute__((aligned(16)));
  uint8_t *localVar_828 = localVar_830 + 8;
  uint8_t localVar_800 [2048];

  File_Delete(((const char *)igi_ptr((uintptr_t)((path)))));
  _globalData_00a442d0 = 0x20202020;
  _globalData_00a442d4 = 0x20202020;
  _globalData_00a442d8 = 0x20202020;
  _globalData_00a442dc = 0x20202020;
  _globalData_00a442e0 = 0x20202020;
  localVar_85c[0] = (uint32_t)igi_guest_addr(&localVar_85c[1]);
  localVar_85c[1] = 0;
  localVar_85c[2] = (uint32_t)igi_guest_addr(&localVar_85c[0]);
  globalData_00a442c8 = 0;
  globalData_00a442e4 = 0;
  open_004B1510 = 0;
  uintPtr6 = &globalData_00a43ee0;
  do {
    Qvm_CallHandler((int)(open_004B1510), (int)(1), ((void *)igi_ptr((uintptr_t)((&localVar_864)))), ((void *)igi_ptr((uintptr_t)((0)))));
    *uintPtr6 = 0x20202020;
    uintPtr6[1] = 0x20202020;
    uintPtr6[2] = 0x20202020;
    uintPtr6[3] = 0x20202020;
    *((uint16_t *)igi_ptr((uintptr_t)((uintPtr6 + 4)))) = 0x2020;
    *(uint8_t *)igi_ptr((uintptr_t)((intptr_t)uintPtr6 + 0x12)) = 0x20;
    *(uint8_t *)igi_ptr((uintptr_t)((intptr_t)uintPtr6 + 0x13)) = 0;
    if ((char)localVar_864[0] != '\0') {
      uintPtr5 = (uint32_t *)localVar_864;
      charPtr4 = (char *)igi_ptr((uintptr_t)(((int32_t)uintPtr6 + 0xb)));
      charValue2 = (char)localVar_864[0];
      do {
        *charPtr4 = charValue2;
        charValue2 = *(char *)igi_ptr((uintptr_t)((intptr_t)uintPtr5 + 1));
        charPtr4 = charPtr4 + 1;
        uintPtr5 = (uint32_t *)igi_ptr((uintptr_t)(((int32_t)uintPtr5 + 1)));
      } while (charValue2 != '\0');
    }
    uintPtr6 = uintPtr6 + 5;
    open_004B1510 = open_004B1510 + 1;
  } while ((int32_t)uintPtr6 < 0xa442b4);
  globalData_00a965a8 = 0;
  Lexer_Init(localVar_830,localVar_850,localVar_800,0x800);
  Reader_InitMem(localVar_850,*((uint32_t *)igi_ptr((uintptr_t)((script + 0x80)))),*((uint32_t *)igi_ptr((uintptr_t)((script + 0x84)))));
  open_004B1510 = File_Open_004B1510(path,&globalData_00538354);
  if (open_004B1510 == 0) {
    QscGen_Error(string_Failed_to_open_file_s_for_wri_0054775c,path);
  }
  else {
    QscGen_Log(string_Parsing_script_and_generating_as_00547980);
    while( true ) {
      *(uint32_t *)localVar_864 = 0;
      intValue3 = Lexer_Next(((Lexer *)igi_ptr((uintptr_t)((localVar_830)))), ((Token *)igi_ptr((uintptr_t)((localVar_828)))));
      if (intValue3 == 0) break;
      intValue3 = Parse_Block(((Lexer *)igi_ptr((uintptr_t)((localVar_830)))), ((Block **)igi_ptr((uintptr_t)((localVar_864)))));
      if (intValue3 == 0) {
        globalData_00a442c8 = globalData_00a442c8 + 1;
        break;
      }
      List_AddTail(((List *)igi_ptr((uintptr_t)(localVar_85c))), ((Node *)igi_ptr((uintptr_t)((*(uint32_t *)localVar_864)))));
      QscGen_Statement(((void *)igi_ptr((uintptr_t)((open_004B1510)))), ((Block *)igi_ptr((uintptr_t)((*(uint32_t *)localVar_864)))));
    }
    QscGen_WriteOpcode((int)(0), ((void *)igi_ptr((uintptr_t)((open_004B1510)))));
    QscGen_WriteNewline(((void *)igi_ptr((uintptr_t)((open_004B1510)))));
    File_Close(((File *)igi_ptr((uintptr_t)((open_004B1510)))));
  }
  uint32_t block_address = localVar_85c[0];
  const uint32_t list_end = (uint32_t)igi_guest_addr(&localVar_85c[1]);
  while (block_address != list_end) {
    uint32_t next_block = *(uint32_t *)igi_ptr(block_address);
    List_Remove((Node *)igi_ptr(block_address));
    Block_Free((Block *)igi_ptr(block_address));
    block_address = next_block;
  }
  Reader_Free(((Reader *)igi_ptr((uintptr_t)((localVar_850)))));
  return (int)(globalData_00a442c8);

}
