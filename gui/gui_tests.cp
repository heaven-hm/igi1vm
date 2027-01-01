/*
 * igi1vm GUI model test: assemble -> open -> disassemble -> round-trip ->
 * load -> step -> run through the same gui/model.cp the GUI window calls.
 * No window is opened, so this runs on a headless machine.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cplus/cplus.h"
#include "stdlib/error.hp"

#include "model.hp"
#include "editor.hp"
#include "explorer.hp"
#include "syntax.hp"

static int failures = 0;

static void check(const char *what, int condition)
{
    if (condition)
        printf("  ok   %s\n", what);
    else {
        printf("  FAIL %s\n", what);
        failures++;
    }
}

static int syntax_token_is(const GuiSyntaxToken *token, const char *line, int kind,
                           const char *text)
{
    int length = (int)strlen(text);
    return token->kind == kind && token->length == length &&
           strncmp(line + token->start, text, (size_t)length) == 0;
}

static int qsc_token_is(const GuiToken *token, const char *line, int kind,
                        const char *text)
{
    int length = (int)strlen(text);
    return token->kind == kind && token->length == length &&
           strncmp(line + token->start, text, (size_t)length) == 0;
}

static int write_script(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    int written = 0;
    if (stream != NULL) {
        written = fputs(text, stream) >= 0;
        fclose(stream);
    }
    return written;
}

static void set_settings_path(const char *path)
{
#ifdef _WIN32
    _putenv_s("IGI1VM_INI", path);
#else
    setenv("IGI1VM_INI", path, 1);
#endif
}

static int count_occurrences(const char *text, const char *needle)
{
    int count = 0;
    while (text != NULL) {
        const char *found = strstr(text, needle);
        if (found == NULL)
            break;
        count++;
        text = found + strlen(needle);
    }
    return count;
}

int main(void)
{
    static GuiModel model;
    const char *qas_path = "/tmp/igi1vm-gui-test.qas";
    const char *qvm_path = "/tmp/igi1vm-gui-test.qvm";
    const char *settings_path = "/tmp/igi1vm-gui-test.ini";

    remove(settings_path);
    set_settings_path(settings_path);
    model.init();
    check("default theme dark", model.theme == GUI_THEME_DARK);
    check("script written", write_script(qas_path, "PUSH 1234\nPUSH1\nADD\nBRK\n"));

    model.set_paths(qvm_path, qas_path);
    check("assemble .qas", model.assemble() == GUI_OK);
    check("image present", model.has_image == 1);
    check("four instructions", model.image_info.instruction_count == 4);

    check("open .qvm", model.open_qvm(qvm_path) == GUI_OK);
    check("disassembly rows", model.row_count == 4);
    check("row text", strncmp(model.row_text(0), "PUSHW", 5) == 0 &&
                           strcmp(model.row_text(3), "BRK") == 0);

    check("round-trip", model.verify_roundtrip() == GUI_OK);
    check("round-trip flag", model.roundtrip_ok == 1);

    /* The run pane: load opens a live session at pc 0 with an empty stack. */
    check("load image into a session", model.load_vm() == GUI_OK);
    check("load outcome", model.outcome == GUI_OUTCOME_LOADED);
    check("load outcome name", strcmp(model.outcome_name(model.outcome), "LOADED") == 0);
    check("snapshot after load", model.has_snapshot == 1 && model.snapshot.pc == 0 &&
                                     model.snapshot.sp == model.snapshot.stack_size &&
                                     model.snapshot.stack_depth == 0);
    check("no instruction executed on load", model.instructions_executed == 0);

    /* The inspector refreshes after every single step. */
    check("first step", model.step() == GUI_OK);
    check("step outcome", model.outcome == GUI_OUTCOME_STEPPED);
    check("one instruction executed", model.instructions_executed == 1);
    check("step advanced pc", model.snapshot.pc > 0);
    check("step pushed 1234 into a typed cell",
          model.snapshot.stack_depth == 1 && model.snapshot.stack_values[0] == 1234 &&
              model.snapshot.stack_types[0] == 1);
    check("second step", model.step() == GUI_OK);
    check("third step reaches the sum", model.step() == GUI_OK &&
                                            model.snapshot.stack_values[0] == 1235 &&
                                            model.snapshot.stack_depth == 1);
    check("fourth step reaches BRK", model.step() == GUI_OK &&
                                         model.outcome == GUI_OUTCOME_STOPPED &&
                                         model.snapshot.stop != 0 &&
                                         model.snapshot.error == 0);
    check("four instructions executed", model.instructions_executed == 4);
    check("stepping a stopped VM restarts from pc 0",
          model.step() == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.snapshot.stack_depth == 1);

    check("reset returns to the loaded state",
          model.reset_vm() == GUI_OK && model.outcome == GUI_OUTCOME_LOADED &&
              model.snapshot.pc == 0 && model.snapshot.stack_depth == 0 &&
              model.instructions_executed == 0);

    /* Running from a loaded session ends at BRK with the stack intact. */
    check("run", model.run() == GUI_OK);
    check("run outcome", model.outcome == GUI_OUTCOME_STOPPED &&
                             strcmp(model.outcome_name(model.outcome), "STOPPED AT BRK") == 0);
    check("snapshot present", model.has_snapshot == 1);
    check("no VM error", model.snapshot.error == 0);
    check("stopped at BRK", model.snapshot.stop != 0);
    check("one stack cell", model.snapshot.stack_depth == 1);
    check("stack value 1235", model.snapshot.stack_values[0] == 1235);
    check("stack type INT", model.snapshot.stack_types[0] == 1);
    check("stack type name", strcmp(model.stack_type_name(model.snapshot.stack_types[0]),
                                    "INT") == 0);
    check("run executed four instructions", model.instructions_executed == 4);

    /* A VM error leaves the outcome and error state on the run pane. */
    check("error script written",
          write_script(qas_path, "PUSH 1\nJSR\n"));
    check("assemble error script", model.assemble() == GUI_OK);
    check("run reports the VM error", model.run() == GUI_FAILED);
    check("error outcome", model.outcome == GUI_OUTCOME_ERROR &&
                               strcmp(model.outcome_name(model.outcome), "ERROR") == 0);
    check("error code is illegal instruction", model.snapshot.error == 5 &&
                                                   model.snapshot.error_pc == model.snapshot.pc &&
                                                   strcmp(model.vm_error_name(model.snapshot.error),
                                                          "illegal instruction") == 0);
    check("error text shown", model.error[0] != '\0' && strstr(model.status, "error 5") != NULL);
    check("stepping an errored VM restarts",
          model.step() == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.error[0] == '\0');

    /* A missing image fails cleanly instead of leaving a stale session. */
    static GuiModel missing;
    missing.init();
    missing.set_paths("/tmp/igi1vm-gui-test-missing.qvm", NULL);
    check("missing image fails to load",
          missing.load_vm() == GUI_FAILED && missing.has_vm == 0 &&
              missing.has_snapshot == 0 && missing.error[0] != '\0');
    check("nothing run after a failed load",
          missing.step() == GUI_FAILED && missing.outcome == GUI_OUTCOME_NONE);
    check("unknown error name", strcmp(model.vm_error_name(99), "unknown error") == 0 &&
                                    strcmp(model.outcome_name(GUI_OUTCOME_NONE), "NOT RUN") == 0);

    const GuiOpcodeRow *table = model.opcode_table();
    check("opcode table", table != NULL && table[0].code == 0x00 &&
                              strcmp(table[0].mnemonic, "BRK") == 0 &&
                              table[GUI_OPCODE_ROWS - 1].code == 0x30);

    int complete_rows = table != NULL ? 1 : 0;
    if (table != NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            const GuiOpcodeRow *row = &table[index];
            if (row->code != index || row->mnemonic[0] == '\0' ||
                row->encoding[0] == '\0' || row->operand[0] == '\0' ||
                row->stack[0] == '\0' || row->handler[0] == '\0' ||
                row->quake[0] == '\0' || row->notes[0] == '\0')
                complete_rows = 0;
        }
    }
    check("every opcode row carries all spec columns", complete_rows);
    check("CALL row matches docs/vm-spec.md",
          table != NULL && strcmp(table[0x18].mnemonic, "CALL") == 0 &&
              strcmp(table[0x18].encoding, "1 + 4 + 4n") == 0 &&
              strcmp(table[0x18].handler, "Qvm_OpCall 0x004BD880") == 0);

    int all_match = 0;
    int push_match = 0;
    int handler_match = 0;
    int note_match = 0;
    int no_match = 0;
    if (table != NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            all_match += model.opcode_matches(&table[index], "");
            push_match += model.opcode_matches(&table[index], "push");
            handler_match += model.opcode_matches(&table[index], "0x004BEC80");
            note_match += model.opcode_matches(&table[index], "CONCATENAT");
            no_match += model.opcode_matches(&table[index], "zzzz");
        }
    }
    check("empty filter matches every row", all_match == GUI_OPCODE_ROWS);
    check("filter matches mnemonics", push_match == 16);
    check("filter matches handler address", handler_match == 1);
    check("filter is case-insensitive over notes", note_match == 1);
    check("unmatched filter matches nothing", no_match == 0);
    check("null filter matches every row",
          table != NULL && model.opcode_matches(&table[0], NULL) == 1);

    check("theme switch persists", model.set_theme(GUI_THEME_LIGHT) == GUI_OK);
    model.load_settings();
    check("theme restored from ini", model.theme == GUI_THEME_LIGHT);

    check("ini fixture written",
          write_script(settings_path, "[runtime]\nmode = stub\n\n[gui]\ntheme = dark\n"));
    model.load_settings();
    check("ini theme read", model.theme == GUI_THEME_DARK);
    check("ini theme rewritten", model.set_theme(GUI_THEME_LIGHT) == GUI_OK);
    char settings_text[512] = { 0 };
    FILE *ini_stream = fopen(settings_path, "rb");
    if (ini_stream != NULL) {
        size_t got = fread(settings_text, 1, sizeof(settings_text) - 1, ini_stream);
        settings_text[got] = '\0';
        fclose(ini_stream);
    }
    check("ini keeps other sections", strstr(settings_text, "mode = stub") != NULL);
    check("ini stores light theme", strstr(settings_text, "theme = light") != NULL);
    check("ini keeps a single theme key",
          count_occurrences(settings_text, "theme = ") == 1);

    remove(settings_path);
    remove(qas_path);
    remove(qvm_path);

    static GuiEditor editor;
    editor.init();
    check("editor starts empty", editor.is_empty() == 1);
    check("editor shows both columns", editor.line_numbers_visible() == 1 &&
                                        editor.opcodes_visible() == 1);
    editor.toggle_opcodes();
    check("opcode column toggles off", editor.opcodes_visible() == 0);
    editor.toggle_opcodes();

    const char *editor_source = "/tmp/igi1vm-editor-test.qsc";
    const char *editor_image = "/tmp/igi1vm-editor-test.qvm";
    check("editor source written",
          write_script(editor_source, "PUSH 1234\nPUSH1\nADD\nBRK\n"));
    check("editor opens the source", editor.open_source(editor_source) == GUI_EDITOR_OK);
    check("editor counts the lines", editor.line_total() == 5);
    check("editor reports the first opcode",
          strcmp(editor.line_text(0), "PUSH 1234") == 0);
    char first_opcode[32];
    editor.line_opcode(0, first_opcode, (int)sizeof(first_opcode));
    check("opcode column reads PUSH", strcmp(first_opcode, "PUSH") == 0);

    snprintf(editor.line(1), GUI_EDITOR_LINE_CHARS, "PUSH 99");
    editor.sync_text();
    editor.mark_dirty();
    check("editor marks the document modified", editor.is_dirty() == 1);
    check("editor compiles the edited text", editor.compile_to(editor_image) == GUI_EDITOR_OK);
    check("compiling keeps the buffer modified", editor.is_dirty() == 1);

    static GuiModel image_model;
    image_model.init();
    check("compiled image opens", image_model.open_qvm(editor_image) == GUI_OK);
    check("compiled image has 4 instructions",
          image_model.image_info.instruction_count == 4);

    check("editor decompiles the image to QSC",
          editor.open_image(editor_image) == GUI_EDITOR_OK);
    check("decompiled text is QSC, not assembly",
          strcmp(editor.line_text(0), "1234 + 99;") == 0);
    check("decompile resets the modified flag", editor.is_dirty() == 0);
    check("editor validates the decompiled QSC", editor.validate() == GUI_EDITOR_OK);

    const char *qsc_source = "/tmp/igi1vm-editor-qsc-test.qsc";
    check("QSC source written",
          write_script(qsc_source, "Foo(\"hello\", 2001, 3.5);\n"));
    check("editor opens QSC source", editor.open_source(qsc_source) == GUI_EDITOR_OK);
    check("editor compiles QSC source to an image",
          editor.compile_to(editor_image) == GUI_EDITOR_OK);
    check("editor decompiles the QSC-built image",
          editor.open_image(editor_image) == GUI_EDITOR_OK);
    check("decompiled QSC matches the source",
          strcmp(editor.line_text(0), "Foo(\"hello\", 2001, 3.5);") == 0);

    editor.open_source(editor_source);
    editor.caret_at(0, 4);
    editor.insert_text("_X");
    check("typing inserts at the caret", strcmp(editor.line_text(0), "PUSH_X 1234") == 0);
    check("caret follows the insert", editor.caret_column() == 6);
    editor.delete_backward();
    check("backspace removes the typed text", strcmp(editor.line_text(0), "PUSH_ 1234") == 0);
    editor.delete_forward();
    check("delete removes forward", strcmp(editor.line_text(0), "PUSH_1234") == 0);
    editor.caret_up();
    check("up stays on the first line", editor.caret_line_index() == 0);
    editor.caret_down();
    check("down moves to the second line", editor.caret_line_index() == 1);
    editor.caret_home();
    check("home goes to column one", editor.caret_column() == 0);
    editor.caret_end();
    check("end goes past the last character", editor.caret_column() == 5);
    check("caret edit marks the buffer modified", editor.is_dirty() == 1);
    editor.insert_text("Z");
    check("undo history records the edit", editor.can_undo() == 1);
    editor.undo();
    check("undo restores the previous text", strcmp(editor.line_text(1), "PUSH1") == 0);
    check("redo is available after undo", editor.can_redo() == 1);
    editor.redo();
    check("redo reapplies the edit", strstr(editor.line_text(1), "Z") != NULL);

    remove(editor_source);
    remove(editor_image);

    /* The file explorer over a scratch tree it creates and removes itself. */
    static GuiExplorer explorer;
    const char *explorer_root = "/tmp/igi1vm-explorer-test-tree";
    const char *explorer_notes = "/tmp/igi1vm-explorer-test-tree/notes";
    explorer.init();
    explorer.set_root("/tmp");
    int leftover = -1;
    for (int index = 0; index < explorer.count(); index++) {
        if (strcmp(explorer.name(index), "igi1vm-explorer-test-tree") == 0)
            leftover = index;
    }
    if (leftover >= 0)
        explorer.delete_entry(leftover);
    check("explorer creates its scratch root",
          explorer.make_directory("/tmp", "igi1vm-explorer-test-tree") == GUI_EXPLORER_OK);
    explorer.set_root(explorer_root);
    check("explorer starts with no entries", explorer.count() == 0);

    check("explorer creates a file",
          explorer.create_file(explorer_root, "alpha.txt") == GUI_EXPLORER_OK);
    check("explorer creates another file",
          explorer.create_file(explorer_root, "beta.txt") == GUI_EXPLORER_OK);
    check("explorer creates a dot file",
          explorer.create_file(explorer_root, ".hidden") == GUI_EXPLORER_OK);
    check("explorer makes a subdirectory",
          explorer.make_directory(explorer_root, "notes") == GUI_EXPLORER_OK);
    check("hidden entries are skipped", explorer.count() == 3);
    check("directories sort before files",
          explorer.is_directory(0) == 1 && strcmp(explorer.name(0), "notes") == 0 &&
              explorer.is_directory(1) == 0);
    check("files sort by name",
          strcmp(explorer.name(1), "alpha.txt") == 0 &&
              strcmp(explorer.name(2), "beta.txt") == 0);
    check("entries carry full paths at depth zero",
          strcmp(explorer.path(1), "/tmp/igi1vm-explorer-test-tree/alpha.txt") == 0 &&
              explorer.depth(0) == 0 && explorer.depth(2) == 0);

    check("explorer creates a file inside the subdirectory",
          explorer.create_file(explorer_notes, "inner.txt") == GUI_EXPLORER_OK);
    check("collapsed subdirectory hides its children", explorer.count() == 3);
    check("expand the subdirectory", explorer.toggle(0) == GUI_EXPLORER_OK);
    check("expanded state is remembered", explorer.is_expanded(explorer_notes) == 1);
    check("expanded children follow their parent",
          explorer.count() == 4 && strcmp(explorer.name(1), "inner.txt") == 0 &&
              explorer.depth(1) == 1 && explorer.is_directory(1) == 0 &&
              strcmp(explorer.path(1), "/tmp/igi1vm-explorer-test-tree/notes/inner.txt") == 0);
    check("collapse the subdirectory",
          explorer.toggle(0) == GUI_EXPLORER_OK && explorer.count() == 3 &&
              explorer.is_expanded(explorer_notes) == 0);
    check("non-directory toggle is refused", explorer.toggle(1) == GUI_EXPLORER_FAILED);

    check("invalid rename is refused",
          explorer.rename_entry(1, "../escape") == GUI_EXPLORER_FAILED &&
              explorer.rename_entry(99, "x") == GUI_EXPLORER_FAILED);
    check("rename a file", explorer.rename_entry(1, "gamma.txt") == GUI_EXPLORER_OK);
    check("renamed file sorts into place",
          strcmp(explorer.name(1), "beta.txt") == 0 &&
              strcmp(explorer.name(2), "gamma.txt") == 0 &&
              strcmp(explorer.path(2), "/tmp/igi1vm-explorer-test-tree/gamma.txt") == 0);
    check("delete a file",
          explorer.delete_entry(2) == GUI_EXPLORER_OK && explorer.count() == 2 &&
              strcmp(explorer.name(1), "beta.txt") == 0);
    check("delete removes a directory with its contents",
          explorer.toggle(0) == GUI_EXPLORER_OK && explorer.count() == 3 &&
              explorer.delete_entry(0) == GUI_EXPLORER_OK && explorer.count() == 1 &&
              strcmp(explorer.name(0), "beta.txt") == 0 &&
              explorer.is_expanded(explorer_notes) == 0);

    check("explorer remembers its working directory",
          strcmp(explorer.working_directory(), explorer_root) == 0);
    static GuiExplorer restored_explorer;
    restored_explorer.init();
    check("explorer restores the remembered directory",
          restored_explorer.restore_working_directory() == GUI_EXPLORER_OK &&
              strcmp(restored_explorer.working_directory(), explorer_root) == 0 &&
              restored_explorer.count() == 1 &&
              strcmp(restored_explorer.name(0), "beta.txt") == 0);

    explorer.set_root("/tmp");
    int tree_index = -1;
    for (int index = 0; index < explorer.count(); index++) {
        if (strcmp(explorer.name(index), "igi1vm-explorer-test-tree") == 0)
            tree_index = index;
    }
    check("explorer removes its scratch tree",
          tree_index >= 0 && explorer.delete_entry(tree_index) == GUI_EXPLORER_OK);
    char explorer_state[GUI_EXPLORER_PATH_CHARS];
    const char *explorer_temp = getenv("TMPDIR");
    if (explorer_temp == NULL || explorer_temp[0] == '\0')
        explorer_temp = "/tmp";
    snprintf(explorer_state, sizeof(explorer_state), "%s/igi1vm-explorer-working.txt",
             explorer_temp);
    remove(explorer_state);

    /* C-Plus syntax highlighter: one token per kind over a single line. */
    static GuiSyntax syntax;
    GuiSyntaxToken tokens[GUI_SYNTAX_TOKEN_MAX];
    const char *code_line = "int main(void) { return value + 1; }";
    int comment_state = GUI_SYNTAX_STATE_NORMAL;
    int code_count = syntax.tokenize(code_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax tokenizes a C-Plus line", code_count == 12 &&
                                               comment_state == GUI_SYNTAX_STATE_NORMAL);
    check("syntax: builtin type", syntax_token_is(&tokens[0], code_line, GUI_SYNTAX_BUILTIN_TYPE, "int"));
    check("syntax: function call", syntax_token_is(&tokens[1], code_line, GUI_SYNTAX_FUNCTION_CALL, "main"));
    check("syntax: punctuation", syntax_token_is(&tokens[2], code_line, GUI_SYNTAX_PUNCTUATION, "("));
    check("syntax: keyword", syntax_token_is(&tokens[6], code_line, GUI_SYNTAX_KEYWORD, "return"));
    check("syntax: identifier", syntax_token_is(&tokens[7], code_line, GUI_SYNTAX_IDENTIFIER, "value"));
    check("syntax: operator", syntax_token_is(&tokens[8], code_line, GUI_SYNTAX_OPERATOR, "+"));
    check("syntax: number", syntax_token_is(&tokens[9], code_line, GUI_SYNTAX_NUMBER, "1"));

    const char *type_line = "const char *name = \"text\";";
    int type_count = syntax.tokenize(type_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: string", type_count == 7 &&
                                syntax_token_is(&tokens[0], type_line, GUI_SYNTAX_KEYWORD, "const") &&
                                syntax_token_is(&tokens[3], type_line, GUI_SYNTAX_IDENTIFIER, "name") &&
                                syntax_token_is(&tokens[5], type_line, GUI_SYNTAX_STRING, "\"text\""));
    const char *escaped_line = "const char *s = \"a\\\"b\";";
    syntax.tokenize(escaped_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: escaped string", syntax_token_is(&tokens[5], escaped_line, GUI_SYNTAX_STRING,
                                                    "\"a\\\"b\""));

    const char *class_line = "class GuiSyntax {";
    syntax.tokenize(class_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: class keyword and type",
          syntax_token_is(&tokens[0], class_line, GUI_SYNTAX_KEYWORD, "class") &&
              syntax_token_is(&tokens[1], class_line, GUI_SYNTAX_TYPE, "GuiSyntax"));
    const char *stdlib_line = "uint32_t count = 0x1F;";
    syntax.tokenize(stdlib_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: stdlib type and hex number",
          syntax_token_is(&tokens[0], stdlib_line, GUI_SYNTAX_TYPE, "uint32_t") &&
              syntax_token_is(&tokens[3], stdlib_line, GUI_SYNTAX_NUMBER, "0x1F"));
    const char *constant_line = "int limit = GUI_TOKEN_MAX; if (p == NULL) return;";
    syntax.tokenize(constant_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: constants",
          syntax_token_is(&tokens[3], constant_line, GUI_SYNTAX_CONSTANT, "GUI_TOKEN_MAX") &&
              syntax_token_is(&tokens[9], constant_line, GUI_SYNTAX_CONSTANT, "NULL"));

    const char *char_line = "char quote = '\\n';";
    syntax.tokenize(char_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: char literal", syntax_token_is(&tokens[3], char_line, GUI_SYNTAX_CHAR_LITERAL, "'\\n'"));

    const char *comment_line = "int value = 1; // count";
    int comment_count = syntax.tokenize(comment_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: line comment", comment_count == 6 &&
                                      syntax_token_is(&tokens[5], comment_line, GUI_SYNTAX_LINE_COMMENT,
                                                      "// count"));

    const char *block_first = "int before = 1; /* start of comment";
    comment_state = GUI_SYNTAX_STATE_NORMAL;
    int first_count = syntax.tokenize(block_first, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: block comment opens",
          first_count == 6 && comment_state == GUI_SYNTAX_STATE_BLOCK_COMMENT &&
              syntax_token_is(&tokens[5], block_first, GUI_SYNTAX_BLOCK_COMMENT,
                              "/* start of comment"));
    const char *block_last = "still comment */ int after = 2;";
    int last_count = syntax.tokenize(block_last, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: block comment closes and the line resumes",
          last_count == 6 && comment_state == GUI_SYNTAX_STATE_NORMAL &&
              syntax_token_is(&tokens[0], block_last, GUI_SYNTAX_BLOCK_COMMENT, "still comment */") &&
              syntax_token_is(&tokens[1], block_last, GUI_SYNTAX_BUILTIN_TYPE, "int") &&
              syntax_token_is(&tokens[2], block_last, GUI_SYNTAX_IDENTIFIER, "after") &&
              syntax_token_is(&tokens[4], block_last, GUI_SYNTAX_NUMBER, "2"));
    const char *block_middle = " * middle line";
    comment_state = GUI_SYNTAX_STATE_BLOCK_COMMENT;
    int middle_count = syntax.tokenize(block_middle, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: block comment spans a whole line",
          middle_count == 1 && comment_state == GUI_SYNTAX_STATE_BLOCK_COMMENT &&
              syntax_token_is(&tokens[0], block_middle, GUI_SYNTAX_BLOCK_COMMENT, "* middle line"));

    const char *preprocessor_line = "#define VALUE 1";
    comment_state = GUI_SYNTAX_STATE_NORMAL;
    int preprocessor_count = syntax.tokenize(preprocessor_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: preprocessor line", preprocessor_count == 1 &&
                                            syntax_token_is(&tokens[0], preprocessor_line,
                                                            GUI_SYNTAX_PREPROCESSOR, "#define VALUE 1"));
    const char *include_line = "  #include <stdio.h>";
    syntax.tokenize(include_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: indented include", syntax_token_is(&tokens[0], include_line,
                                                      GUI_SYNTAX_PREPROCESSOR, "#include <stdio.h>"));

    const char *operator_line = "total += count -> next;";
    int operator_count = syntax.tokenize(operator_line, &comment_state, tokens, GUI_SYNTAX_TOKEN_MAX);
    check("syntax: multi-character operators",
          operator_count == 6 &&
              syntax_token_is(&tokens[1], operator_line, GUI_SYNTAX_OPERATOR, "+=") &&
              syntax_token_is(&tokens[3], operator_line, GUI_SYNTAX_OPERATOR, "->"));

    check("syntax: kind names",
          strcmp(syntax.kind_name(GUI_SYNTAX_KEYWORD), "keyword") == 0 &&
              strcmp(syntax.kind_name(GUI_SYNTAX_FUNCTION_CALL), "function call") == 0 &&
              strcmp(syntax.kind_name(GUI_SYNTAX_BLOCK_COMMENT), "block comment") == 0);

    /* QSC/QAS tokenizer: opcode mnemonics, identifiers, numbers, strings,
     * addresses and comments. */
    GuiToken qsc_tokens[GUI_TOKEN_MAX];
    const char *qsc_line = "PUSH 1234 ; load the constant";
    int qsc_count = syntax.tokenize_qsc(qsc_line, qsc_tokens, GUI_TOKEN_MAX);
    check("qsc tokenizes an instruction line",
          qsc_count == 3 &&
              qsc_token_is(&qsc_tokens[0], qsc_line, GUI_TOKEN_OPCODE, "PUSH") &&
              qsc_token_is(&qsc_tokens[1], qsc_line, GUI_TOKEN_NUMBER, "1234") &&
              qsc_token_is(&qsc_tokens[2], qsc_line, GUI_TOKEN_COMMENT, "; load the constant"));
    const char *qsc_string_line = "PUSHS @\"hello world\"";
    int qsc_string_count = syntax.tokenize_qsc(qsc_string_line, qsc_tokens, GUI_TOKEN_MAX);
    check("qsc tokenizes an @ string",
          qsc_string_count == 2 &&
              qsc_token_is(&qsc_tokens[0], qsc_string_line, GUI_TOKEN_OPCODE, "PUSHS") &&
              qsc_token_is(&qsc_tokens[1], qsc_string_line, GUI_TOKEN_STRING, "@\"hello world\""));
    const char *qsc_call_line = "CALL some_native // target";
    int qsc_call_count = syntax.tokenize_qsc(qsc_call_line, qsc_tokens, GUI_TOKEN_MAX);
    check("qsc tokenizes an identifier and a comment",
          qsc_call_count == 3 &&
              qsc_token_is(&qsc_tokens[0], qsc_call_line, GUI_TOKEN_OPCODE, "CALL") &&
              qsc_token_is(&qsc_tokens[1], qsc_call_line, GUI_TOKEN_IDENTIFIER, "some_native") &&
              qsc_token_is(&qsc_tokens[2], qsc_call_line, GUI_TOKEN_COMMENT, "// target"));
    const char *qsc_address_line = "PUSH $slot -7";
    syntax.tokenize_qsc(qsc_address_line, qsc_tokens, GUI_TOKEN_MAX);
    check("qsc tokenizes an address and a negative number",
          qsc_token_is(&qsc_tokens[1], qsc_address_line, GUI_TOKEN_ADDRESS, "$slot") &&
              qsc_token_is(&qsc_tokens[2], qsc_address_line, GUI_TOKEN_NUMBER, "-7"));
    const char *qsc_bad_line = "not_an_opcode 7";
    syntax.tokenize_qsc(qsc_bad_line, qsc_tokens, GUI_TOKEN_MAX);
    check("qsc opcodes come from the opcode table",
          syntax.is_opcode("PUSH", 4) == 1 && syntax.is_opcode("NOPE", 4) == 0 &&
              qsc_token_is(&qsc_tokens[0], qsc_bad_line, GUI_TOKEN_IDENTIFIER, "not_an_opcode"));
    const char *token_source = "/tmp/igi1vm-syntax-editor-test.qsc";
    check("syntax editor source written", write_script(token_source, "PUSH 1234\nADD\n"));
    static GuiEditor token_editor;
    token_editor.init();
    check("editor tokenize uses the qsc tokenizer",
          token_editor.open_source(token_source) == GUI_EDITOR_OK &&
              token_editor.tokenize(0, qsc_tokens, GUI_TOKEN_MAX) > 0 &&
              qsc_token_is(&qsc_tokens[0], token_editor.line_text(0), GUI_TOKEN_OPCODE, "PUSH"));
    remove(token_source);

    printf("GUI model tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
