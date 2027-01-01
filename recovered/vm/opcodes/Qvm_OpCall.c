/*
 * Project I.G.I. (2000) - decompiled function 004BD880
 *
 * Name      : Qvm_OpCall
 * Module    : qtask
 * Signature : void Qvm_OpCall(Qvm * qvm)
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

void Qvm_OpCall(Qvm * qvm)
{
  qvm = (Qvm *)igi_ptr((uintptr_t)(qvm));
  int32_t * virtualMachine = (int32_t *)igi_ptr((uintptr_t)(qvm));
  int32_t intValue1;
  int32_t intValue2;
  int32_t intValue3;
  int32_t intValue4;
  int32_t * ptrVal5;
  int32_t intValue6;
  uint32_t * uintPtr7;
  int32_t intValue8;
  uint32_t * uintPtr9;
  int32_t * piStack_20;
  int32_t stackInt_1c;
  /* The handler's six-word result block: word 0 is an integer result, words
     2-3 a double (float result) and word 4 a string pointer. */
  uint32_t callResult [8];

  ptrVal5 = virtualMachine;
  Qvm_SaveStack(((Qvm *)igi_ptr((uintptr_t)((virtualMachine)))));
  intValue6 = Qvm_PopSymbol(((Qvm *)igi_ptr((uintptr_t)((ptrVal5)))), ((ScriptSymbol **)igi_ptr((uintptr_t)((&virtualMachine)))));
  if (intValue6 != 0) {
    if (*virtualMachine == 1) {
      intValue6 = ptrVal5[5];
      intValue1 = ptrVal5[7];
      stackInt_1c = *ptrVal5 + intValue6;
      intValue2 = ptrVal5[6];
      intValue3 = *((int32_t *)igi_ptr((uintptr_t)((stackInt_1c + 1))));
      stackInt_1c = stackInt_1c + 5;
      uint32_t qvmArgs[5];
      qvmArgs[0] = (uint32_t)intValue3;
      qvmArgs[1] = 1u;
      qvmArgs[2] = 0u;
      qvmArgs[3] = (uint32_t)igi_guest_addr(ptrVal5);
      qvmArgs[4] = (uint32_t)stackInt_1c;
      piStack_20 = ptrVal5;
      /* The native handler is reached through the host dispatcher: the
         standalone VM has the recovered C bodies, not the game's function
         pointer.  The dispatcher answers with a test stub or a recovered
         native and returns the six-word result block. */
      uintPtr7 = igi1vm_script_native_dispatch(virtualMachine[4], callResult,
          virtualMachine[6], (const int32_t *)qvmArgs,
          qvmArgs[3], qvmArgs[4]);
      intValue4 = ptrVal5[8];
      uintPtr9 = callResult;
      for (intValue8 = 6; intValue8 != 0; intValue8 = intValue8 + -1) {
        *uintPtr9 = *uintPtr7;
        uintPtr7 = uintPtr7 + 1;
        uintPtr9 = uintPtr9 + 1;
      }
      if (intValue4 != 0) {
        return;
      }
      ptrVal5[0xb] = 0;
      ptrVal5[7] = intValue1;
      ptrVal5[5] = intValue6 + 5 + intValue3 * 4;
      ptrVal5[6] = intValue2;
      if (virtualMachine[1] == 3) {
        Qvm_PushString(((Qvm *)igi_ptr((uintptr_t)((ptrVal5)))), ((const char *)igi_ptr((uintptr_t)((callResult[4])))), (int)(3));
        return;
      }
      if (virtualMachine[1] == 2) {
        double floatResult;
        memcpy(&floatResult, &callResult[2], sizeof floatResult);
        Qvm_PushFloat(((Qvm *)igi_ptr((uintptr_t)((ptrVal5)))), (float)((float)floatResult));
        return;
      }
      Qvm_PushInt(((Qvm *)igi_ptr((uintptr_t)((ptrVal5)))), (int)(callResult[0]));
      return;
    }
    ptrVal5[8] = 9;
    ptrVal5[4] = ptrVal5[5];
  }
  if (ptrVal5[8] == 0) {
    ptrVal5[8] = 10;
    ptrVal5[4] = ptrVal5[5];
    Qvm_RestoreStack(((Qvm *)igi_ptr((uintptr_t)((ptrVal5)))));
  }
  return;

}
