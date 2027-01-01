#ifndef IGI1VM_GUI_MODEL_H
#define IGI1VM_GUI_MODEL_H

#include <string>
#include <vector>

#include "igi1vm.h"

struct DisassemblyRow {
    std::string offset;
    std::string text;
};

struct OpcodeRow {
    int code;
    const char *mnemonic;
    const char *encoding;
    const char *operand;
    const char *stack;
    const char *handler;
    const char *quake;
};

class GuiModel {
public:
    std::string qvm_path;
    std::string qas_path;
    std::string status;
    std::string error;
    std::string disassembly_text;
    std::vector<DisassemblyRow> disassembly_rows;
    igi1vm_image_info image_info{};
    igi1vm_vm_snapshot snapshot{};
    bool has_image = false;
    bool has_snapshot = false;
    bool roundtrip_ok = false;

    GuiModel();

    bool open_qvm(const std::string &path);
    bool disassemble();
    bool assemble();
    bool run();
    bool verify_roundtrip();
    void refresh_disassembly_rows();
    const std::vector<OpcodeRow> &opcodes() const;

private:
    bool decompile_to(const std::string &output_path);
};

#endif
