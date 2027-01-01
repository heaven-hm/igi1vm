/*
 * QVM -> QSC decompiler.
 *
 * Lifts a decoded .qvm image (see qsc_image.c and docs/vm-spec.md) back into
 * the QSC source the recovered QscGen_Compile accepts.  The bytecode is a
 * stack machine, so an expression stack rebuilt in address order gives the
 * expression tree: PUSH instructions are leaves, the binary and unary opcodes
 * of Qvm_OpBinary/Qvm_OpUnary combine the top of the stack, CALL consumes its
 * callee identifier and one inline argument block per target, and the BF/BRA
 * pairs Qvm_OpBranch drives become if/else and while statements.
 *
 * Output conventions (the text QscGen_Compile reads back unchanged):
 *   - binary and unary operands are parenthesised when they are themselves
 *     compound, so `a = (1 + (2 * 3));`
 *   - a call statement is `Callee(arg, arg)`; a nested call argument, or an
 *     argument past column 300, moves to its own indented line
 *   - control flow uses the block form the compiler recognises:
 *       if(test) { then } else { else }
 *       while(test) { body }
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"

#define QVM_NO_LIMIT 0xFFFFFFFFu
#define QSC_DEPTH_LIMIT 128
#define QSC_INSTRUCTION_BUDGET 2000000L
#define QSC_CALL_LINE_WIDTH 300

static void write_error(char *buffer, size_t size, const char *format, ...)
{
    if (buffer == NULL || size == 0)
        return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
}

/* ---- growable text ------------------------------------------------------ */

typedef struct qsc_output {
    char *data;
    size_t length;
    size_t capacity;
} qsc_output;

static int output_reserve(qsc_output *output, size_t extra)
{
    if (output->data != NULL && output->length + extra + 1 <= output->capacity)
        return 1;
    size_t capacity = output->capacity != 0 ? output->capacity : 128;
    while (capacity < output->length + extra + 1)
        capacity *= 2;
    char *grown = (char *)realloc(output->data, capacity);
    if (grown == NULL)
        return 0;
    output->data = grown;
    output->capacity = capacity;
    if (output->length == 0)
        output->data[0] = '\0';
    return 1;
}

static int output_append(qsc_output *output, const char *bytes, size_t length)
{
    if (!output_reserve(output, length))
        return 0;
    if (length > 0)
        memcpy(output->data + output->length, bytes, length);
    output->length += length;
    output->data[output->length] = '\0';
    return 1;
}

static int output_text(qsc_output *output, const char *text)
{
    return output_append(output, text, strlen(text));
}

static int output_indent(qsc_output *output, int tabs)
{
    for (int index = 0; index < tabs; index++)
        if (!output_text(output, "\t"))
            return 0;
    return 1;
}

static void output_free(qsc_output *output)
{
    free(output->data);
    output->data = NULL;
    output->length = 0;
    output->capacity = 0;
}

/* ---- expressions -------------------------------------------------------- */

typedef enum expression_kind {
    EXPR_ATOM,       /* number, string literal or identifier */
    EXPR_IDENTIFIER, /* bare identifier: the only valid CALL callee */
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_CALL
} expression_kind;

typedef struct expression {
    qsc_output text;
    expression_kind kind;
} expression;

typedef struct expression_stack {
    expression *items;
    size_t count;
    size_t capacity;
} expression_stack;

static void expression_free(expression *value)
{
    output_free(&value->text);
}

static void stack_free(expression_stack *stack)
{
    for (size_t index = 0; index < stack->count; index++)
        expression_free(&stack->items[index]);
    free(stack->items);
    stack->items = NULL;
    stack->count = 0;
    stack->capacity = 0;
}

static expression *stack_push(expression_stack *stack, expression_kind kind,
                              qsc_output text)
{
    if (stack->count == stack->capacity) {
        size_t capacity = stack->capacity != 0 ? stack->capacity * 2 : 16;
        expression *grown =
            (expression *)realloc(stack->items, capacity * sizeof(expression));
        if (grown == NULL) {
            output_free(&text);
            return NULL;
        }
        stack->items = grown;
        stack->capacity = capacity;
    }
    expression *slot = &stack->items[stack->count++];
    slot->kind = kind;
    slot->text = text;
    return slot;
}

static int stack_push_text(expression_stack *stack, expression_kind kind,
                           const char *text)
{
    qsc_output buffer;
    memset(&buffer, 0, sizeof buffer);
    if (!output_text(&buffer, text)) {
        output_free(&buffer);
        return 0;
    }
    return stack_push(stack, kind, buffer) != NULL;
}

static expression stack_pop(expression_stack *stack)
{
    expression value;
    if (stack->count == 0) {
        memset(&value, 0, sizeof value);
        return value;
    }
    value = stack->items[--stack->count];
    return value;
}

/* Append an operand.  A binary operand is always parenthesised; a unary one
 * keeps its bare form under a binary operator (`!a && b`) and is parenthesised
 * under another unary (`-(-a)`). */
static int output_operand(qsc_output *output, const expression *value,
                          int nested_in_unary)
{
    int compound = value->kind == EXPR_BINARY ||
                   (value->kind == EXPR_UNARY && nested_in_unary);
    if (compound && !output_text(output, "("))
        return 0;
    if (!output_append(output, value->text.data ? value->text.data : "",
                       value->text.length))
        return 0;
    if (compound && !output_text(output, ")"))
        return 0;
    return 1;
}

/* ---- lift context ------------------------------------------------------- */

typedef struct lift_context {
    const qvm_image *image;
    qsc_output *output;
    char *error;
    size_t error_size;
    int failed;
    long budget;
    int depth;
} lift_context;

static int fail(lift_context *context, const char *format, ...)
{
    if (!context->failed) {
        context->failed = 1;
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(context->error, context->error_size, format, arguments);
        va_end(arguments);
    }
    return 0;
}

/* ---- literal text ------------------------------------------------------- */

/* Shortest decimal that reads back as the same 32-bit float, always with a
 * '.' so the QSC lexer classifies the literal as a real. */
static void format_float(float value, char *buffer, size_t size)
{
    snprintf(buffer, size, "%.17g", (double)value);
    if (strchr(buffer, 'e') != NULL || strchr(buffer, 'E') != NULL)
        return;
    size_t length = strlen(buffer);
    if (strchr(buffer, '.') != NULL) {
        while (length > 0 && buffer[length - 1] == '0')
            buffer[--length] = '\0';
        if (length > 0 && buffer[length - 1] == '.')
            buffer[--length] = '\0';
    }
    if (strchr(buffer, '.') == NULL && length + 2 < size) {
        buffer[length] = '.';
        buffer[length + 1] = '0';
        buffer[length + 2] = '\0';
    }
}

static int append_escaped(qsc_output *output, const char *text)
{
    size_t length = strlen(text);
    for (size_t index = 0; index < length; index++) {
        char character = text[index];
        const char *escape = NULL;
        switch (character) {
        case '\\': escape = "\\\\"; break;
        case '\t': escape = "\\t"; break;
        case '\r': escape = "\\r"; break;
        case '\n': escape = "\\n"; break;
        case '"': escape = "\\\""; break;
        default: break;
        }
        if (escape != NULL) {
            if (!output_text(output, escape))
                return 0;
        } else if (!output_append(output, &character, 1)) {
            return 0;
        }
    }
    return 1;
}

static int append_string_literal(qsc_output *output, const char *value)
{
    return output_text(output, "\"") && append_escaped(output, value) &&
           output_text(output, "\"");
}

/* ---- operator tables ---------------------------------------------------- */

static const char *binary_operator(qvm_opcode opcode)
{
    switch (opcode) {
    case QVM_OP_ADD: return "+";
    case QVM_OP_SUB: return "-";
    case QVM_OP_MUL: return "*";
    case QVM_OP_DIV: return "/";
    case QVM_OP_SHL: return "<<";
    case QVM_OP_SHR: return ">>";
    case QVM_OP_AND: return "&";
    case QVM_OP_OR: return "|";
    case QVM_OP_XOR: return "^";
    case QVM_OP_LAND: return "&&";
    case QVM_OP_LOR: return "||";
    case QVM_OP_EQ: return "==";
    case QVM_OP_NE: return "!=";
    case QVM_OP_LT: return "<";
    case QVM_OP_LE: return "<=";
    case QVM_OP_GT: return ">";
    case QVM_OP_GE: return ">=";
    case QVM_OP_ASSIGN: return "=";
    default: return NULL;
    }
}

static const char *unary_operator(qvm_opcode opcode)
{
    switch (opcode) {
    case QVM_OP_PLUS: return "+";
    case QVM_OP_MINUS: return "-";
    case QVM_OP_INV: return "~";
    case QVM_OP_NOT: return "!";
    default: return NULL;
    }
}

/* ---- statement emission ------------------------------------------------- */

/* Write the pending expressions as statements and clear the stack. */
static int flush_statements(lift_context *context, expression_stack *pending,
                            int tabs)
{
    for (size_t index = 0; index < pending->count; index++) {
        const expression *statement = &pending->items[index];
        if (!output_indent(context->output, tabs) ||
            !output_append(context->output,
                           statement->text.data ? statement->text.data : "",
                           statement->text.length) ||
            !output_text(context->output, ";\n"))
            return fail(context, "Out of memory writing QSC source");
    }
    stack_free(pending);
    return 1;
}

static int lift_range(lift_context *context, uint32_t *address, uint32_t limit,
                      int tabs, expression_stack *pending);

/* Lift one statement block at `tabs`, writing its statements to the output. */
static int lift_block(lift_context *context, uint32_t *address, uint32_t limit,
                      int tabs)
{
    expression_stack pending;
    memset(&pending, 0, sizeof pending);
    if (!lift_range(context, address, limit, tabs, &pending)) {
        stack_free(&pending);
        return 0;
    }
    return flush_statements(context, &pending, tabs);
}

/* Lift one CALL argument block and return its single expression. */
static int lift_argument(lift_context *context, uint32_t address,
                         uint32_t region_end, uint32_t tabs, expression *out)
{
    expression_stack pending;
    memset(&pending, 0, sizeof pending);
    uint32_t cursor = address;
    if (!lift_range(context, &cursor, QVM_NO_LIMIT, tabs, &pending)) {
        stack_free(&pending);
        return 0;
    }
    uint32_t terminator_index;
    int has_terminator =
        qvm_find_instruction(context->image, cursor, &terminator_index);
    if (pending.count != 1 || !has_terminator || cursor >= region_end ||
        (context->image->instructions[terminator_index].opcode != QVM_OP_BRK &&
         context->image->instructions[terminator_index].opcode != QVM_OP_RET)) {
        stack_free(&pending);
        return fail(context,
                    "CALL argument must be one expression ending with BRK or RET");
    }
    *out = pending.items[0];
    pending.items[0].text.data = NULL;
    stack_free(&pending);
    return 1;
}

/* ---- call rendering ----------------------------------------------------- */

static int render_call(lift_context *context, const expression *callee,
                       expression *arguments, size_t argument_count, int tabs,
                       qsc_output *out)
{
    size_t line_length = callee->text.length;
    if (!output_append(out, callee->text.data, callee->text.length) ||
        !output_text(out, "("))
        return fail(context, "Out of memory writing QSC source");
    for (size_t index = 0; index < argument_count; index++) {
        const expression *argument = &arguments[index];
        int nested = argument->kind == EXPR_CALL;
        int wrapped = !nested && line_length + argument->text.length > QSC_CALL_LINE_WIDTH;
        if (index > 0 && !output_text(out, ", "))
            return fail(context, "Out of memory writing QSC source");
        if (nested || wrapped) {
            if (!output_text(out, "\n") || !output_indent(out, tabs + 1) ||
                !output_append(out, argument->text.data, argument->text.length))
                return fail(context, "Out of memory writing QSC source");
            line_length = argument->text.length + 2;
        } else {
            if (!output_append(out, argument->text.data, argument->text.length))
                return fail(context, "Out of memory writing QSC source");
            line_length += argument->text.length + 2;
        }
    }
    if (!output_text(out, ")"))
        return fail(context, "Out of memory writing QSC source");
    return 1;
}

/* ---- the lift ----------------------------------------------------------- */

static int lift_value(lift_context *context, const qvm_instruction *instruction,
                      expression_stack *pending)
{
    const qvm_image *image = context->image;
    switch (instruction->opcode) {
    case QVM_OP_PUSH:
    case QVM_OP_PUSHB:
    case QVM_OP_PUSHW: {
        uint32_t value = instruction->operand;
        if (instruction->opcode == QVM_OP_PUSHB)
            value = (uint32_t)(int32_t)(int8_t)(value & 0xFFu);
        if (instruction->opcode == QVM_OP_PUSHW)
            value = (uint32_t)(int32_t)(int16_t)(value & 0xFFFFu);
        char text[32];
        snprintf(text, sizeof text, "%u", value);
        return stack_push_text(pending, EXPR_ATOM, text);
    }
    case QVM_OP_PUSHF: {
        char text[64];
        format_float(instruction->float_operand, text, sizeof text);
        return stack_push_text(pending, EXPR_ATOM, text);
    }
    case QVM_OP_PUSH0:
        return stack_push_text(pending, EXPR_ATOM, "0");
    case QVM_OP_PUSH1:
        return stack_push_text(pending, EXPR_ATOM, "1");
    case QVM_OP_PUSHM:
        return stack_push_text(pending, EXPR_ATOM, "4294967295");
    case QVM_OP_PUSHSI:
    case QVM_OP_PUSHSIB:
    case QVM_OP_PUSHSIW: {
        const char *value = instruction->operand < image->string_count
                                ? image->strings[instruction->operand]
                                : "";
        qsc_output text;
        memset(&text, 0, sizeof text);
        if (!append_string_literal(&text, value))
            return fail(context, "Out of memory writing QSC source");
        return stack_push(pending, EXPR_ATOM, text) != NULL;
    }
    case QVM_OP_PUSHII:
    case QVM_OP_PUSHIIB:
    case QVM_OP_PUSHIIW: {
        const char *name = instruction->operand < image->identifier_count
                               ? image->identifiers[instruction->operand]
                               : "id_unknown";
        return stack_push_text(pending, EXPR_IDENTIFIER, name);
    }
    default:
        return fail(context, "Unsupported opcode: %s",
                    qvm_opcode_name(instruction->opcode));
    }
}

static int lift_expression_operator(lift_context *context,
                                    const qvm_instruction *instruction,
                                    expression_stack *pending)
{
    const char *operand = unary_operator(instruction->opcode);
    if (operand != NULL) {
        if (pending->count == 0)
            return fail(context, "unary expression lacks argument");
        expression argument = stack_pop(pending);
        qsc_output text;
        memset(&text, 0, sizeof text);
        if (!output_text(&text, operand) ||
            !output_operand(&text, &argument, 1) ||
            stack_push(pending, EXPR_UNARY, text) == NULL) {
            expression_free(&argument);
            output_free(&text);
            return fail(context, "Out of memory writing QSC source");
        }
        expression_free(&argument);
        return 1;
    }
    operand = binary_operator(instruction->opcode);
    if (pending->count < 2)
        return fail(context, "binary expression lacks arguments");
    expression right = stack_pop(pending);
    expression left = stack_pop(pending);
    qsc_output text;
    memset(&text, 0, sizeof text);
    int ok = output_operand(&text, &left, 0) && output_text(&text, " ") &&
             output_text(&text, operand) && output_text(&text, " ") &&
             output_operand(&text, &right, 0);
    expression_free(&left);
    expression_free(&right);
    if (!ok) {
        output_free(&text);
        return fail(context, "Out of memory writing QSC source");
    }
    if (stack_push(pending, EXPR_BINARY, text) == NULL)
        return fail(context, "Out of memory writing QSC source");
    return 1;
}

static int lift_call(lift_context *context, const qvm_instruction *instruction,
                     int tabs, expression_stack *pending)
{
    if (pending->count == 0)
        return fail(context, "call expression lacks callee");
    expression callee = stack_pop(pending);
    if (callee.kind != EXPR_IDENTIFIER) {
        expression_free(&callee);
        return fail(context, "CALL callee is not an identifier");
    }
    uint32_t skip_index;
    uint32_t skip_address = instruction->address + instruction->size;
    if (!qvm_find_instruction(context->image, skip_address, &skip_index) ||
        context->image->instructions[skip_index].opcode != QVM_OP_BRA) {
        expression_free(&callee);
        return fail(context,
                    "CALL must be followed by its argument skip BRA");
    }
    const qvm_instruction *skip = &context->image->instructions[skip_index];
    if ((int32_t)skip->operand < 0) {
        expression_free(&callee);
        return fail(context, "CALL argument skip BRA must jump forward");
    }
    uint32_t argument_end = skip->address + skip->size + (uint32_t)(int32_t)skip->operand;
    uint32_t argument_region = skip->address + skip->size;

    size_t argument_count = instruction->call_target_count;
    expression *arguments =
        argument_count != 0
            ? (expression *)calloc(argument_count, sizeof(expression))
            : NULL;
    if (argument_count != 0 && arguments == NULL) {
        expression_free(&callee);
        return fail(context, "Out of memory writing QSC source");
    }
    int ok = 1;
    for (size_t index = 0; index < argument_count && ok; index++) {
        uint32_t entry = instruction->call_targets[index];
        if (entry < argument_region || entry >= argument_end) {
            ok = fail(context,
                      "CALL argument entry is outside its inline argument region");
            break;
        }
        ok = lift_argument(context, entry, argument_end, tabs, &arguments[index]);
    }
    qsc_output text;
    memset(&text, 0, sizeof text);
    if (ok)
        ok = render_call(context, &callee, arguments, argument_count, tabs, &text);
    for (size_t index = 0; index < argument_count; index++)
        expression_free(&arguments[index]);
    free(arguments);
    expression_free(&callee);
    if (!ok) {
        output_free(&text);
        return 0;
    }
    if (stack_push(pending, EXPR_CALL, text) == NULL)
        return fail(context, "Out of memory writing QSC source");
    return 1;
}

/* Classify a BF: whether a BRA just before its target closes a loop or
 * separates the two arms of an if/else. */
static void classify_conditional(const qvm_image *image, uint32_t target,
                                 int *is_loop, int *has_else,
                                 uint32_t *guard_address, uint32_t *guard_size,
                                 int32_t *guard_operand)
{
    *is_loop = 0;
    *has_else = 0;
    *guard_address = 0;
    *guard_size = 0;
    *guard_operand = 0;
    if (target < 5)
        return;
    uint32_t index;
    if (!qvm_find_instruction(image, target - 5, &index))
        return;
    const qvm_instruction *guard = &image->instructions[index];
    if (guard->opcode != QVM_OP_BRA)
        return;
    *guard_address = guard->address;
    *guard_size = guard->size;
    *guard_operand = (int32_t)guard->operand;
    if (*guard_operand < 0)
        *is_loop = 1;
    else if (*guard_operand > 0)
        *has_else = 1;
}

static int lift_conditional(lift_context *context,
                            const qvm_instruction *instruction, int tabs,
                            expression_stack *pending, uint32_t *address)
{
    if (pending->count == 0)
        return fail(context, "conditional branch lacks test expression");
    expression test = stack_pop(pending);
    if (!flush_statements(context, pending, tabs)) {
        expression_free(&test);
        return 0;
    }
    uint32_t target =
        instruction->address + instruction->size + (uint32_t)(int32_t)instruction->operand;
    int is_loop, has_else;
    uint32_t guard_address, guard_size;
    int32_t guard_operand;
    classify_conditional(context->image, target, &is_loop, &has_else,
                         &guard_address, &guard_size, &guard_operand);

    uint32_t body_address = instruction->address + instruction->size;
    int ok;
    if (is_loop) {
        ok = output_indent(context->output, tabs) &&
             output_text(context->output, "while(") &&
             output_append(context->output, test.text.data, test.text.length) &&
             output_text(context->output, ")\n") &&
             output_indent(context->output, tabs) &&
             output_text(context->output, "{\n");
        if (ok)
            ok = lift_block(context, &body_address, QVM_NO_LIMIT, tabs + 1);
        if (ok)
            ok = output_indent(context->output, tabs) &&
                 output_text(context->output, "}\n");
        if (!ok)
            fail(context, "Out of memory writing QSC source");
        *address = target;
        expression_free(&test);
        return ok;
    }

    ok = output_indent(context->output, tabs) &&
         output_text(context->output, "if(") &&
         output_append(context->output, test.text.data, test.text.length) &&
         output_text(context->output, ")\n") &&
         output_indent(context->output, tabs) &&
         output_text(context->output, "{\n");
    if (ok)
        ok = lift_block(context, &body_address, target, tabs + 1);
    if (ok)
        ok = output_indent(context->output, tabs) &&
             output_text(context->output, "}\n");
    if (!ok) {
        fail(context, "Out of memory writing QSC source");
        expression_free(&test);
        return 0;
    }
    *address = target;
    if (has_else) {
        uint32_t until = guard_address + guard_size + (uint32_t)guard_operand;
        uint32_t else_address = target;
        ok = output_indent(context->output, tabs) &&
             output_text(context->output, "else\n") &&
             output_indent(context->output, tabs) &&
             output_text(context->output, "{\n");
        if (ok)
            ok = lift_block(context, &else_address, until, tabs + 1);
        if (ok)
            ok = output_indent(context->output, tabs) &&
                 output_text(context->output, "}\n");
        if (!ok) {
            fail(context, "Out of memory writing QSC source");
            expression_free(&test);
            return 0;
        }
        *address = until;
    }
    expression_free(&test);
    return 1;
}

static int lift_range(lift_context *context, uint32_t *address, uint32_t limit,
                      int tabs, expression_stack *pending)
{
    context->depth++;
    if (context->depth > QSC_DEPTH_LIMIT) {
        context->depth--;
        return fail(context, "QVM control-flow nesting exceeds %d",
                    QSC_DEPTH_LIMIT);
    }
    int ok = 1;
    for (;;) {
        if (context->budget-- <= 0) {
            ok = fail(context, "Cyclic or excessive QVM control flow");
            break;
        }
        uint32_t index;
        if (!qvm_find_instruction(context->image, *address, &index))
            break;
        const qvm_instruction *instruction = &context->image->instructions[index];
        if (limit != QVM_NO_LIMIT && instruction->address == limit)
            break;
        if (instruction->opcode == QVM_OP_BRK ||
            instruction->opcode == QVM_OP_BRA ||
            instruction->opcode == QVM_OP_RET)
            break;
        if (instruction->opcode == QVM_OP_NOP ||
            instruction->opcode == QVM_OP_POP) {
            *address = instruction->address + instruction->size;
            continue;
        }
        if (instruction->opcode == QVM_OP_CALL) {
            ok = lift_call(context, instruction, tabs, pending);
            if (!ok)
                break;
            uint32_t skip_address = instruction->address + instruction->size;
            uint32_t skip_index;
            if (qvm_find_instruction(context->image, skip_address, &skip_index)) {
                const qvm_instruction *skip =
                    &context->image->instructions[skip_index];
                *address = skip->address + skip->size + (uint32_t)(int32_t)skip->operand;
            } else {
                *address = skip_address;
            }
            continue;
        }
        if (instruction->opcode == QVM_OP_BF) {
            ok = lift_conditional(context, instruction, tabs, pending, address);
            if (!ok)
                break;
            continue;
        }
        if (unary_operator(instruction->opcode) != NULL ||
            binary_operator(instruction->opcode) != NULL) {
            if (!lift_expression_operator(context, instruction, pending)) {
                ok = 0;
                break;
            }
            *address = instruction->address + instruction->size;
            continue;
        }
        if (!lift_value(context, instruction, pending)) {
            ok = 0;
            break;
        }
        *address = instruction->address + instruction->size;
    }
    context->depth--;
    return ok;
}

char *qvm_decompile_qsc(const qvm_image *image, char *error, size_t error_size)
{
    if (image == NULL) {
        write_error(error, error_size, "no QVM image to decompile");
        return NULL;
    }
    qsc_output text;
    memset(&text, 0, sizeof text);
    if (image->instruction_count == 0) {
        text.data = (char *)malloc(1);
        if (text.data != NULL)
            text.data[0] = '\0';
        return text.data;
    }

    lift_context context;
    memset(&context, 0, sizeof context);
    context.image = image;
    context.output = &text;
    context.error = error;
    context.error_size = error_size;
    context.budget = QSC_INSTRUCTION_BUDGET;

    expression_stack pending;
    memset(&pending, 0, sizeof pending);
    uint32_t address = 0;
    int ok = lift_range(&context, &address, QVM_NO_LIMIT, 0, &pending);
    if (ok)
        ok = flush_statements(&context, &pending, 0);
    if (!ok) {
        stack_free(&pending);
        output_free(&text);
        return NULL;
    }
    if (address < image->code_size) {
        uint32_t index;
        if (!qvm_find_instruction(image, address, &index) ||
            (image->instructions[index].opcode != QVM_OP_BRK &&
             image->instructions[index].opcode != QVM_OP_RET) ||
            address + image->instructions[index].size != image->code_size) {
            write_error(error, error_size,
                        "Unsupported trailing or unstructured QVM control flow");
            output_free(&text);
            return NULL;
        }
    }
    if (text.length > QSC_MAX_SOURCE_BYTES) {
        write_error(error, error_size, "Decompiled QSC exceeds 4 MiB");
        output_free(&text);
        return NULL;
    }
    if (text.data == NULL) {
        text.data = (char *)malloc(1);
        if (text.data != NULL)
            text.data[0] = '\0';
    }
    return text.data;
}
