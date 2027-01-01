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
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CAST_RE = re.compile(
    r'\(\s*(?:const\s+|unsigned\s+|signed\s+|struct\s+)?[A-Za-z_]\w*'
    r'(?:\s+[A-Za-z_]\w*)*\s*\*+\s*\)'
)


VM_INTERPRETER = {
    "Qvm_Init.c", "Qvm_Free.c", "Qvm_Execute.c", "Qvm_Run.c",
    "Qvm_CallHandler.c", "Qvm_SetHandler.c",
}
VM_STACK = {
    "Qvm_PushAddress.c", "Qvm_PushFloat.c", "Qvm_PushInt.c",
    "Qvm_PushString.c", "Qvm_PushSymbol.c", "Qvm_Pop.c", "Qvm_PopNumber.c",
    "Qvm_PopNumbers.c", "Qvm_PopString.c", "Qvm_PopSymbol.c",
    "Qvm_SaveStack.c", "Qvm_RestoreStack.c", "Qvm_DumpStack.c",
}
VM_IMAGE = {"Qvm_Load.c", "Qvm_GetString.c", "Qvm_InvokeDataSymbolLoad.c"}
MISC_FOLDERS = {
    "Block_Exec.c": "block", "Block_Free.c": "block",
    "Path_GetExtension.c": "path",
    "Str_ToFloat.c": "strconv", "Str_ToInt.c": "strconv",
    "Reader_Free.c": "reader", "Reader_Init.c": "reader",
    "Reader_InitMem.c": "reader", "Reader_ReadLine.c": "reader",
    "Reader_Refill.c": "reader",
}


def destination_for(relative: str) -> str:
    """Where an upstream recovered file lives in this repository."""
    folder, _, filename = relative.partition("/")
    if folder == "qtask":
        if filename.startswith(("QvmAsm_", "QvmLex_")):
            return f"vm/assembler/{filename}"
        if filename.startswith("QvmDis_"):
            return f"vm/disassembler/{filename}"
        if filename.startswith("Qvm_Op"):
            return f"vm/opcodes/{filename}"
        if filename in VM_INTERPRETER:
            return f"vm/interpreter/{filename}"
        if filename in VM_STACK:
            return f"vm/stack/{filename}"
        if filename in VM_IMAGE:
            return f"vm/image/{filename}"
    if folder == "asm":
        return f"vm/assembler/{filename}"
    if folder == "misc" and filename in MISC_FOLDERS:
        return f"{MISC_FOLDERS[filename]}/{filename}"
    return relative


def header_destination_for(module: str) -> str:
    if module == "asm":
        return "vm/assembler/asm.h"
    return f"{module}/{module}.h"


def recovered_relative(relative: str):
    return ROOT / "recovered" / destination_for(relative)


def matching_paren(text: str, open_index: int) -> int:
    depth = 0
    for index in range(open_index, len(text)):
        if text[index] == '(':
            depth += 1
        elif text[index] == ')':
            depth -= 1
            if depth == 0:
                return index
    return -1


def post_wrap(text: str, is_type_cast, matching_paren, parse_unary_end) -> str:
    """Wrap the casts that the upstream bridge intentionally skips."""
    position = 0
    while True:
        open_index = text.find('(', position)
        if open_index < 0:
            break
        close_index = matching_paren(text, open_index)
        if close_index < 0:
            break
        cast_inner = text[open_index + 1:close_index]
        if '*' in cast_inner and is_type_cast(cast_inner) and '(*' not in cast_inner:
            after = text[close_index + 1:].lstrip()
            if not after.startswith('igi_ptr('):
                operand_start = close_index + 1
                operand_end = parse_unary_end(text, operand_start)
                operand = text[operand_start:operand_end].strip()
                if (operand and operand not in ('0', '0x0', '0u', '0U', '0L', 'NULL')
                        and not operand.startswith(('"', "'", '&', 'igi_ptr(', '(void *)igi_ptr'))):
                    replacement = ('(' + cast_inner + ')igi_ptr((uintptr_t)('
                                   + operand + '))')
                    text = text[:open_index] + replacement + text[operand_end:]
                    position = open_index + len(replacement)
                    continue
        position = open_index + 1
    return text



PARAM_DECL_RE = re.compile(r'^([A-Za-z_][\w\s\*]*?)\s+([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{', re.M)


def normalize_pointer_parameters(body: str) -> str:
    """Normalize pointer parameters through igi_ptr at function entry.

    Recovered code accepts 32-bit guest addresses in pointer slots and dereferences
    them directly.  On a 64-bit host a 32-bit address is not a valid pointer; the
    guest image is mapped at a 4 GiB-aligned base, so igi_ptr() maps the low value
    back into the image and leaves genuine host pointers untouched.
    """
    def replace(match: re.Match) -> str:
        header = match.group(0)
        parameters = match.group(3).strip()
        if not parameters or parameters == 'void':
            return header
        lines = []
        parts = []
        depth = 0
        current = []
        for character in parameters:
            if character == '(':
                depth += 1
            elif character == ')':
                depth -= 1
            if character == ',' and depth == 0:
                parts.append(''.join(current).strip())
                current = []
            else:
                current.append(character)
        if current:
            parts.append(''.join(current).strip())
        for parameter in parts:
            if '*' not in parameter:
                continue
            name_match = re.search(r'([A-Za-z_]\w*)\s*$', parameter)
            if not name_match:
                continue
            name = name_match.group(1)
            if name in ('void',):
                continue
            if name in header.split('(')[0]:
                continue
            type_text = parameter[:parameter.rfind(name)].strip()
            if type_text.endswith('*'):
                lines.append(f'  {name} = ({type_text})igi_ptr((uintptr_t)({name}));')
        if not lines:
            return header
        return header + '\n' + '\n'.join(lines)
    return PARAM_DECL_RE.sub(replace, body)



DOUBLE_POINTER_RE = re.compile(r'\*\(\(([A-Za-z_][A-Za-z0-9_ ]*?)\s*\*\*\)igi_ptr\(', re.S)


def shrink_pointer_fields(text: str, matching_paren) -> str:
    """Read and write 32-bit guest pointer fields as 32-bit words.

    Recovered code dereferences a stored pointer as `*((T **)igi_ptr(addr))`.
    On the 32-bit target that slot is four bytes; on a 64-bit host the C type
    would read eight and pull in neighbouring fields.  Rewrite the access to a
    32-bit word plus igi_ptr() so the guest layout is preserved.
    """
    position = 0
    output = []
    while True:
        match = DOUBLE_POINTER_RE.search(text, position)
        if match is None:
            break
        open_index = match.end() - 1
        close_index = matching_paren(text, open_index)
        if close_index < 0 or text[close_index + 1:close_index + 2] != ')':
            output.append(text[position:match.end()])
            position = match.end()
            continue
        type_name = match.group(1).strip()
        argument = text[open_index + 1:close_index]
        after_outer = close_index + 2
        cursor = after_outer
        while cursor < len(text) and text[cursor] in ' \t':
            cursor += 1
        output.append(text[position:match.start()])
        preceding_is_deref = (match.start() > 0 and text[match.start() - 1] == '*')
        if (not preceding_is_deref and cursor < len(text) and text[cursor] == '='
                and text[cursor + 1:cursor + 2] != '='):
            semicolon = text.find(';', cursor)
            if semicolon < 0:
                semicolon = len(text) - 1
            right_hand = text[cursor + 1:semicolon].strip()
            output.append(f'*((uint32_t *)igi_ptr({argument})) = (uint32_t)(uintptr_t)({right_hand})')
            position = semicolon
        else:
            output.append(f'(({type_name} *)igi_ptr(*((uint32_t *)igi_ptr({argument}))))')
            position = after_outer
    output.append(text[position:])
    return ''.join(output)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", required=True)
    arguments = parser.parse_args()
    source = Path(arguments.source)
    sys.path.insert(0, str(source / "tools"))
    sys.path.insert(0, str(source / "tools" / "recomp"))
    from gen_src_bridge import wrap_guest_pointer_casts
    from generate_sources import is_type_cast, matching_paren, parse_unary_end

    recovered = ROOT / "recovered"
    files = [line.strip() for line in (ROOT / "tools" / "recovered-files.txt").read_text().splitlines() if line.strip()]
    for relative in files:
        original = (source / "src" / relative).read_text()
        header_end = original.find('#include')
        if header_end < 0:
            raise SystemExit(f"no include line in {relative}")
        line_end = original.find('\n', header_end)
        head, body = original[:line_end + 1], original[line_end + 1:]
        wrapped = wrap_guest_pointer_casts(body)
        wrapped = post_wrap(wrapped, is_type_cast, matching_paren, parse_unary_end)
        wrapped = normalize_pointer_parameters(wrapped)
        wrapped = shrink_pointer_fields(wrapped, matching_paren)
        destination = recovered / destination_for(relative)
        destination.parent.mkdir(parents=True, exist_ok=True)
        depth = len(Path(destination_for(relative)).parts) - 1
        text = head + wrapped
        if depth:
            text = text.replace('#include "../us_guest_types.h"',
                                f'#include "{"../" * depth}us_guest_types.h"')
        destination.write_text(text)

    for header in ("igi.h", "win32.h", "win32_guest_remap.h", "globals.h",
                   "typed_globals.h", "natives.h", "recovered_types.h",
                   "us_guest_types.h"):
        shutil.copy2(source / "src" / header, recovered / header)
    for module in sorted({Path(relative).parts[0] for relative in files}):
        header_relative = header_destination_for(module)
        header_path = recovered / header_relative
        header_path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / "src" / module / f"{module}.h", header_path)
        header_depth = len(Path(header_relative).parts) - 1
        if header_depth > 1:
            header_text = header_path.read_text()
            header_path.write_text(header_text.replace(
                '#include "../igi.h"', f'#include "{"../" * header_depth}igi.h"'))
    shutil.copy2(source / "symbols" / "symbols.tsv", recovered / "symbols.tsv")


    # Reader_InitMem passes its refill callback as a 32-bit guest code pointer.
    reader_init = recovered_relative("misc/Reader_InitMem.c")
    text = reader_init.read_text()
    text = text.replace('size,Reader_ReadLine);', 'size,0x004BEFE0u);')
    reader_init.write_text(text)

    # Keep the Lexer (0x30 bytes) and its embedded Token in one stack buffer.
    for name in ("script/QscGen_Compile.c", "script/Script_Run.c"):
        path = recovered_relative(name)
        text = path.read_text()
        text = text.replace(
            "  uint8_t localVar_830 [8];\n  uint8_t localVar_828 [40];",
            "  uint8_t localVar_830 [48] __attribute__((aligned(16)));\n"
            "  uint8_t *localVar_828 = localVar_830 + 8;")
        path.write_text(text)

    call_handler = recovered_relative("qtask/Qvm_CallHandler.c")
    text = call_handler.read_text()
    text = text.replace('#include "qtask.h"',
                        '#include "qtask.h"\n#include "igi1vm_internal.h"')
    text = re.sub(
        r"  int32_t opcode = .*?\n  return;\n",
        """  int32_t opcode = (int32_t)(intValue);
  int32_t slot = (int32_t)(intValue2);
  if ((((-1 < opcode) && (opcode < 0x31)) && (-1 < slot)) &&
     ((slot < 4 && igi_guest_code_pointer(0x00a96108u + ((slot + opcode * 6) * 4)) != 0u))) {
    /* Host pointers (locals that live in the guest image's stack) must reach the
       handler without being truncated to 32 bits first. */
    GuestCodePointer handler = igi_guest_code_pointer(0x00a96108u + ((slot + opcode * 6) * 4));
    uintptr_t arguments[4] = { (uintptr_t)dataPtr, (uintptr_t)dataPtr2, (uintptr_t)opcode, (uintptr_t)slot };
    (void)igi1vm_call_recovered(handler, 4u, arguments);
  }
  return;
""",
        text,
        flags=re.S,
    )
    call_handler.write_text(text)

    # Regex_Compile stores a 256-byte character-class bitmap in localVar_b00;
    # the decompiler printed it as int32_t[2], which overruns the stack frame.
    regex_compile = recovered_relative("script/Regex_Compile.c")
    text = regex_compile.read_text()
    text = text.replace(
        "  int32_t localVar_b00 [2];",
        "  int32_t localVar_b00 [64]; /* 256-byte character class bitmap */")
    regex_compile.write_text(text)

    # QvmLex_AddRule links the freshly allocated rule node; the decompiler lost
    # the `alloc` local at the List_AddTail call site and printed a NULL node.
    lexer_add_rule = recovered_relative("qtask/QvmLex_AddRule.c")
    text = lexer_add_rule.read_text()
    text = text.replace(
        "((Node *)igi_ptr((uintptr_t)(((Node *)0))))",
        "((Node *)igi_ptr((uintptr_t)((alloc))))")
    lexer_add_rule.write_text(text)

    # QvmAsm is a 20-word struct; the decompiler typed its stack copy as
    # int32_t[5], so the 20-word clear loop overwrote neighbouring locals.
    assembler = recovered_relative("qtask/QvmAsm_Assemble.c")
    text = assembler.read_text()
    # The decompiler replaced the qvmAsm list heads with four standalone
    # locals; point them back at the symbols/strings/labels/fixups lists.
    text = text.replace(
        "  localVar_600 = &localVar_5fc;\n"
        "  localVar_5f8 = &localVar_600;\n"
        "  localVar_5e8 = &localVar_5e4;\n"
        "  localVar_5e0 = &localVar_5e8;\n"
        "  localVar_5f4 = &localVar_5f0;\n"
        "  localVar_5ec = &localVar_5f4;\n"
        "  localVar_5dc = &localVar_5d8;\n"
        "  localVar_5d4 = &localVar_5dc;",
        "  localVar_600 = localVar_620 + 8;\n"
        "  localVar_5f8 = &localVar_600;\n"
        "  localVar_5e8 = (uint32_t *)(localVar_620 + 0x0b);\n"
        "  localVar_5e0 = &localVar_5e8;\n"
        "  localVar_5f4 = (uint32_t *)(localVar_620 + 0x0e);\n"
        "  localVar_5ec = &localVar_5f4;\n"
        "  localVar_5dc = (uint32_t *)(localVar_620 + 0x11);\n"
        "  localVar_5d4 = &localVar_5dc;")
    text = text.replace("  int32_t localVar_620 [5];",
                        "  int32_t localVar_620 [20];")
    # QvmToken is one 0x2c8-byte buffer: 8-byte Node header + 700-byte text +
    # 4-byte type.  Keep the header and text in one allocation so the token
    # type written at +0x2c4 lands inside it.
    text = text.replace(
        "  uint8_t localVar_450 [8];\n  uint8_t localVar_448 [700];",
        "  uint8_t localVar_token [0x2c8];\n"
        "  uint8_t *localVar_450 = localVar_token;\n"
        "  uint8_t *localVar_448 = localVar_token + 8;")
    header_declarations = """  uint8_t localVar_5c4;
  uint8_t localVar_5c3;
  uint8_t localVar_5c;
  uint8_t localVar_5c1;
  uint32_t localVar_5c0;
  uint32_t localVar_5bc;
  uint32_t localVar_5b8;
  int32_t localVar_5b4;
  int32_t localVar_5b0;
  int32_t localVar_5ac;
  int32_t localVar_5a8;
  int32_t localVar_5a4;
  int32_t localVar_5a0;
  int32_t localVar_59c;
  int32_t localVar_598;
  int32_t localVar_594;
  uint32_t localVar_590;
  uint32_t localVar_58c;"""
    header_buffer = """  uint8_t localVar_header [0x3c] __attribute__((aligned(4)));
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
#define localVar_58c (*(uint32_t *)(localVar_header + 0x38))"""
    if header_declarations not in text:
        raise SystemExit("QvmAsm_Assemble header locals not found")
    text = text.replace(header_declarations, header_buffer)
    text = text.replace("File_Write(intValue11,&localVar_5c4,0x3c);",
                        "File_Write(intValue11,localVar_header,0x3c);")
    text = text.replace(
        "  char localVar_554 [4];\n  char localVar_550 [4];\n"
        "  char localVar_54c [4];\n  char localVar_548 [4];\n"
        "  char localVar_544;",
        "  char localVar_554 [0x104];\n"
        "  char *localVar_550 = localVar_554 + 4;\n"
        "  char *localVar_54c = localVar_554 + 8;\n"
        "  char *localVar_548 = localVar_554 + 0xc;\n"
        "#define localVar_544 localVar_554[0x10]")
    # The recovered decompilation of the final patch phase lost the list
    # traversal (the list head pointers and sentinel comparisons were dropped).
    # Restore it with the original 32-bit node layout and list convention
    # (head = *list; last node's next = list+4; *(list+4) == 0).
    start_marker = "        QvmAsm_Log(string_Patching_code_00547808);"
    end_marker = "        goto label_004bbaa2;"
    start_index = text.index(start_marker)
    end_index = text.index(end_marker, start_index)
    clean_patch = r"""        QvmAsm_Log(string_Patching_code_00547808);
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
"""
    text = text[:start_index] + clean_patch + text[end_index:]
    text = text.replace('#include "qtask.h"', '#include "qtask.h"\n#include <string.h>', 1)
    # The token type at QvmToken+0x2c4 feeds the statement dispatch; the
    # decompiler lost the load after each Asm_NextToken call.
    text = re.sub(
        r"(open_004B1510 = Asm_NextToken\([^\n]*\);\n)",
        r"\1      localVar_18c = *(int32_t *)(localVar_token + 0x2c4);\n",
        text)
    # The assembler context's token and lexer pointers feed every per-opcode
    # parser (Asm_NextToken reads qvmAsm->lexer); the decompiler lost them.
    text = text.replace(
        "  localVar_620[4] = open_004B1510;\n  create = SymbolTable_Create",
        "  localVar_620[4] = open_004B1510;\n"
        "  localVar_620[5] = (uint32_t)igi_guest_addr(localVar_450);\n"
        "  localVar_620[6] = (uint32_t)igi_guest_addr(localVar_588);\n"
        "  for (int list_offset = 0x20; list_offset <= 0x44; list_offset += 0xc) {\n"
        "    uint8_t *list_bytes = (uint8_t *)localVar_620 + list_offset;\n"
        "    *(uint32_t *)(list_bytes + 0) = (uint32_t)igi_guest_addr(list_bytes + 4);\n"
        "    *(uint32_t *)(list_bytes + 4) = 0;\n"
        "    *(uint32_t *)(list_bytes + 8) = (uint32_t)igi_guest_addr(list_bytes);\n"
        "  }\n"
        "  create = SymbolTable_Create")
    assembler.write_text(text)

    # The per-opcode assembler parsers keep the same 0x2c8-byte QvmToken on
    # their stack, split by the decompiler into a Node header, a one-byte or
    # 700-byte text view and a separate type local.  Keep one buffer and alias
    # the text views into it.
    token_patches = {
        "qtask/QvmAsm_OpBranch.c": [
            ("  uint8_t stackBytes_2c8 [8];\n  uint8_t stackUint_2c0;\n  uint8_t stackBytes_2bf [699];\n  int32_t stackInt_4;",
             "  uint8_t stack_token [0x2c8];\n"
             "  uint8_t *stackBytes_2c8 = stack_token;\n"
             "#define stackUint_2c0 stack_token[8]\n"
             "  uint8_t *stackBytes_2bf = stack_token + 9;\n"
             "#define stackInt_4 (*(int32_t *)(stack_token + 0x2c4))"),
        ],
        "qtask/QvmAsm_OpCall.c": [
            ("  uint8_t stackBytes_2c8 [8];\n  uint8_t stackUint_2c0;\n  uint8_t stackBytes_2bf [699];\n  int32_t stackInt_4;",
             "  uint8_t stack_token [0x2c8];\n"
             "  uint8_t *stackBytes_2c8 = stack_token;\n"
             "#define stackUint_2c0 stack_token[8]\n"
             "  uint8_t *stackBytes_2bf = stack_token + 9;\n"
             "#define stackInt_4 (*(int32_t *)(stack_token + 0x2c4))"),
        ],
    }
    # QvmAsm_OpPush keeps its operand in a union of int/float words; the
    # decompiler typed that as float and inserted numeric conversions, which
    # changes the bytes for the string/name index and integer cases.  Rewrite
    # the body using explicit integer and float paths.
    op_push = recovered_relative("qtask/QvmAsm_OpPush.c")
    push_text = op_push.read_text()
    push_head = push_text[:push_text.index("\nvoid QvmAsm_OpPush(") + 1]
    op_push.write_text(push_head + r"""void QvmAsm_OpPush(int * intPtr, QvmAsm * qvmAsm)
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
""")

    # A double vararg cannot travel through the fixed 32-bit argument path of
    # Game_DataSymbolLoad on arm64; pass the two 32-bit halves explicitly.
    dis_pushf = recovered_relative("qtask/QvmDis_OpPushF.c")
    text = dis_pushf.read_text()
    text = text.replace(
        "  Game_DataSymbolLoad(acStack_20,&globalData_00547eb0,(double)*((float *)igi_ptr((uintptr_t)((*param2 + 1 + param1[2])))));",
        "  { double d = (double)*((float *)igi_ptr((uintptr_t)((*param2 + 1 + param1[2]))));\n"
        "    uint64_t bits; memcpy(&bits, &d, sizeof bits);\n"
        "    Game_DataSymbolLoad(acStack_20,&globalData_00547eb0,(uint32_t)bits,(uint32_t)(bits >> 32)); }")
    if "uint64_t bits" not in text:
        raise SystemExit("QvmDis_OpPushF float patch did not apply")
    dis_pushf.write_text(text)

    dump_stack = recovered_relative("qtask/Qvm_DumpStack.c")
    text = dump_stack.read_text()
    text = text.replace(
        "        Game_DataSymbolLoad(&local_res02,&globalData_00547a60,\n"
        "                            (double)*((float *)igi_ptr((uintptr_t)((*((int32_t *)igi_ptr((uintptr_t)((virtualMachine + 0x24)))) + intValue4 * 4)))));",
        "        { double d = (double)*((float *)igi_ptr((uintptr_t)((*((int32_t *)igi_ptr((uintptr_t)((virtualMachine + 0x24)))) + intValue4 * 4))));\n"
        "          uint64_t bits; memcpy(&bits, &d, sizeof bits);\n"
        "          Game_DataSymbolLoad(&local_res02,&globalData_00547a60,(uint32_t)bits,(uint32_t)(bits >> 32)); }")
    dump_stack.write_text(text)
    for relative, replacements in token_patches.items():
        path = recovered_relative(relative)
        text = path.read_text()
        for old, new in replacements:
            if old not in text:
                raise SystemExit(f"token patch not found in {relative}")
            text = text.replace(old, new)
        path.write_text(text)
    # Qvm_OpUnary passed the address of its own qvm pointer as the popped
    # integer slot, so the unary operator saw a non-null pointer instead of the
    # operand.  Use a dedicated local for the popped value.
    op_unary = recovered_relative("qtask/Qvm_OpUnary.c")
    text = op_unary.read_text()
    if "int32_t popped_value = 0;" not in text:
        text = text.replace("  float stackFloat_4;",
                            "  float stackFloat_4;\n  int32_t popped_value = 0;", 1)
        text = text.replace("((int *)igi_ptr((uintptr_t)((&virtualMachine))))",
                            "((int *)igi_ptr((uintptr_t)((&popped_value))))")
        text = text.replace("(int)(virtualMachine)", "(int)(popped_value)")
        text = text.replace("-(int32_t)virtualMachine", "-(int32_t)popped_value")
        text = text.replace("~(uint32_t)virtualMachine", "~(uint32_t)popped_value")
        text = text.replace("(virtualMachine == (int32_t *)0x0)", "(popped_value == 0)")
        if "popped_value == 0" not in text:
            raise SystemExit("Qvm_OpUnary patch did not apply")
        op_unary.write_text(text)

    # Qvm_OpBinary is dispatched as Qvm_OpBinary(qvm, ...) but the recovered
    # body reads its Qvm pointer from the decompiler's inStack slot.  Seed that
    # slot from the first argument.
    op_binary = recovered_relative("qtask/Qvm_OpBinary.c")
    text = op_binary.read_text()
    text = text.replace("_uStack00000000", "uStack00000000")
    text = text.replace("  uint8_t uStack00000000;\n", "")
    text = text.replace("  uint32_t uStack00000000;", "  uint32_t uStack00000000;", 1)
    if "inStack00001028 = (int32_t *)igi_ptr((uintptr_t)param1);" not in text:
        text = text.replace("  Unresolved_004A54A0();",
                            "  inStack00001028 = (int32_t *)igi_ptr((uintptr_t)param1);\n  Unresolved_004A54A0();", 1)
    if "inStack00001028 = (int32_t *)igi_ptr((uintptr_t)param1);" not in text:
        raise SystemExit("Qvm_OpBinary qvm pointer patch did not apply")
    op_binary.write_text(text)

    # Qvm_Execute reads its opcode handler from the 32-bit handler table and
    # called the retail address as a host function pointer.  Route it through
    # the recovered-dispatch table instead.
    qvm_execute = recovered_relative("qtask/Qvm_Execute.c")
    execute_text = qvm_execute.read_text()
    execute_head = execute_text[:execute_text.index("\nvoid Qvm_Execute(") + 1]
    qvm_execute.write_text(execute_head + r"""void Qvm_Execute(Qvm * qvm)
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
""")
    execute_text = qvm_execute.read_text()
    if '#include "igi1vm_internal.h"' not in execute_text:
        execute_text = execute_text.replace('#include "qtask.h"',
                                            '#include "qtask.h"\n#include "igi1vm_internal.h"', 1)
        qvm_execute.write_text(execute_text)

    print(f"refreshed {len(files)} recovered files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
