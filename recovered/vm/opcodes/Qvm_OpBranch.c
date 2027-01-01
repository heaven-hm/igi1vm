/*
 * Project I.G.I. (2000) - decompiled function 004BD730
 *
 * Name      : Qvm_OpBranch
 * Module    : qtask
 * Signature : void Qvm_OpBranch(Qvm * qvm)
 * Evidence  : CFG gate PASS, structural score 1.0, confidence 5/6
 * Naming    : reference-verified-callgraph (callgraph)
 * Target    : IGI.EXE, US retail v1.0
 * Binary    : SHA-256 dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01
 *
 * Recovered with Ghidra 12.2 and BinaryNinja from the retail executable. The C below is a
 * reading aid for the original machine code, not the original source.
 * See docs/EVIDENCE.md for how each function was recovered and named.
 */
#include "qtask.h"

void Qvm_OpBranch(Qvm * qvm)
{
  qvm = (Qvm *)igi_ptr((uintptr_t)(qvm));
  int32_t * virtualMachine = (int32_t *)igi_ptr((uintptr_t)(qvm));
  char charValue1;
  int32_t * ptrVal2;
  int32_t intValue3;
  int32_t intValue4;
  float stackFloat_4;
  /* Retail pops the condition into the same 32-bit slot that held the Qvm
     pointer; on a 64-bit host that pointer has to stay intact, so the popped
     integer gets its own word. */
  int32_t popped_int = 0;

  ptrVal2 = virtualMachine;
  intValue3 = virtualMachine[5];
  charValue1 = *((char *)igi_ptr((uintptr_t)((*virtualMachine + intValue3))));
  intValue4 = *(int32_t *)igi_ptr((uintptr_t)((((char *)igi_ptr((uintptr_t)((*virtualMachine + intValue3)))) + 1)));
  if (charValue1 == '\x14') goto label_004bd845;
  if (charValue1 == '\x15') {
    intValue3 = Qvm_PopNumber(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))), ((int *)igi_ptr((uintptr_t)((&popped_int)))), ((float *)igi_ptr((uintptr_t)((&stackFloat_4)))));
    if (intValue3 == 1) {
      if (popped_int != 0) {
        ptrVal2[5] = ptrVal2[5] + 5;
        return;
      }
      goto label_004bd845;
    }
    if (intValue3 == 2) {
      if (stackFloat_4 != 0.0) {
        ptrVal2[5] = ptrVal2[5] + 5;
        return;
      }
      goto label_004bd845;
    }
  }
  else {
    if (charValue1 != '\x16') {
      virtualMachine[8] = 3;
      virtualMachine[4] = intValue3;
      virtualMachine[5] = intValue3 + 5;
      return;
    }
    intValue3 = Qvm_PopNumber(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))), ((int *)igi_ptr((uintptr_t)((&popped_int)))), ((float *)igi_ptr((uintptr_t)((&stackFloat_4)))));
    if (intValue3 == 1) {
      if (popped_int == 0) {
        ptrVal2[5] = ptrVal2[5] + 5;
        return;
      }
      goto label_004bd845;
    }
    if (intValue3 == 2) {
      if (stackFloat_4 == 0.0) {
        ptrVal2[5] = ptrVal2[5] + 5;
        return;
      }
      goto label_004bd845;
    }
  }
  ptrVal2[8] = 0xc;
  ptrVal2[4] = ptrVal2[5];
  intValue4 = 0;
label_004bd845:
  ptrVal2[5] = ptrVal2[5] + intValue4 + 5;
  return;

}
