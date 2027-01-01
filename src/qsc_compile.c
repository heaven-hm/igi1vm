/*
 * QSC -> QVM assembly text.
 *
 * Compiles the parsed QSC script into the assembly dialect the recovered
 * QvmAsm_Assemble accepts.  The instruction selection mirrors the web
 * editor's QVM compiler: PUSH0/PUSH1/PUSHM for the special integers,
 * PUSH for other immediates, PUSHF for floats, PUSHI for identifier
 * operands (the assembler narrows those to PUSHIIB/PUSHIIW/PUSHII),
 * PUSHS for strings and CALL with one inline argument block per argument.
 *
 * Control flow uses the shapes the decompiler recognises:
 *   if/else : <test>; BF else; <then>; BRA end; else: <else>; end:
 *   while   : loop: <test>; BF end; <body>; BRA loop; end:
 *
 * Ported from heaven-hm/project-igi-qvm-editor-web (Heaven-HM; MIT at the
 * time of porting) by the same copyright holder.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"
#include "qsc_parser.h"
#include "qsc_text.h"

typedef struct qsc_emit_context {
    qsc_text text;
    unsigned long label_count;
    int failed;
    char *error;
    size_t error_size;
} qsc_emit_context;

static void emit_error(qsc_emit_context *context, const char *format, ...)
{
    if (context->failed)
        return;
    context->failed = 1;
    if (context->error == NULL || context->error_size == 0)
        return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(context->error, context->error_size, format, arguments);
    va_end(arguments);
}

static int emit_line(qsc_emit_context *context, const char *format, ...)
{
    if (context->failed)
        return 0;
    va_list arguments;
    va_start(arguments, format);
    va_list measure;
    va_copy(measure, arguments);
    int needed = vsnprintf(NULL, 0, format, measure);
    va_end(measure);
    if (needed < 0) {
        va_end(arguments);
        emit_error(context, "Unable to format a QVM assembly line");
        return 0;
    }
    char *line = (char *)malloc((size_t)needed + 1);
    if (line == NULL) {
        va_end(arguments);
        emit_error(context, "Out of memory compiling QSC");
        return 0;
    }
    vsnprintf(line, (size_t)needed + 1, format, arguments);
    va_end(arguments);
    int ok = qsc_text_append(&context->text, line, (size_t)needed) &&
             qsc_text_append(&context->text, "\n", 1);
    free(line);
    if (!ok)
        emit_error(context, "Out of memory compiling QSC");
    return ok;
}

/* Fixed-point decimal the assembler's float grammar accepts; %.55f carries
 * enough digits to rebuild every 32-bit float, including the denormals. */
static void format_assembly_float(float value, char *buffer, size_t size)
{
    snprintf(buffer, size, "%.55f", (double)value);
    size_t length = strlen(buffer);
    while (length > 0 && buffer[length - 1] == '0')
        buffer[--length] = '\0';
    if (length > 0 && buffer[length - 1] == '.') {
        buffer[length] = '0';
        buffer[length + 1] = '\0';
    }
}

static char *escape_assembly_string(qsc_emit_context *context,
                                    const char *text)
{
    size_t length = strlen(text);
    size_t escaped_length = 0;
    for (size_t index = 0; index < length; index++) {
        char character = text[index];
        escaped_length += (character == '\\' || character == '\t' ||
                           character == '\r' || character == '\n' ||
                           character == '"') ? 2u : 1u;
    }
    char *escaped = (char *)malloc(escaped_length + 1);
    if (escaped == NULL) {
        emit_error(context, "Out of memory compiling QSC");
        return NULL;
    }
    size_t position = 0;
    for (size_t index = 0; index < length; index++) {
        char character = text[index];
        switch (character) {
        case '\\': escaped[position++] = '\\'; escaped[position++] = '\\'; break;
        case '\t': escaped[position++] = '\\'; escaped[position++] = 't'; break;
        case '\r': escaped[position++] = '\\'; escaped[position++] = 'r'; break;
        case '\n': escaped[position++] = '\\'; escaped[position++] = 'n'; break;
        case '"': escaped[position++] = '\\'; escaped[position++] = '"'; break;
        default: escaped[position++] = character; break;
        }
    }
    escaped[position] = '\0';
    return escaped;
}

static int emit_expression(qsc_emit_context *context,
                           const qsc_parse_node *node);
static int emit_statement(qsc_emit_context *context, const qsc_parse_node *node);

static const char *binary_mnemonic(const char *op)
{
    if (strcmp(op, "+") == 0) return "ADD";
    if (strcmp(op, "-") == 0) return "SUB";
    if (strcmp(op, "*") == 0) return "MUL";
    if (strcmp(op, "/") == 0) return "DIV";
    if (strcmp(op, "<<") == 0) return "SHL";
    if (strcmp(op, ">>") == 0) return "SHR";
    if (strcmp(op, "&") == 0) return "AND";
    if (strcmp(op, "|") == 0) return "OR";
    if (strcmp(op, "^") == 0) return "XOR";
    if (strcmp(op, "&&") == 0) return "LAND";
    if (strcmp(op, "||") == 0) return "LOR";
    if (strcmp(op, "==") == 0) return "EQ";
    if (strcmp(op, "!=") == 0) return "NE";
    if (strcmp(op, "<") == 0) return "LT";
    if (strcmp(op, "<=") == 0) return "LE";
    if (strcmp(op, ">") == 0) return "GT";
    if (strcmp(op, ">=") == 0) return "GE";
    if (strcmp(op, "=") == 0) return "ASSIGN";
    return NULL;
}

static const char *unary_mnemonic(const char *op)
{
    if (strcmp(op, "-") == 0) return "MINUS";
    if (strcmp(op, "+") == 0) return "PLUS";
    if (strcmp(op, "~") == 0) return "INV";
    if (strcmp(op, "!") == 0) return "NOT";
    return NULL;
}

static int emit_call(qsc_emit_context *context, const qsc_parse_node *node)
{
    unsigned long label = context->label_count++;
    if (!emit_line(context, "PUSHI %s", node->text))
        return 0;
    if (node->child_count == 0) {
        if (!emit_line(context, "CALL ()"))
            return 0;
        if (!emit_line(context, "BRA QEND%lu", label))
            return 0;
        if (!emit_line(context, "QEND%lu:", label))
            return 0;
        return 1;
    }
    qsc_text argument_list;
    memset(&argument_list, 0, sizeof argument_list);
    for (size_t index = 0; index < node->child_count; index++) {
        char name[64];
        snprintf(name, sizeof name, "%sQARG%lu_%zu", index ? ", " : "",
                 label, index);
        if (!qsc_text_append_string(&argument_list, name)) {
            qsc_text_free(&argument_list);
            emit_error(context, "Out of memory compiling QSC");
            return 0;
        }
    }
    int ok = qsc_text_append_string(&context->text, "CALL (") &&
             qsc_text_append_string(&context->text, argument_list.data) &&
             qsc_text_append_string(&context->text, ")\n");
    qsc_text_free(&argument_list);
    if (!ok) {
        emit_error(context, "Out of memory compiling QSC");
        return 0;
    }
    if (!emit_line(context, "BRA QEND%lu", label))
        return 0;
    for (size_t index = 0; index < node->child_count; index++) {
        if (!emit_line(context, "QARG%lu_%zu:", label, index))
            return 0;
        if (!emit_expression(context, node->children[index]))
            return 0;
        if (!emit_line(context, "BRK"))
            return 0;
    }
    if (!emit_line(context, "QEND%lu:", label))
        return 0;
    return 1;
}

static int emit_expression(qsc_emit_context *context,
                           const qsc_parse_node *node)
{
    if (context->failed)
        return 0;
    switch (node->kind) {
    case QSC_PARSE_INT: {
        uint32_t value = (uint32_t)node->int_value;
        if (value == 0)
            return emit_line(context, "PUSH0");
        if (value == 1)
            return emit_line(context, "PUSH1");
        if (value == 0xFFFFFFFFu)
            return emit_line(context, "PUSHM");
        return emit_line(context, "PUSH %u", value);
    }
    case QSC_PARSE_FLOAT: {
        char text[512];
        format_assembly_float(node->float_value, text, sizeof text);
        return emit_line(context, "PUSHF %s", text);
    }
    case QSC_PARSE_BOOL:
        return emit_line(context, "PUSHI %s",
                         node->bool_value ? "TRUE" : "FALSE");
    case QSC_PARSE_STRING: {
        char *escaped = escape_assembly_string(context, node->text);
        if (escaped == NULL)
            return 0;
        int ok = emit_line(context, "PUSHS \"%s\"", escaped);
        free(escaped);
        return ok;
    }
    case QSC_PARSE_IDENT:
        return emit_line(context, "PUSHI %s", node->text);
    case QSC_PARSE_UNARY: {
        const char *mnemonic = unary_mnemonic(node->text);
        if (mnemonic == NULL) {
            emit_error(context, "unknown unary operator '%s'", node->text);
            return 0;
        }
        if (!emit_expression(context, node->children[0]))
            return 0;
        return emit_line(context, "%s", mnemonic);
    }
    case QSC_PARSE_BINARY: {
        const char *mnemonic = binary_mnemonic(node->text);
        if (mnemonic == NULL) {
            emit_error(context, "unknown binary operator '%s'", node->text);
            return 0;
        }
        if (!emit_expression(context, node->children[0]) ||
            !emit_expression(context, node->children[1]))
            return 0;
        return emit_line(context, "%s", mnemonic);
    }
    case QSC_PARSE_CALL:
        return emit_call(context, node);
    default:
        emit_error(context, "unexpected expression node while compiling QSC");
        return 0;
    }
}

static int emit_statement(qsc_emit_context *context, const qsc_parse_node *node)
{
    if (context->failed)
        return 0;
    switch (node->kind) {
    case QSC_PARSE_PROGRAM:
    case QSC_PARSE_BLOCK:
        for (size_t index = 0; index < node->child_count; index++)
            if (!emit_statement(context, node->children[index]))
                return 0;
        return 1;
    case QSC_PARSE_EXPR_STMT:
        if (!emit_expression(context, node->children[0]))
            return 0;
        return emit_line(context, "POP");
    case QSC_PARSE_IF: {
        unsigned long label = context->label_count++;
        int has_else = node->child_count >= 3;
        if (!emit_expression(context, node->children[0]))
            return 0;
        if (!emit_line(context, "BF %s%lu", has_else ? "QELSE" : "QEND", label))
            return 0;
        if (!emit_statement(context, node->children[1]))
            return 0;
        if (!emit_line(context, "BRA QEND%lu", label))
            return 0;
        if (has_else) {
            if (!emit_line(context, "QELSE%lu:", label))
                return 0;
            if (!emit_statement(context, node->children[2]))
                return 0;
            if (!emit_line(context, "QEND%lu:", label))
                return 0;
        } else if (!emit_line(context, "QEND%lu:", label)) {
            return 0;
        }
        return 1;
    }
    case QSC_PARSE_WHILE: {
        unsigned long label = context->label_count++;
        if (!emit_line(context, "QLOOP%lu:", label))
            return 0;
        if (!emit_expression(context, node->children[0]))
            return 0;
        if (!emit_line(context, "BF QEND%lu", label))
            return 0;
        if (!emit_statement(context, node->children[1]))
            return 0;
        if (!emit_line(context, "BRA QLOOP%lu", label))
            return 0;
        return emit_line(context, "QEND%lu:", label);
    }
    default:
        emit_error(context, "unexpected statement node while compiling QSC");
        return 0;
    }
}

char *qsc_compile_to_assembly(const char *source, size_t length,
                              char *error, size_t error_size)
{
    qsc_token_list tokens;
    if (!qsc_lex(source, length, &tokens)) {
        if (error != NULL && error_size > 0)
            snprintf(error, error_size, "%s", tokens.error);
        qsc_token_list_free(&tokens);
        return NULL;
    }
    qsc_parse_node *program = qsc_parse_tokens(&tokens, error, error_size);
    qsc_token_list_free(&tokens);
    if (program == NULL)
        return NULL;

    qsc_emit_context context;
    memset(&context, 0, sizeof context);
    context.error = error;
    context.error_size = error_size;
    if (!emit_statement(&context, program))
        emit_error(&context, "QSC compilation failed");
    qsc_parse_node_free(program);
    if (context.failed) {
        qsc_text_free(&context.text);
        return NULL;
    }
    if (!emit_line(&context, "BRK")) {
        qsc_text_free(&context.text);
        return NULL;
    }
    return context.text.data;
}
