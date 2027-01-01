#!/usr/bin/env python3
"""Refresh recovered/ from the Project I.G.I. reversed source tree.

Usage: python3 tools/refresh_recovered.py --source /path/to/project-igi-reversed

The recovered bodies are copied verbatim from the upstream src/ tree, then two
pointer adaptations are applied so they run on a 64-bit host whose stack lives
inside the 4 GiB-aligned guest image:
  * every guest-pointer cast is wrapped through igi_ptr((uintptr_t)(...));
  * casts whose operand is itself parenthesised (which the upstream bridge
    skips) get the same wrapper;
  * Qvm_CallHandler is changed to forward host-width arguments to the
    recovered handler dispatch (see igi1vm_call_recovered).

Recovered bodies also carry host-port fixes that are NOT part of the upstream
source tree and must be re-applied after a refresh: the assembler list cleanup
and label table (QvmAsm_Assemble, Asm_DefineLabel, SymbolTable_Add), the float
operand and comparison paths (Qvm_OpBinary, Qvm_PushFloat, Qvm_PopNumbers,
Qvm_OpPushF), the branch condition slot (Qvm_OpBranch) and the stack dump
buffer (Qvm_DumpStack).
"""
from __future__ import annotations

import argparse
import re