/*
 * Project I.G.I. (2000) - decompiled function 004C0A10
 *
 * Name      : QvmAsm_OpPush
 * Module    : qtask
 * Signature : void QvmAsm_OpPush(int * intPtr, QvmAsm * qvmAsm)
 * Evidence  : CFG gate PASS, structural score 0.667, confidence 5/6
 * Naming    : us-multisignal-verified (callgraph)
 * Target    : IGI.EXE, US retail v1.0
 * Binary    : SHA-256 dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01
 *
 * Recovered with Ghidra 12.2 and BinaryNinja from the retail executable. The C below is a
 * reading aid for the original machine code, not the original source.
 * See docs/EVIDENCE.md for how each function was recovered and named.
 */
#include "qtask.h"

void QvmAsm_OpPush(int * intPtr, QvmAsm * qvmAsm)
{
  intPtr = (int *)igi_ptr((uintptr_t)(intPtr));
  qvmAsm = (QvmAsm *)igi_ptr((uintptr_t)(qvmAsm));
  uint32_t * size = (uint32_t *)igi_ptr((uintptr_t)(intPtr));
  int32_t valueA = (int32_t)igi_guest_addr(((const void *)igi_ptr((uintptr_t)(qvmAsm)))) ;
  uint8_t stack_token [0x2c8];
  uint8_t *stackBytes_2c8 = stack_token;
  uint8_t *stackBytes_2c0 = stack_token + 8;
#define stackInt_4 (*(int32_t *)(stack_token + 0x2c4))
  uint8_t opcode;
  int32_t operand;
  float realOperand;
  int32_t intOperand;
  uint32_t outputFile = *((uint32_t *)igi_ptr((uintptr_t)(valueA + 0x10)));

  if (Asm_NextToken(stackBytes_2c8, (void *)igi_ptr(*(uint32_t *)igi_ptr((uintptr_t)(valueA + 0x18)))) == 0)
    goto failed;
  if (stackInt_4 == 4) {
    intOperand = Crt_AsciiToInt(stackBytes_2c0);
    operand = intOperand;
    if (intOperand < -0x80 || intOperand > 0x7f) {
      if (intOperand < -0x8000 || intOperand > 0x7fff) {
        *size = 5; opcode = 2;
        File_Write(outputFile, &opcode, 1);
        File_Write(outputFile, &intOperand, 4);
        return;
      }
      *size = 3; opcode = 4;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &intOperand, 2);
      return;
    }
    if (intOperand == 0) { *size = 1; opcode = 0xf; File_Write(outputFile, &opcode, 1); return; }
    if (intOperand == 1) { *size = 1; opcode = 0x10; File_Write(outputFile, &opcode, 1); return; }
    if (intOperand == -1) { *size = 1; opcode = 0x11; File_Write(outputFile, &opcode, 1); return; }
    *size = 2; opcode = 3;
    File_Write(outputFile, &opcode, 1);
    File_Write(outputFile, &intOperand, 1);
    return;
  }
  if (stackInt_4 == 5) {
    realOperand = (float)crt_atof(stackBytes_2c0);
    if (realOperand == 0.0f) { *size = 1; opcode = 0xf; }
    else if (realOperand == 1.0f) { *size = 1; opcode = 0x10; }
    else if (realOperand == -1.0f) { *size = 1; opcode = 0x11; }
    else {
      *size = 5; opcode = 5;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &realOperand, 4);
      return;
    }
    File_Write(outputFile, &opcode, 1);
    return;
  }
  if (stackInt_4 == 2) {
    intOperand = Asm_AddString((QvmAsm *)igi_ptr((uintptr_t)(valueA)), (const char *)igi_ptr((uintptr_t)(stackBytes_2c0)));
    if (intOperand < 0x100) {
      *size = 2; opcode = 9;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &intOperand, 1);
      return;
    }
    if (intOperand < 0x10000) {
      *size = 3; opcode = 10;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &intOperand, 2);
      return;
    }
    *size = 5; opcode = 8;
    File_Write(outputFile, &opcode, 1);
    File_Write(outputFile, &intOperand, 4);
    return;
  }
  if (stackInt_4 == 9) {
    intOperand = Asm_AddName((QvmAsm *)igi_ptr((uintptr_t)(valueA)), (const char *)igi_ptr((uintptr_t)(stackBytes_2c0)));
    if (intOperand < 0x100) {
      *size = 2; opcode = 0xd;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &intOperand, 1);
      return;
    }
    if (intOperand < 0x10000) {
      *size = 3; opcode = 0xe;
      File_Write(outputFile, &opcode, 1);
      File_Write(outputFile, &intOperand, 2);
      return;
    }
    *size = 5; opcode = 0xc;
    File_Write(outputFile, &opcode, 1);
    File_Write(outputFile, &intOperand, 4);
    return;
  }
failed:
  *((uint32_t *)igi_ptr((uintptr_t)(valueA + 4))) = 1;
  return;
}
