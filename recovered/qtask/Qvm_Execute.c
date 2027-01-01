/*
 * Project I.G.I. (2000) - decompiled function 004BCFD0
 *
 * Name      : Qvm_Execute
 * Module    : qtask
 * Signature : void Qvm_Execute(Qvm * qvm)
 * Evidence  : CFG gate FAIL, structural score 1.0, confidence 4/6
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

void Qvm_Execute(Qvm * qvm)
{
  qvm = (Qvm *)igi_ptr((uintptr_t)(qvm));
  int32_t * virtualMachine = (int32_t *)igi_ptr((uintptr_t)(qvm));
  virtualMachine[0xb] = 0;
  do {
    if (virtualMachine[8] != 0) {
      return;
    }
    uint32_t opcode = (uint32_t)*((uint8_t *)igi_ptr((uintptr_t)((virtualMachine[5] + *virtualMachine))));
    uint32_t handler = *(uint32_t *)((uint8_t *)igi_ptr((uintptr_t)((&globalData_00a96108 + opcode * 0x18))));
    uintptr_t arguments[4] = { (uintptr_t)virtualMachine, 0u, (uintptr_t)opcode, 0u };
    (void)igi1vm_call_recovered(handler, 4u, arguments);
  } while (virtualMachine[0xb] == 0);
  return;
}
