#include "model.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {

std::string temporary_path(const char *suffix)
{
    std::filesystem::path directory = std::filesystem::temp_directory_path();
    std::ostringstream name;
    name << "igi1vm-gui-" << static_cast<long long>(std::hash<std::string>{}(
                                     std::filesystem::current_path().string() +
                                     suffix)) << suffix;
    return (directory / name.str()).string();
}

bool read_file(const std::string &path, std::string &out)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return false;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    out = buffer.str();
    return true;
}

void trim_line(std::string &line)
{
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        line.pop_back();
}

std::string lowercase_extension(const std::string &path)
{
    std::string extension = std::filesystem::path(path).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

} // namespace

GuiModel::GuiModel()
{
    igi1vm_init();
    status = "Open a .qvm image or assemble a .qas file to begin.";
}

bool GuiModel::open_qvm(const std::string &path)
{
    qvm_path = path;
    error.clear();
    char message[512] = {0};
    igi1vm_status result =
        igi1vm_read_image_info(path.c_str(), &image_info, message, sizeof message);
    if (result != IGI1VM_OK) {
        has_image = false;
        error = message[0] ? message : "Could not read QVM image.";
        status = "Open failed.";
        return false;
    }
    has_image = true;
    has_snapshot = false;
    roundtrip_ok = false;
    if (!disassemble())
        return false;
    status = "Loaded " + std::filesystem::path(path).filename().string() + " (" +
             std::to_string(image_info.instruction_count) + " instructions).";
    return true;
}

bool GuiModel::decompile_to(const std::string &output_path)
{
    char message[512] = {0};
    igi1vm_status result = igi1vm_decompile(qvm_path.c_str(), output_path.c_str(), 0,
                                            message, sizeof message);
    if (result != IGI1VM_OK) {
        error = message[0] ? message : "Disassembly failed.";
        status = "Disassembly failed.";
        return false;
    }
    return true;
}

bool GuiModel::disassemble()
{
    if (qvm_path.empty()) {
        error = "Enter a .qvm path first.";
        status = "Disassembly failed.";
        return false;
    }
    if (qas_path.empty())
        qas_path = std::filesystem::path(qvm_path).replace_extension(".qas").string();
    error.clear();
    if (!decompile_to(qas_path))
        return false;
    if (!read_file(qas_path, disassembly_text)) {
        error = "Disassembly was written but could not be read back.";
        status = "Disassembly failed.";
        return false;
    }
    refresh_disassembly_rows();
    status = "Disassembled " + std::to_string(disassembly_rows.size()) +
             " lines to " + qas_path + ".";
    return true;
}

void GuiModel::refresh_disassembly_rows()
{
    disassembly_rows.clear();
    std::istringstream lines(disassembly_text);
    std::string line;
    int index = 0;
    while (std::getline(lines, line)) {
        trim_line(line);
        if (line.empty())
            continue;
        DisassemblyRow row;
        char offset[16];
        std::snprintf(offset, sizeof offset, "%04d", index++);
        row.offset = offset;
        row.text = line;
        disassembly_rows.push_back(row);
    }
}

bool GuiModel::assemble()
{
    if (qas_path.empty()) {
        error = "Enter a .qas path first.";
        status = "Assembly failed.";
        return false;
    }
    if (qvm_path.empty())
        qvm_path = std::filesystem::path(qas_path).replace_extension(".qvm").string();
    error.clear();
    char message[512] = {0};
    igi1vm_status result = igi1vm_compile(qas_path.c_str(), qvm_path.c_str(),
                                          message, sizeof message);
    if (result != IGI1VM_OK) {
        error = message[0] ? message : "Assembly failed.";
        status = "Assembly failed.";
        return false;
    }
    has_image = true;
    has_snapshot = false;
    roundtrip_ok = false;
    igi1vm_read_image_info(qvm_path.c_str(), &image_info, message, sizeof message);
    status = "Assembled " + std::filesystem::path(qvm_path).filename().string() +
             " (" + std::to_string(image_info.instruction_count) + " instructions).";
    return true;
}

bool GuiModel::run()
{
    if (qvm_path.empty()) {
        error = "Enter a .qvm path first.";
        status = "Run failed.";
        return false;
    }
    error.clear();
    char message[512] = {0};
    igi1vm_status result =
        igi1vm_run_snapshot(qvm_path.c_str(), &snapshot, message, sizeof message);
    has_snapshot = true;
    if (result != IGI1VM_OK) {
        error = message[0] ? message : "VM execution failed.";
        status = "VM stopped with error " + std::to_string(snapshot.error) + ".";
        return false;
    }
    status = "VM executed to BRK: pc=" + std::to_string(snapshot.pc) +
             ", sp=" + std::to_string(snapshot.sp) +
             ", stack depth=" + std::to_string(snapshot.stack_depth) + ".";
    return true;
}

bool GuiModel::verify_roundtrip()
{
    if (qvm_path.empty()) {
        error = "Enter a .qvm path first.";
        status = "Round-trip failed.";
        return false;
    }
    error.clear();
    std::string round_text = temporary_path(".qas");
    std::string round_image = temporary_path(".qvm");
    if (!decompile_to(round_text)) {
        std::remove(round_text.c_str());
        return false;
    }
    char message[512] = {0};
    igi1vm_status result = igi1vm_compile(round_text.c_str(), round_image.c_str(),
                                          message, sizeof message);
    std::string original;
    std::string rebuilt;
    bool read_ok = read_file(qvm_path, original) && read_file(round_image, rebuilt);
    std::remove(round_text.c_str());
    std::remove(round_image.c_str());
    if (result != IGI1VM_OK || !read_ok) {
        error = message[0] ? message : "Round-trip assembly failed.";
        status = "Round-trip failed.";
        roundtrip_ok = false;
        return false;
    }
    roundtrip_ok = original == rebuilt;
    if (!roundtrip_ok) {
        error = "Reassembled image differs from the input.";
        status = "Round-trip failed.";
        return false;
    }
    status = "Round-trip verified: disassembly reassembled byte-identically.";
    return true;
}

const std::vector<OpcodeRow> &GuiModel::opcodes() const
{
    static const std::vector<OpcodeRow> table = {
        {0x00, "BRK", "1", "-", "- (sets stop)", "Qvm_OpBrk 0x004BEC80", "BREAK"},
        {0x01, "NOP", "1", "-", "no-op", "Qvm_OpNop 0x004BEC70", "IGNORE"},
        {0x02, "PUSH", "1 + 4", "signed imm32", "... -> ... i", "Qvm_OpPush 0x004BE8F0", "CONST"},
        {0x03, "PUSHB", "1 + 1", "imm8", "... -> ... i", "Qvm_OpPushB 0x004BE870", "CONST compact"},
        {0x04, "PUSHW", "1 + 2", "imm16", "... -> ... i", "Qvm_OpPushW 0x004BE8B0", "CONST compact"},
        {0x05, "PUSHF", "1 + 4", "float32", "... -> ... r", "Qvm_OpPushF 0x004BE9A0", "CONST float"},
        {0x06, "PUSHA", "1 + 4", "address32", "... -> ... a", "Qvm_OpPush 0x004BE8F0", "ADDR"},
        {0x07, "PUSHS", "1 + NUL text", "inline string", "... -> ... s", "Qvm_OpPushS 0x004BE9D0", "-"},
        {0x08, "PUSHSI", "1 + 4", "string index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x09, "PUSHSIB", "1 + 1", "imm8 index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x0a, "PUSHSIW", "1 + 2", "imm16 index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x0b, "PUSHI", "1 + 4", "identifier index", "... -> ... id", "Qvm_OpPushS 0x004BE9D0", "-"},
        {0x0c, "PUSHII", "1 + 4", "imm32 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x0d, "PUSHIIB", "1 + 1", "imm8 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x0e, "PUSHIIW", "1 + 2", "imm16 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-"},
        {0x0f, "PUSH0", "1", "-", "... -> ... 0", "Qvm_OpPush0 0x004BE830", "CONST 0"},
        {0x10, "PUSH1", "1", "-", "... -> ... 1", "Qvm_OpPush1 0x004BE810", "CONST 1"},
        {0x11, "PUSHM", "1", "-", "... -> ... -1", "Qvm_OpPushM 0x004BE850", "CONST -1"},
        {0x12, "POP", "1", "-", "... v -> ...", "Qvm_OpPop 0x004BD860", "POP"},
        {0x13, "RET", "1", "-", "trap", "Qvm_OpIllegal 0x004BEC90", "LEAVE"},
        {0x14, "BRA", "1 + 4", "signed rel32", "... -> ...", "Qvm_OpBranch 0x004BD730", "JUMP"},
        {0x15, "BF", "1 + 4", "signed rel32", "cond -> ...", "Qvm_OpBranch 0x004BD730", "conditional JUMP"},
        {0x16, "BT", "1 + 4", "signed rel32", "cond -> ...", "Qvm_OpBranch 0x004BD730", "conditional JUMP"},
        {0x17, "JSR", "1", "-", "trap", "Qvm_OpIllegal 0x004BEC90", "CALL near"},
        {0x18, "CALL", "1 + 4 + 4n", "arg count + targets", "... id -> ... result", "Qvm_OpCall 0x004BD880", "CALL / NATIVE"},
        {0x19, "ADD", "1", "-", "a b -> a+b", "Qvm_OpBinary 0x004BDC40", "ADD"},
        {0x1a, "SUB", "1", "-", "a b -> a-b", "Qvm_OpBinary 0x004BDC40", "SUB"},
        {0x1b, "MUL", "1", "-", "a b -> a*b", "Qvm_OpBinary 0x004BDC40", "MULF / MULI"},
        {0x1c, "DIV", "1", "-", "a b -> a/b", "Qvm_OpBinary 0x004BDC40", "DIVF / DIVI"},
        {0x1d, "SHL", "1", "-", "a b -> a<<b", "Qvm_OpBinary 0x004BDC40", "-"},
        {0x1e, "SHR", "1", "-", "a b -> a>>b", "Qvm_OpBinary 0x004BDC40", "-"},
        {0x1f, "AND", "1", "-", "a b -> a&b", "Qvm_OpBinary 0x004BDC40", "BAND"},
        {0x20, "OR", "1", "-", "a b -> a|b", "Qvm_OpBinary 0x004BDC40", "BOR"},
        {0x21, "XOR", "1", "-", "a b -> a^b", "Qvm_OpBinary 0x004BDC40", "BXOR"},
        {0x22, "LAND", "1", "-", "a b -> a&&b", "Qvm_OpBinary 0x004BDC40", "short-circuit"},
        {0x23, "LOR", "1", "-", "a b -> a||b", "Qvm_OpBinary 0x004BDC40", "short-circuit"},
        {0x24, "EQ", "1", "-", "a b -> a==b", "Qvm_OpBinary 0x004BDC40", "EQ / EQF"},
        {0x25, "NE", "1", "-", "a b -> a!=b", "Qvm_OpBinary 0x004BDC40", "NE / NEF"},
        {0x26, "LT", "1", "-", "a b -> a<b", "Qvm_OpBinary 0x004BDC40", "LTI / LTF"},
        {0x27, "LE", "1", "-", "a b -> a<=b", "Qvm_OpBinary 0x004BDC40", "LEI / LEF"},
        {0x28, "GT", "1", "-", "a b -> a>b", "Qvm_OpBinary 0x004BDC40", "GTI / GTF"},
        {0x29, "GE", "1", "-", "a b -> a>=b", "Qvm_OpBinary 0x004BDC40", "GEI / GEF"},
        {0x2a, "ASSIGN", "1", "-", "value lvalue -> value", "Qvm_OpAssign 0x004BDA60", "STORE"},
        {0x2b, "PLUS", "1", "-", "a -> +a", "Qvm_OpUnary 0x004BE6A0", "-"},
        {0x2c, "MINUS", "1", "-", "a -> -a", "Qvm_OpUnary 0x004BE6A0", "NEG"},
        {0x2d, "INV", "1", "-", "a -> ~a", "Qvm_OpUnary 0x004BE6A0", "BCOM"},
        {0x2e, "NOT", "1", "-", "a -> !a", "Qvm_OpUnary 0x004BE6A0", "compare-to-zero"},
        {0x2f, "BLK", "1 + 4", "signed rel32", "... -> ...", "Qvm_OpBlk 0x004BE980", "block skip"},
        {0x30, "ILLEGAL", "1", "-", "trap", "Qvm_OpNotImplemented 0x004BC950", "UNDEF"},
    };
    return table;
}
