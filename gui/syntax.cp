/*
 * igi1vm GUI syntax highlighter implementation: a C-Plus tokenizer and a
 * QSC/QAS tokenizer, both pure scans over one source line.  The QSC opcode
 * names come from the generated opcode table so the two cannot drift apart.
 */
#include <string.h>

#include "model.hp"
#include "opcode_table.hp"
#include "syntax.hp"

/* C-Plus language keywords: the C++-style forms the C+ front end accepts
 * (class, method, this, drop, new, try/catch, access specifiers, ...) plus
 * the C keywords it inherits. */
static const char *syntax_keywords[] = {
    "class", "struct", "enum", "union", "typedef",
    "method", "this", "drop", "new", "try", "catch",
    "public", "private", "protected", "virtual", "override", "operator",
    "friend", "using", "namespace", "template",
    "if", "else", "switch", "case", "default", "while", "for", "do",
    "return", "break", "continue", "goto", "sizeof",
    "static", "const", "volatile", "extern", "register", "inline", "auto",
    "restrict", "constexpr", "mutable",
    "include", "define", "ifdef", "ifndef", "endif", "pragma", "undef", "elif"
};

/* C built-in type names. */
static const char *syntax_builtin_types[] = {
    "void", "char", "short", "int", "long", "float", "double",
    "signed", "unsigned", "bool", "_Bool", "wchar_t"
};

/* C+ stdlib and standard type names the editor colours as types. */
static const char *syntax_type_names[] = {
    "size_t", "ptrdiff_t", "intptr_t", "uintptr_t", "ssize_t",
    "int8_t", "int16_t", "int32_t", "int64_t",
    "uint8_t", "uint16_t", "uint32_t", "uint64_t",
    "string", "string_view", "vector", "map", "set", "deque", "list",
    "span", "array", "optional", "result", "variant",
    "shared_ptr", "unique_ptr", "FILE", "time_t", "clock_t"
};

/* Constant names that are not macros. */
static const char *syntax_constants[] = {
    "NULL", "nullptr", "true", "false", "EOF"
};

/* Multi-character operators come before their prefixes; the single-character
 * operators end the table. */
static const char *syntax_operators[] = {
    "<<=", ">>=", "...",
    "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "::",
    "+", "-", "*", "/", "%", "<", ">", "=", "!", "&", "|", "^", "~", "?"
};

static int syntax_is_letter(char value)
{
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           value == '_';
}

static int syntax_is_digit(char value)
{
    return value >= '0' && value <= '9';
}

static int syntax_is_word_char(char value)
{
    return syntax_is_letter(value) || syntax_is_digit(value);
}

static int syntax_word_equal(const char *word, int length, const char *candidate)
{
    int index = 0;
    while (index < length && candidate[index] != '\0') {
        if (word[index] != candidate[index])
            return 0;
        index++;
    }
    return index == length && candidate[index] == '\0';
}

static int syntax_name_in_table(const char *word, int length,
                                const char *const *names, int name_count)
{
    for (int index = 0; index < name_count; index++) {
        if (syntax_word_equal(word, length, names[index]))
            return 1;
    }
    return 0;
}

#define SYNTAX_TABLE_COUNT(table) ((int)(sizeof(table) / sizeof((table)[0])))

/* Scan the rest of a quoted literal starting at its opening quote; escapes
 * skip the following character.  Returns the index just past the literal, or
 * the end of the line when the literal is unterminated. */
static int syntax_scan_quoted(const char *line, int length, int cursor, char quote)
{
    cursor++;
    while (cursor < length) {
        if (line[cursor] == '\\' && cursor + 1 < length) {
            cursor += 2;
            continue;
        }
        if (line[cursor] == quote) {
            cursor++;
            break;
        }
        cursor++;
    }
    return cursor;
}

/* Scan a number literal: digits, letters (hex digits, suffixes), dots and
 * the sign of a decimal or hexadecimal exponent. */
static int syntax_scan_number(const char *line, int length, int cursor)
{
    cursor++;
    while (cursor < length) {
        char value = line[cursor];
        if (syntax_is_digit(value) || syntax_is_letter(value) || value == '.' || value == '\'') {
            if ((value == 'e' || value == 'E' || value == 'p' || value == 'P') &&
                cursor + 1 < length && (line[cursor + 1] == '+' || line[cursor + 1] == '-')) {
                cursor += 2;
                continue;
            }
            cursor++;
            continue;
        }
        break;
    }
    return cursor;
}

static int syntax_operator_length(const char *line, int length, int cursor)
{
    int operator_count = SYNTAX_TABLE_COUNT(syntax_operators);
    for (int index = 0; index < operator_count; index++) {
        const char *operator_name = syntax_operators[index];
        int operator_length = (int)strlen(operator_name);
        if (cursor + operator_length > length)
            continue;
        int matched = 1;
        for (int offset = 0; offset < operator_length; offset++) {
            if (line[cursor + offset] != operator_name[offset]) {
                matched = 0;
                break;
            }
        }
        if (matched)
            return operator_length;
    }
    return 0;
}

static int syntax_followed_by_call(const char *line, int length, int cursor)
{
    while (cursor < length && (line[cursor] == ' ' || line[cursor] == '\t'))
        cursor++;
    return cursor < length && line[cursor] == '(';
}

/* An all-uppercase word (digits and underscores allowed) reads as a macro
 * constant, e.g. GUI_OK or GUI_EDITOR_LINE_CHARS. */
static int syntax_is_macro_constant(const char *word, int length)
{
    int letters = 0;
    for (int index = 0; index < length; index++) {
        char value = word[index];
        if (value >= 'A' && value <= 'Z')
            letters++;
        else if (value == '_' || syntax_is_digit(value))
            continue;
        else
            return 0;
    }
    return letters > 0;
}

static int syntax_classify_word(const char *line, int length, int start, int end)
{
    const char *word = line + start;
    int word_length = end - start;
    if (syntax_name_in_table(word, word_length, syntax_keywords, SYNTAX_TABLE_COUNT(syntax_keywords)))
        return GUI_SYNTAX_KEYWORD;
    if (syntax_name_in_table(word, word_length, syntax_builtin_types, SYNTAX_TABLE_COUNT(syntax_builtin_types)))
        return GUI_SYNTAX_BUILTIN_TYPE;
    if (syntax_name_in_table(word, word_length, syntax_constants, SYNTAX_TABLE_COUNT(syntax_constants)))
        return GUI_SYNTAX_CONSTANT;
    if (syntax_name_in_table(word, word_length, syntax_type_names, SYNTAX_TABLE_COUNT(syntax_type_names)))
        return GUI_SYNTAX_TYPE;
    if (syntax_followed_by_call(line, length, end))
        return GUI_SYNTAX_FUNCTION_CALL;
    if (syntax_is_macro_constant(word, word_length))
        return GUI_SYNTAX_CONSTANT;
    if (word[0] >= 'A' && word[0] <= 'Z')
        return GUI_SYNTAX_TYPE;
    return GUI_SYNTAX_IDENTIFIER;
}

GuiSyntax::GuiSyntax(void)
{
}

/* Tokenize one C-Plus source line.  A block comment that does not close on
 * this line leaves state_in_out at GUI_SYNTAX_STATE_BLOCK_COMMENT so the
 * next line starts inside the comment; the closing terminator returns it to
 * GUI_SYNTAX_STATE_NORMAL and the scan continues with the rest of the line. */
int GuiSyntax::tokenize(const char *line, int *state_in_out, GuiSyntaxToken *tokens, int max_tokens)
{
    int length = line == NULL ? 0 : (int)strlen(line);
    int state = state_in_out == NULL ? GUI_SYNTAX_STATE_NORMAL : *state_in_out;
    int count = 0;
    int cursor = 0;
    int at_line_start = 1;

    while (cursor < length && count < max_tokens) {
        char value = line[cursor];
        if (value == ' ' || value == '\t' || value == '\r' || value == '\n') {
            cursor++;
            continue;
        }
        int start = cursor;
        int kind = GUI_SYNTAX_PUNCTUATION;

        if (state == GUI_SYNTAX_STATE_BLOCK_COMMENT ||
            (value == '/' && cursor + 1 < length && line[cursor + 1] == '*')) {
            if (state != GUI_SYNTAX_STATE_BLOCK_COMMENT) {
                cursor += 2;
                state = GUI_SYNTAX_STATE_BLOCK_COMMENT;
            }
            int closed = 0;
            while (cursor < length) {
                if (line[cursor] == '*' && cursor + 1 < length && line[cursor + 1] == '/') {
                    cursor += 2;
                    closed = 1;
                    break;
                }
                cursor++;
            }
            if (closed)
                state = GUI_SYNTAX_STATE_NORMAL;
            kind = GUI_SYNTAX_BLOCK_COMMENT;
        } else if (value == '/' && cursor + 1 < length && line[cursor + 1] == '/') {
            cursor = length;
            kind = GUI_SYNTAX_LINE_COMMENT;
        } else if (value == '#' && at_line_start) {
            cursor = length;
            kind = GUI_SYNTAX_PREPROCESSOR;
        } else if (value == '"') {
            cursor = syntax_scan_quoted(line, length, cursor, '"');
            kind = GUI_SYNTAX_STRING;
        } else if (value == '\'') {
            cursor = syntax_scan_quoted(line, length, cursor, '\'');
            kind = GUI_SYNTAX_CHAR_LITERAL;
        } else if (syntax_is_digit(value)) {
            cursor = syntax_scan_number(line, length, cursor);
            kind = GUI_SYNTAX_NUMBER;
        } else if (syntax_is_letter(value)) {
            while (cursor < length && syntax_is_word_char(line[cursor]))
                cursor++;
            kind = syntax_classify_word(line, length, start, cursor);
        } else {
            int operator_length = syntax_operator_length(line, length, cursor);
            if (operator_length > 0) {
                cursor += operator_length;
                kind = GUI_SYNTAX_OPERATOR;
            } else {
                cursor++;
                kind = GUI_SYNTAX_PUNCTUATION;
            }
        }
        at_line_start = 0;
        tokens[count].start = start;
        tokens[count].length = cursor - start;
        tokens[count].kind = kind;
        count++;
    }
    if (state_in_out != NULL)
        *state_in_out = state;
    return count;
}

/* Tokenize one QSC/QAS source line: the leading word is an opcode when it
 * matches the generated opcode table, @"..." and "..." are strings, @/$ name
 * addresses or symbols, and semicolons and C-style comments start comments. */
int GuiSyntax::tokenize_qsc(const char *line, GuiToken *tokens, int max_tokens)
{
    int length = line == NULL ? 0 : (int)strlen(line);
    int count = 0;
    int cursor = 0;

    while (cursor < length && count < max_tokens) {
        char value = line[cursor];
        if (value == ' ' || value == '\t' || value == '\r' || value == '\n') {
            cursor++;
            continue;
        }
        int start = cursor;
        int kind = GUI_TOKEN_PLAIN;

        if ((value == '/' && cursor + 1 < length &&
             (line[cursor + 1] == '/' || line[cursor + 1] == '*')) ||
            value == ';') {
            cursor = length;
            kind = GUI_TOKEN_COMMENT;
        } else if (value == '"' ||
                   (value == '@' && cursor + 1 < length && line[cursor + 1] == '"')) {
            if (value == '@')
                cursor++;
            cursor = syntax_scan_quoted(line, length, cursor, '"');
            kind = GUI_TOKEN_STRING;
        } else if (value == '@' || value == '$') {
            cursor++;
            while (cursor < length && (syntax_is_word_char(line[cursor]) ||
                                       line[cursor] == '-' || line[cursor] == '.'))
                cursor++;
            kind = GUI_TOKEN_ADDRESS;
        } else if (syntax_is_digit(value) ||
                   ((value == '-' || value == '+') && cursor + 1 < length &&
                    syntax_is_digit(line[cursor + 1]))) {
            if (value == '-' || value == '+')
                cursor++;
            cursor = syntax_scan_number(line, length, cursor);
            kind = GUI_TOKEN_NUMBER;
        } else if (syntax_is_letter(value)) {
            while (cursor < length && syntax_is_word_char(line[cursor]))
                cursor++;
            if (count == 0 && this->is_opcode(line + start, cursor - start))
                kind = GUI_TOKEN_OPCODE;
            else
                kind = GUI_TOKEN_IDENTIFIER;
        } else {
            cursor++;
            kind = GUI_TOKEN_PLAIN;
        }
        tokens[count].start = start;
        tokens[count].length = cursor - start;
        tokens[count].kind = kind;
        count++;
    }
    return count;
}

int GuiSyntax::is_opcode(const char *word, int length)
{
    for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
        if (syntax_word_equal(word, length, gui_opcode_rows[index].mnemonic))
            return 1;
    }
    return 0;
}

const char *GuiSyntax::kind_name(int kind)
{
    switch (kind) {
        case GUI_SYNTAX_KEYWORD:
            return "keyword";
        case GUI_SYNTAX_TYPE:
            return "type";
        case GUI_SYNTAX_BUILTIN_TYPE:
            return "builtin type";
        case GUI_SYNTAX_FUNCTION_CALL:
            return "function call";
        case GUI_SYNTAX_IDENTIFIER:
            return "identifier";
        case GUI_SYNTAX_CONSTANT:
            return "constant";
        case GUI_SYNTAX_NUMBER:
            return "number";
        case GUI_SYNTAX_STRING:
            return "string";
        case GUI_SYNTAX_CHAR_LITERAL:
            return "char literal";
        case GUI_SYNTAX_LINE_COMMENT:
            return "line comment";
        case GUI_SYNTAX_BLOCK_COMMENT:
            return "block comment";
        case GUI_SYNTAX_PREPROCESSOR:
            return "preprocessor";
        case GUI_SYNTAX_OPERATOR:
            return "operator";
        case GUI_SYNTAX_PUNCTUATION:
            return "punctuation";
        default:
            return "unknown";
    }
}
