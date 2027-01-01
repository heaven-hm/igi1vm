/*
 * igi1vm GUI model: drives the public C API and splits the disassembly text
 * into rows the GUI can draw.  This file holds no second copy of the QVM
 * semantics: assembling, disassembling, running and inspecting all go through
 * igi1vm_* entry points from include/igi1vm.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "model.hp"

#define GUI_FILE_LIMIT (4 * 1024 * 1024)

static int gui_read_file(const char *path, char **out_text, int *out_length)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return GUI_FAILED;
    CPLUS_NULLABLE char *text = NULL;
    int length = 0;
    int read_ok = GUI_FAILED;
    if (fseek(stream, 0, SEEK_END) == 0) {
        long size = ftell(stream);
        if (size >= 0 && size <= GUI_FILE_LIMIT) {
            rewind(stream);
            text = (char *)malloc((size_t)size + 1);
            if (text != NULL) {
                size_t read_bytes = fread(text, 1, (size_t)size, stream);
                text[read_bytes] = '\0';
                length = (int)read_bytes;
                read_ok = GUI_OK;
            }
        }
    }
    fclose(stream);
    if (read_ok == GUI_OK) {
        *out_text = text;
        *out_length = length;
    } else if (text != NULL) {
        free(text);
    }
    return read_ok;
}

static void gui_temporary_path(char *buffer, int size, const char *suffix)
{
    const char *directory = getenv("TMPDIR");
    if (directory == NULL || directory[0] == '\0')
        directory = "/tmp";
#ifdef _WIN32
    int process = _getpid();
#else
    int process = (int)getpid();
#endif
    snprintf(buffer, (size_t)size, "%s/igi1vm-gui-%d%s", directory, process, suffix);
}

static void gui_model_clear_rows(GuiModel *model)
{
    model->row_count = 0;
    if (model->disassembly_text != NULL) {
        free(model->disassembly_text);
        model->disassembly_text = NULL;
    }
    model->disassembly_length = 0;
}

/* Split the .qas text into rows in place: each newline becomes the string
 * terminator of the row that ends there, so a row is a plain C string. */
static void gui_model_split_rows(GuiModel *model)
{
    char *text = model->disassembly_text;
    if (text == NULL)
        return;
    int length = model->disassembly_length;
    int row_start = 0;
    for (int index = 0; index < length && model->row_count < GUI_MAX_ROWS; index++) {
        if (text[index] != '\n')
            continue;
        int row_end = index;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &model->rows[model->row_count];
            row->number = model->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            model->row_count++;
        }
        row_start = index + 1;
    }
    if (row_start < length && model->row_count < GUI_MAX_ROWS) {
        int row_end = length;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &model->rows[model->row_count];
            row->number = model->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            model->row_count++;
        }
    }
}

void gui_model_init(GuiModel *model)
{
    memset(model, 0, sizeof(*model));
    igi1vm_init();
    snprintf(model->status, sizeof(model->status),
             "Open a .qvm image or assemble a .qas script to begin.");
}

void gui_model_set_paths(GuiModel *model, const char *CPLUS_NULLABLE qvm_path,
                          const char *CPLUS_NULLABLE qas_path)
{
    if (qvm_path != NULL)
        snprintf(model->qvm_path, sizeof(model->qvm_path), "%s", qvm_path);
    if (qas_path != NULL)
        snprintf(model->qas_path, sizeof(model->qas_path), "%s", qas_path);
}

int gui_model_open_qvm(GuiModel *model, const char *qvm_path)
{
    gui_model_set_paths(model, qvm_path, NULL);
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_read_image_info(model->qvm_path, &model->image_info,
                                                  message, sizeof(message));
    if (result != IGI1VM_OK) {
        model->has_image = 0;
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Could not read QVM image.");
        snprintf(model->status, sizeof(model->status), "Open failed.");
        return GUI_FAILED;
    }
    model->has_image = 1;
    model->has_snapshot = 0;
    model->roundtrip_ok = 0;
    gui_model_close_vm(model);
    model->outcome = GUI_OUTCOME_NONE;
    model->instructions_executed = 0;
    if (gui_model_disassemble(model) != GUI_OK)
        return GUI_FAILED;
    snprintf(model->status, sizeof(model->status),
             "Loaded %s (%u instructions).", model->qvm_path,
             (unsigned)model->image_info.instruction_count);
    return GUI_OK;
}

int gui_model_disassemble(GuiModel *model)
{
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    if (model->qas_path[0] == '\0') {
        snprintf(model->qas_path, sizeof(model->qas_path), "%s", model->qvm_path);
        int length = (int)strlen(model->qas_path);
        if (length > 5 && strcmp(model->qas_path + length - 4, ".qvm") == 0)
            snprintf(model->qas_path + length - 4, 5, ".qas");
    }
    model->error[0] = '\0';
    gui_model_close_vm(model);
    model->outcome = GUI_OUTCOME_NONE;
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_decompile(model->qvm_path, model->qas_path, 0,
                                            message, sizeof(message));
    if (result != IGI1VM_OK) {
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Disassembly failed.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    gui_model_clear_rows(model);
    if (gui_read_file(model->qas_path, &model->disassembly_text,
                      &model->disassembly_length) != GUI_OK) {
        snprintf(model->error, sizeof(model->error),
                 "Disassembly was written but could not be read back.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    gui_model_split_rows(model);
    snprintf(model->status, sizeof(model->status), "Disassembled %d lines to %s.",
             model->row_count, model->qas_path);
    return GUI_OK;
}

int gui_model_assemble(GuiModel *model)
{
    if (model->qas_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qas path first.");
        snprintf(model->status, sizeof(model->status), "Assembly failed.");
        return GUI_FAILED;
    }
    if (model->qvm_path[0] == '\0') {
        snprintf(model->qvm_path, sizeof(model->qvm_path), "%s", model->qas_path);
        int length = (int)strlen(model->qvm_path);
        if (length > 5 && strcmp(model->qvm_path + length - 4, ".qas") == 0)
            snprintf(model->qvm_path + length - 4, 5, ".qvm");
    }
    model->error[0] = '\0';
    gui_model_close_vm(model);
    model->outcome = GUI_OUTCOME_NONE;
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_compile(model->qas_path, model->qvm_path,
                                          message, sizeof(message));
    if (result != IGI1VM_OK) {
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Assembly failed.");
        snprintf(model->status, sizeof(model->status), "Assembly failed.");
        return GUI_FAILED;
    }
    model->has_image = 1;
    model->has_snapshot = 0;
    model->roundtrip_ok = 0;
    igi1vm_read_image_info(model->qvm_path, &model->image_info, message, sizeof(message));
    snprintf(model->status, sizeof(model->status),
             "Assembled %s (%u instructions).", model->qvm_path,
             (unsigned)model->image_info.instruction_count);
    return GUI_OK;
}

void gui_model_close_vm(GuiModel *model)
{
    if (model->vm_session != NULL) {
        igi1vm_vm_close(model->vm_session);
        model->vm_session = NULL;
    }
    model->has_vm = 0;
}

static int gui_model_vm_is_runnable(const GuiModel *model)
{
    return model->has_vm && model->vm_session != NULL &&
           model->outcome != GUI_OUTCOME_NONE &&
           model->outcome != GUI_OUTCOME_STOPPED &&
           model->outcome != GUI_OUTCOME_ERROR;
}

static void gui_model_describe_outcome(GuiModel *model)
{
    switch (model->outcome) {
    case GUI_OUTCOME_LOADED:
        snprintf(model->status, sizeof(model->status),
                 "Loaded at pc %d: sp %d, tsp %d, stack depth %d.",
                 (int)model->snapshot.pc, (int)model->snapshot.sp,
                 (int)model->snapshot.tsp, (int)model->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_STEPPED:
        snprintf(model->status, sizeof(model->status),
                 "Stepped to pc %d after %d instruction%s: stack depth %d.",
                 (int)model->snapshot.pc, (int)model->instructions_executed,
                 model->instructions_executed == 1 ? "" : "s",
                 (int)model->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_STOPPED:
        snprintf(model->status, sizeof(model->status),
                 "Ran to BRK at pc %d after %d instruction%s: stack depth %d.",
                 (int)model->snapshot.pc, (int)model->instructions_executed,
                 model->instructions_executed == 1 ? "" : "s",
                 (int)model->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_BUDGET:
        snprintf(model->status, sizeof(model->status),
                 "Paused after %d instructions at pc %d (step budget reached).",
                 (int)model->instructions_executed, (int)model->snapshot.pc);
        break;
    default:
        snprintf(model->status, sizeof(model->status), "No VM state.");
        break;
    }
}

int gui_model_load_vm(GuiModel *model)
{
    gui_model_close_vm(model);
    model->error[0] = '\0';
    model->outcome = GUI_OUTCOME_NONE;
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Load failed.");
        return GUI_FAILED;
    }
    char message[512] = { 0 };
    CPLUS_NULLABLE igi1vm_vm *session = NULL;
    igi1vm_status result = igi1vm_vm_open(model->qvm_path, &session, message,
                                          sizeof(message));
    if (result != IGI1VM_OK) {
        model->has_vm = 0;
        model->has_snapshot = 0;
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message
                                     : "Could not load the QVM image for execution.");
        snprintf(model->status, sizeof(model->status), "Load failed.");
        return GUI_FAILED;
    }
    model->vm_session = session;
    model->has_vm = 1;
    model->instructions_executed = 0;
    igi1vm_image_info info;
    if (igi1vm_read_image_info(model->qvm_path, &info, message, sizeof(message)) == IGI1VM_OK) {
        model->image_info = info;
        model->has_image = 1;
    }
    igi1vm_vm_read_snapshot(session, &model->snapshot, message, sizeof(message));
    model->has_snapshot = 1;
    model->outcome = GUI_OUTCOME_LOADED;
    gui_model_describe_outcome(model);
    return GUI_OK;
}

int gui_model_step(GuiModel *model)
{
    if (!gui_model_vm_is_runnable(model) && gui_model_load_vm(model) != GUI_OK)
        return GUI_FAILED;
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_vm_step(model->vm_session, &model->snapshot,
                                          message, sizeof(message));
    model->instructions_executed = igi1vm_vm_instruction_count(model->vm_session);
    model->has_snapshot = 1;
    if (result != IGI1VM_OK) {
        model->outcome = GUI_OUTCOME_ERROR;
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "VM execution failed.");
        snprintf(model->status, sizeof(model->status),
                 "VM stopped with error %d (%s).", (int)model->snapshot.error,
                 gui_vm_error_name(model->snapshot.error));
        return GUI_FAILED;
    }
    model->outcome = model->snapshot.stop ? GUI_OUTCOME_STOPPED : GUI_OUTCOME_STEPPED;
    gui_model_describe_outcome(model);
    return GUI_OK;
}

int gui_model_run(GuiModel *model)
{
    if (!gui_model_vm_is_runnable(model) && gui_model_load_vm(model) != GUI_OK)
        return GUI_FAILED;
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_vm_run(model->vm_session, &model->snapshot,
                                         GUI_STEP_BUDGET, message, sizeof(message));
    model->instructions_executed = igi1vm_vm_instruction_count(model->vm_session);
    model->has_snapshot = 1;
    if (result != IGI1VM_OK) {
        model->outcome = GUI_OUTCOME_ERROR;
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "VM execution failed.");
        snprintf(model->status, sizeof(model->status),
                 "VM stopped with error %d (%s).", (int)model->snapshot.error,
                 gui_vm_error_name(model->snapshot.error));
        return GUI_FAILED;
    }
    model->outcome = model->snapshot.stop ? GUI_OUTCOME_STOPPED : GUI_OUTCOME_BUDGET;
    gui_model_describe_outcome(model);
    return GUI_OK;
}

int gui_model_reset_vm(GuiModel *model)
{
    return gui_model_load_vm(model);
}

int gui_model_verify_roundtrip(GuiModel *model)
{
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        return GUI_FAILED;
    }
    model->error[0] = '\0';
    gui_model_close_vm(model);
    model->outcome = GUI_OUTCOME_NONE;
    char round_text[GUI_PATH_CHARS];
    char round_image[GUI_PATH_CHARS];
    gui_temporary_path(round_text, sizeof(round_text), ".qas");
    gui_temporary_path(round_image, sizeof(round_image), ".qvm");

    char message[512] = { 0 };
    igi1vm_status decompiled = igi1vm_decompile(model->qvm_path, round_text, 0,
                                                message, sizeof(message));
    if (decompiled != IGI1VM_OK) {
        remove(round_text);
        remove(round_image);
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Disassembly failed.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        model->roundtrip_ok = 0;
        return GUI_FAILED;
    }
    igi1vm_status assembled = igi1vm_compile(round_text, round_image, message,
                                             sizeof(message));
    remove(round_text);
    if (assembled != IGI1VM_OK) {
        remove(round_image);
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Round-trip assembly failed.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        model->roundtrip_ok = 0;
        return GUI_FAILED;
    }
    CPLUS_NULLABLE char *original = NULL;
    CPLUS_NULLABLE char *rebuilt = NULL;
    int original_length = 0;
    int rebuilt_length = 0;
    int read_ok = gui_read_file(model->qvm_path, &original, &original_length) == GUI_OK &&
                  gui_read_file(round_image, &rebuilt, &rebuilt_length) == GUI_OK;
    remove(round_image);
    int identical = read_ok && original_length == rebuilt_length &&
                    memcmp(original, rebuilt, (size_t)original_length) == 0;
    if (original != NULL)
        free(original);
    if (rebuilt != NULL)
        free(rebuilt);
    model->roundtrip_ok = identical;
    if (!identical) {
        snprintf(model->error, sizeof(model->error),
                 "Reassembled image differs from the input.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        return GUI_FAILED;
    }
    snprintf(model->status, sizeof(model->status),
             "Round-trip verified: disassembly reassembled byte-identically.");
    return GUI_OK;
}

const char *gui_model_row_text(const GuiModel *model, int row_index)
{
    if (model->disassembly_text == NULL || row_index < 0 || row_index >= model->row_count)
        return "";
    return model->disassembly_text + model->rows[row_index].start;
}

const char *gui_stack_type_name(int32_t type_tag)
{
    switch (type_tag) {
    case 1: return "INT";
    case 2: return "REAL";
    case 3: return "STRING";
    case 4: return "NAME";
    case 5: return "ADDRESS";
    case 6: return "SYMBOL";
    case 7: return "DATA";
    default: return "UNKNOWN";
    }
}

const char *gui_vm_error_name(int32_t error)
{
    switch (error) {
    case 0: return "no error";
    case 1: return "stack underflow";
    case 2: return "stack overflow";
    case 3: return "internal error";
    case 5: return "illegal instruction";
    case 6: return "illegal operand";
    case 7: return "unknown identifier";
    case 8: return "identifier not a variable";
    case 9: return "identifier not a function";
    case 10: return "no function on stack";
    case 11: return "syntax error";
    case 13: return "function argument overflow";
    case 14: return "datablock not present";
    case 15: return "index out of range";
    default: return "unknown error";
    }
}

const char *gui_outcome_name(int outcome)
{
    switch (outcome) {
    case GUI_OUTCOME_LOADED: return "LOADED";
    case GUI_OUTCOME_STEPPED: return "STEPPED";
    case GUI_OUTCOME_STOPPED: return "STOPPED AT BRK";
    case GUI_OUTCOME_ERROR: return "ERROR";
    case GUI_OUTCOME_BUDGET: return "PAUSED AT BUDGET";
    default: return "NOT RUN";
    }
}

const GuiOpcodeRow *gui_opcode_table(void)
{
    static const GuiOpcodeRow table[GUI_OPCODE_ROWS] = {
        { 0x00, "BRK", "1", "-", "- (sets stop)", "Qvm_OpBrk 0x004BEC80", "BREAK" },
        { 0x01, "NOP", "1", "-", "no-op", "Qvm_OpNop 0x004BEC70", "IGNORE" },
        { 0x02, "PUSH", "1 + 4", "signed imm32", "... -> ... i", "Qvm_OpPush 0x004BE8F0", "CONST" },
        { 0x03, "PUSHB", "1 + 1", "imm8", "... -> ... i", "Qvm_OpPushB 0x004BE870", "CONST compact" },
        { 0x04, "PUSHW", "1 + 2", "imm16", "... -> ... i", "Qvm_OpPushW 0x004BE8B0", "CONST compact" },
        { 0x05, "PUSHF", "1 + 4", "float32", "... -> ... r", "Qvm_OpPushF 0x004BE9A0", "CONST float" },
        { 0x06, "PUSHA", "1 + 4", "address32", "... -> ... a", "Qvm_OpPush 0x004BE8F0", "ADDR" },
        { 0x07, "PUSHS", "1 + NUL text", "inline string", "... -> ... s", "Qvm_OpPushS 0x004BE9D0", "-" },
        { 0x08, "PUSHSI", "1 + 4", "string index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x09, "PUSHSIB", "1 + 1", "imm8 index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x0a, "PUSHSIW", "1 + 2", "imm16 index", "... -> ... s", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x0b, "PUSHI", "1 + 4", "identifier index", "... -> ... id", "Qvm_OpPushS 0x004BE9D0", "-" },
        { 0x0c, "PUSHII", "1 + 4", "imm32 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x0d, "PUSHIIB", "1 + 1", "imm8 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x0e, "PUSHIIW", "1 + 2", "imm16 index", "... -> ... id", "Qvm_OpPushIndexed 0x004BEA30", "-" },
        { 0x0f, "PUSH0", "1", "-", "... -> ... 0", "Qvm_OpPush0 0x004BE830", "CONST 0" },
        { 0x10, "PUSH1", "1", "-", "... -> ... 1", "Qvm_OpPush1 0x004BE810", "CONST 1" },
        { 0x11, "PUSHM", "1", "-", "... -> ... -1", "Qvm_OpPushM 0x004BE850", "CONST -1" },
        { 0x12, "POP", "1", "-", "... v -> ...", "Qvm_OpPop 0x004BD860", "POP" },
        { 0x13, "RET", "1", "-", "trap", "Qvm_OpIllegal 0x004BEC90", "LEAVE" },
        { 0x14, "BRA", "1 + 4", "signed rel32", "... -> ...", "Qvm_OpBranch 0x004BD730", "JUMP" },
        { 0x15, "BF", "1 + 4", "signed rel32", "cond -> ...", "Qvm_OpBranch 0x004BD730", "conditional JUMP" },
        { 0x16, "BT", "1 + 4", "signed rel32", "cond -> ...", "Qvm_OpBranch 0x004BD730", "conditional JUMP" },
        { 0x17, "JSR", "1", "-", "trap", "Qvm_OpIllegal 0x004BEC90", "CALL near" },
        { 0x18, "CALL", "1 + 4 + 4n", "arg count + targets", "... id -> ... result", "Qvm_OpCall 0x004BD880", "CALL / NATIVE" },
        { 0x19, "ADD", "1", "-", "a b -> a+b", "Qvm_OpBinary 0x004BDC40", "ADD" },
        { 0x1a, "SUB", "1", "-", "a b -> a-b", "Qvm_OpBinary 0x004BDC40", "SUB" },
        { 0x1b, "MUL", "1", "-", "a b -> a*b", "Qvm_OpBinary 0x004BDC40", "MULF / MULI" },
        { 0x1c, "DIV", "1", "-", "a b -> a/b", "Qvm_OpBinary 0x004BDC40", "DIVF / DIVI" },
        { 0x1d, "SHL", "1", "-", "a b -> a<<b", "Qvm_OpBinary 0x004BDC40", "-" },
        { 0x1e, "SHR", "1", "-", "a b -> a>>b", "Qvm_OpBinary 0x004BDC40", "-" },
        { 0x1f, "AND", "1", "-", "a b -> a&b", "Qvm_OpBinary 0x004BDC40", "BAND" },
        { 0x20, "OR", "1", "-", "a b -> a|b", "Qvm_OpBinary 0x004BDC40", "BOR" },
        { 0x21, "XOR", "1", "-", "a b -> a^b", "Qvm_OpBinary 0x004BDC40", "BXOR" },
        { 0x22, "LAND", "1", "-", "a b -> a&&b", "Qvm_OpBinary 0x004BDC40", "short-circuit" },
        { 0x23, "LOR", "1", "-", "a b -> a||b", "Qvm_OpBinary 0x004BDC40", "short-circuit" },
        { 0x24, "EQ", "1", "-", "a b -> a==b", "Qvm_OpBinary 0x004BDC40", "EQ / EQF" },
        { 0x25, "NE", "1", "-", "a b -> a!=b", "Qvm_OpBinary 0x004BDC40", "NE / NEF" },
        { 0x26, "LT", "1", "-", "a b -> a<b", "Qvm_OpBinary 0x004BDC40", "LTI / LTF" },
        { 0x27, "LE", "1", "-", "a b -> a<=b", "Qvm_OpBinary 0x004BDC40", "LEI / LEF" },
        { 0x28, "GT", "1", "-", "a b -> a>b", "Qvm_OpBinary 0x004BDC40", "GTI / GTF" },
        { 0x29, "GE", "1", "-", "a b -> a>=b", "Qvm_OpBinary 0x004BDC40", "GEI / GEF" },
        { 0x2a, "ASSIGN", "1", "-", "value lvalue -> value", "Qvm_OpAssign 0x004BDA60", "STORE" },
        { 0x2b, "PLUS", "1", "-", "a -> +a", "Qvm_OpUnary 0x004BE6A0", "-" },
        { 0x2c, "MINUS", "1", "-", "a -> -a", "Qvm_OpUnary 0x004BE6A0", "NEG" },
        { 0x2d, "INV", "1", "-", "a -> ~a", "Qvm_OpUnary 0x004BE6A0", "BCOM" },
        { 0x2e, "NOT", "1", "-", "a -> !a", "Qvm_OpUnary 0x004BE6A0", "compare-to-zero" },
        { 0x2f, "BLK", "1 + 4", "signed rel32", "... -> ...", "Qvm_OpBlk 0x004BE980", "block skip" },
        { 0x30, "ILLEGAL", "1", "-", "trap", "Qvm_OpNotImplemented 0x004BC950", "UNDEF" },
    };
    return table;
}
