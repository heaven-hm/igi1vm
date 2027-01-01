/*
 * Project I.G.I. (2000) - decompiled function 004BCEC0
 *
 * Name      : Qvm_PopNumber
 * Module    : qtask
 * Signature : int Qvm_PopNumber(Qvm * qvm, int * intPtr, float * floatPtr)
 * Evidence  : CFG gate PASS, structural score 1.0, confidence 5/6
 * Naming    : reference-placeholder-resolution (callgraph)
 * Target    : IGI.EXE, US retail v1.0
 * Binary    : SHA-256 dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01
 *
 * Recovered with Ghidra 12.2 and BinaryNinja from the retail executable. The C below is a
 * reading aid for the original machine code, not the original source.
 * See docs/EVIDENCE.md for how each function was recovered and named.
 */
#include "qtask.h"
#include "igi1vm_internal.h"

int Qvm_PopNumber(Qvm * qvm, int * intPtr, float * floatPtr)
{
  qvm = (Qvm *)igi_ptr((uintptr_t)(qvm));
  intPtr = (int *)igi_ptr((uintptr_t)(intPtr));
  floatPtr = (float *)igi_ptr((uintptr_t)(floatPtr));
  int32_t * virtualMachine = (int32_t *)igi_ptr((uintptr_t)(qvm));
  int32_t * index = (int32_t *)igi_ptr((uintptr_t)(intPtr));
  float * factor = (float *)igi_ptr((uintptr_t)(floatPtr));
  float * floatPtr1;
  int32_t intValue2;
  int32_t * ptrVal3;
  int32_t intValue4;
  int32_t * ptrVal5;
  int32_t localVar_20;
  int32_t symbol_result [8];

  floatPtr1 = factor;
  ptrVal3 = index;
  intValue2 = *((int32_t *)igi_ptr((uintptr_t)((virtualMachine[10] + virtualMachine[7] * 4))));
  if (intValue2 == 1) {
    Qvm_Pop(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))), ((int *)igi_ptr((uintptr_t)((index)))), ((int *)igi_ptr((uintptr_t)((0)))), ((int *)igi_ptr((uintptr_t)((0)))));
    *factor = (float)*ptrVal3;
    return (int)(1);
  }
  if (intValue2 == 2) {
    Qvm_Pop(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))), ((int *)igi_ptr((uintptr_t)((factor)))), ((int *)igi_ptr((uintptr_t)((0)))), ((int *)igi_ptr((uintptr_t)((0)))));
    localVar_20 = (int32_t)(int64_t)ROUND(*floatPtr1);
    *index = localVar_20;
    return (int)(2);
  }
  intValue2 = Qvm_PopSymbol(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))), ((ScriptSymbol **)igi_ptr((uintptr_t)((&virtualMachine)))));
  if (intValue2 != 0) {
    if ((*virtualMachine == 0) || (*virtualMachine == 2)) {
      ptrVal3 = (int32_t *)igi1vm_script_native_dispatch(virtualMachine[4], (uint32_t *)symbol_result, virtualMachine[6], 0, 0u, 0u);
      intValue2 = virtualMachine[1];
      ptrVal5 = symbol_result;
      for (intValue4 = 6; intValue4 != 0; intValue4 = intValue4 + -1) {
        *ptrVal5 = *ptrVal3;
        ptrVal3 = ptrVal3 + 1;
        ptrVal5 = ptrVal5 + 1;
      }
      if (intValue2 == 1) {
        *index = symbol_result[0];
        *factor = (float)symbol_result[0];
        return (int)(intValue2);
      }
      if (intValue2 == 2) {
        double stackDouble_10 = 0.0;
        memcpy(&stackDouble_10, &symbol_result[2], sizeof stackDouble_10);
        localVar_20 = (int32_t)(int64_t)ROUND(stackDouble_10);
        *index = localVar_20;
        *factor = (float)stackDouble_10;
        return (int)(intValue2);
      }
    }
  }
  return (int)(0);

}
