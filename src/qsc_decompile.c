/*
 * QVM -> QSC decompiler.
 *
 * Reconstructs the script source form (Task_New(2001, "HumanSoldier", ...))
 * from a bytecode image by walking the instruction stream with an expression
 * stack: PUSH operands form leaves, unary and binary opcodes combine the top
 * of the stack, CALL consumes its identifier plus its inline argument
 * expressions, and BF/BRA pairs become while and if/else statements.
 *
 * The algorithms follow the web QSC/QVM editor's QVM decompiler, so a QVM
 * image produces the same QSC text on both tools.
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
#include "qsc_text.h"

static void write_error(char *buffer, size_t size, const char *format, ...)
{
    if (buffer == NULL || size == 0)
        return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
}

/* ---- arena for AST nodes ----------------------------------------------- */

typedef struct qsc_arena_chunk {
    struct qsc_arena_chunk *previous;
    size_t capacity;
    size_t used;
    unsigned char data[];
} qsc_arena_chunk;

typedef struct qsc_arena {
    qsc_arena_chunk *current;
} qsc_arena;

static void *arena_alloc(qsc_arena *arena, size_t size)
{
    size = (size + 7u) & ~(size_t)7u;
    if (size == 0)
        size = 8;
    if (arena->current == NULL ||
        arena->current->capacity - arena->current->used < size) {
        size_t capacity = size > 65536u ? size : 65536u;
        qsc_arena_chunk *chunk =
            (qsc_arena_chunk *)malloc(sizeof(qsc_arena_chunk) + capacity);
        if (chunk == NULL)
            return NULL;
        chunk->previous = arena->current;
        chunk->capacity = capacity;
        chunk->used = 0;
        arena->current = chunk;
    }
    void *result = arena->current->data + arena->current->used;
    arena->current->used += size;
    memset(result, 0, size);
    return result;
}

static void arena_free(qsc_arena *arena)
{
    qsc_arena_chunk *chunk = arena->current;
    while (chunk != NULL) {
        qsc_arena_chunk *previous = chunk->previous;
        free(chunk);
        chunk = previous;
    }
    arena->current = NULL;
}

static char *arena_copy(qsc_arena *arena, const char *text, size_t length)
{
    char *copy = (char *)arena_alloc(arena, length + 1);
    if (copy == NULL)
        return NULL;
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

/* ---- AST --------------------------------------------------------------- */

typedef enum qsc_ast_kind {
    QSC_AST_NUMBER,
    QSC_AST_CONST,
    QSC_AST_STRING,
    QSC_AST_IDENTIFIER,
    QSC_AST_UNARY,
    QSC_AST_BINARY,
    QSC_AST_CALL,
    QSC_AST_PARENTHESES,
    QSC_AST_WHILE,
    QSC_AST_IF
} qsc_ast_kind;

typedef struct qsc_ast qsc_ast;

typedef struct qsc_ast_link {
    qsc_ast *node;
    struct qsc_ast_link *previous;
    struct qsc_ast_link *next;
} qsc_ast_link;

typedef struct qsc_ast_list {
    qsc_ast_link *head;
    qsc_ast_link *tail;
    size_t count;
} qsc_ast_list;

struct qsc_ast {
    qsc_ast_kind kind;
    size_t depth;
    const char *text;
    qsc_ast *first;
    qsc_ast *second;
    qsc_ast *callee;
    qsc_ast_list body;
    qsc_ast_list other_body;
    qsc_ast_list arguments;
    int has_false_branch;
};

/* ---- walk context ------------------------------------------------------ */

typedef struct qsc_walk_context {
    const qvm_image *image;
    qsc_arena arena;
    size_t depth;
    size_t remaining;
    int failed;
    char error[256];
} qsc_walk_context;

static void walk_fail(qsc_walk_context *context, const char *message)
{
    if (!context->failed) {
        context->failed = 1;
        write_error(context->error, sizeof context->error, "%s", message);
    }
}

static int list_append(qsc_walk_context *context, qsc_ast_list *list,
                       qsc_ast *node)
{
    qsc_ast_link *link =
        (qsc_ast_link *)arena_alloc(&context->arena, sizeof(qsc_ast_link));
    if (link == NULL) {
        walk_fail(context, "Out of memory building the QSC expression tree");
        return 0;
    }
    link->node = node;
    link->previous = list->tail;
    link->next = NULL;
    if (list->tail != NULL)
        list->tail->next = link;
    else
        list->head = link;
    list->tail = link;
    list->count++;
    return 1;
}

static qsc_ast *list_pop_tail(qsc_ast_list *list)
{
    qsc_ast_link *link = list->tail;
    if (link == NULL)
        return NULL;
    qsc_ast *node = link->node;
    list->tail = link->previous;
    if (list->tail != NULL)
        list->tail->next = NULL;
    else
        list->head = NULL;
    list->count--;
    return node;
}

/* ---- literal formatting ------------------------------------------------ */

/* %.17g gives the shortest representation that parses back to the same
 * 32-bit float.  Fixed-notation values are trimmed of trailing zeros and
 * always carry a '.' so the QSC lexer classifies them as floats. */
static void format_float(float value, char *buffer, size_t size)
{
    snprintf(buffer, size, "%.17g", (double)value);
    if (strchr(buffer, 'e') == NULL && strchr(buffer, 'E') == NULL) {
        if (strchr(buffer, '.') != NULL) {
            size_t length = strlen(buffer);
            while (length > 0 && buffer[length - 1] == '0')
                buffer[--length] = '\0';
            if (length > 0 && buffer[length - 1] == '.')
                buffer[--length] = '\0';
        }
        if (strchr(buffer, '.') == NULL) {
            size_t length = strlen(buffer);
            if (length + 2 < size) {
                buffer[length] = '.';
                buffer[length + 1] = '0';
                buffer[length + 2] = '\0';
            }
        }
    }
}

/* Escape a QSC string value or identifier exactly like the web decompiler:
 * backslash, tab, carriage return, newline and quote become two-character
 * escapes. */
static char *escape_text(qsc_walk_context *context, const char *text,
                         size_t *length_out)
{
    size_t length = strlen(text);
    size_t escaped_length = 0;
    for (size_t index = 0; index < length; index++) {
        char character = text[index];
        escaped_length += (character == '\\' || character == '\t' ||
                           character == '\r' || character == '\n' ||
                           character == '"') ? 2u : 1u;
    }
    char *escaped = (char *)arena_alloc(&context->arena, escaped_length + 1);
    if (escaped == NULL) {
        walk_fail(context, "Out of memory building the QSC expression tree");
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
    if (length_out != NULL)
        *length_out = position;
    return escaped;
}

static qsc_ast *new_node(qsc_walk_context *context, qsc_ast_kind kind)
{
    qsc_ast *node = (qsc_ast *)arena_alloc(&context->arena, sizeof(qsc_ast));
    if (node == NULL) {
        walk_fail(context, "Out of memory building the QSC expression tree");
        return NULL;
    }
    node->kind = kind;
    node->depth = 1;
    return node;
}

static qsc_ast *new_literal(qsc_walk_context *context, qsc_ast_kind kind,
                            const char *text)
{
    qsc_ast *node = new_node(context, kind);
    if (node == NULL)
        return NULL;
    node->text = arena_copy(&context->arena, text, strlen(text));
    if (node->text == NULL) {
        walk_fail(context, "Out of memory building the QSC expression tree");
        return NULL;
    }
    return node;
}

static int check_depth(qsc_walk_context *context, size_t depth,
                       const char *message)
{
    if (depth > 128) {
        walk_fail(context, message);
        return 0;
    }
    return 1;
}

static int operator_text(qvm_opcode opcode, const char **text_out)
{
    switch (opcode) {
    case QVM_OP_PLUS: *text_out = "+"; return 1;
    case QVM_OP_MINUS: *text_out = "-"; return 1;
    case QVM_OP_INV: *text_out = "~"; return 1;
    case QVM_OP_NOT: *text_out = "!"; return 1;
    case QVM_OP_ADD: *text_out = "+"; return 1;
    case QVM_OP_SUB: *text_out = "-"; return 1;
    case QVM_OP_MUL: *text_out = "*"; return 1;
    case QVM_OP_DIV: *text_out = "/"; return 1;
    case QVM_OP_SHL: *text_out = "<<"; return 1;
    case QVM_OP_SHR: *text_out = ">>"; return 1;
    case QVM_OP_AND: *text_out = "&"; return 1;
    case QVM_OP_OR: *text_out = "|"; return 1;
    case QVM_OP_XOR: *text_out = "^"; return 1;
    case QVM_OP_LAND: *text_out = "&&"; return 1;
    case QVM_OP_LOR: *text_out = "||"; return 1;
    case QVM_OP_EQ: *text_out = "=="; return 1;
    case QVM_OP_NE: *text_out = "!="; return 1;
    case QVM_OP_LT: *text_out = "<"; return 1;
    case QVM_OP_LE: *text_out = "<="; return 1;
    case QVM_OP_GT: *text_out = ">"; return 1;
    case QVM_OP_GE: *text_out = ">="; return 1;
    case QVM_OP_ASSIGN: *text_out = "="; return 1;
    default: return 0;
    }
}

static int is_binary_opcode(qvm_opcode opcode)
{
    const char *text = NULL;
    return operator_text(opcode, &text);
}

static int is_unary_opcode(qvm_opcode opcode)
{
    return opcode == QVM_OP_PLUS || opcode == QVM_OP_MINUS ||
           opcode == QVM_OP_INV || opcode == QVM_OP_NOT;
}

/* ---- expression and statement walk ------------------------------------- */

static qsc_ast_list walk(qsc_walk_context *context, uint32_t *address,
                         uint32_t until)
{
    qsc_ast_list statements;
    memset(&statements, 0, sizeof statements);
    context->depth++;
    if (context->depth > 128) {
        walk_fail(context, "QVM control-flow nesting exceeds 128");
        context->depth--;
        return statements;
    }

    for (;;) {
        if (context->remaining == 0) {
            walk_fail(context, "Cyclic or excessive QVM control flow");
            break;
        }
        context->remaining--;
        uint32_t index;
        if (!qvm_find_instruction(context->image, *address, &index))
            break;
        const qvm_instruction *instruction = &context->image->instructions[index];
        if (until != 0xFFFFFFFFu && instruction->address == until)
            break;
        if (instruction->opcode == QVM_OP_BRK || instruction->opcode == QVM_OP_BRA ||
            instruction->opcode == QVM_OP_RET)
            break;

        if (instruction->opcode == QVM_OP_NOP || instruction->opcode == QVM_OP_POP) {
            *address = instruction->address + instruction->size;
        } else if (instruction->opcode == QVM_OP_PUSH ||
                   instruction->opcode == QVM_OP_PUSHB ||
                   instruction->opcode == QVM_OP_PUSHW ||
                   instruction->opcode == QVM_OP_PUSHF) {
            char value_text[64];
            if (instruction->opcode == QVM_OP_PUSHF) {
                format_float(instruction->float_operand, value_text, sizeof value_text);
            } else {
                uint32_t value = instruction->operand;
                if (instruction->opcode == QVM_OP_PUSHB)
                    value = (uint32_t)(int32_t)(int8_t)(value & 0xFFu);
                if (instruction->opcode == QVM_OP_PUSHW)
                    value = (uint32_t)(int32_t)(int16_t)(value & 0xFFFFu);
                snprintf(value_text, sizeof value_text, "%u", value);
            }
            qsc_ast *node = new_literal(context, QSC_AST_NUMBER, value_text);
            if (node == NULL || !list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (instruction->opcode == QVM_OP_PUSH0 ||
                   instruction->opcode == QVM_OP_PUSH1 ||
                   instruction->opcode == QVM_OP_PUSHM) {
            const char *constant = instruction->opcode == QVM_OP_PUSH0 ? "0" :
                                   instruction->opcode == QVM_OP_PUSH1 ? "1" :
                                   "4294967295";
            qsc_ast *node = new_literal(context, QSC_AST_CONST, constant);
            if (node == NULL || !list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (instruction->opcode == QVM_OP_PUSHSI ||
                   instruction->opcode == QVM_OP_PUSHSIB ||
                   instruction->opcode == QVM_OP_PUSHSIW) {
            char *value_text;
            if (instruction->operand < context->image->string_count) {
                size_t escaped_length = 0;
                char *escaped = escape_text(
                    context, context->image->strings[instruction->operand],
                    &escaped_length);
                if (escaped == NULL) {
                    break;
                }
                value_text = (char *)arena_alloc(&context->arena, escaped_length + 3);
                if (value_text == NULL) {
                    walk_fail(context, "Out of memory building the QSC expression tree");
                    break;
                }
                value_text[0] = '"';
                memcpy(value_text + 1, escaped, escaped_length);
                value_text[escaped_length + 1] = '"';
                value_text[escaped_length + 2] = '\0';
            } else {
                value_text = (char *)arena_alloc(&context->arena, 3);
                if (value_text == NULL) {
                    walk_fail(context, "Out of memory building the QSC expression tree");
                    break;
                }
                memcpy(value_text, "\"\"", 3);
            }
            qsc_ast *node = new_node(context, QSC_AST_STRING);
            if (node == NULL)
                break;
            node->text = value_text;
            if (!list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (instruction->opcode == QVM_OP_PUSHII ||
                   instruction->opcode == QVM_OP_PUSHIIB ||
                   instruction->opcode == QVM_OP_PUSHIIW) {
            char *value_text;
            if (instruction->operand < context->image->identifier_count) {
                value_text = escape_text(
                    context, context->image->identifiers[instruction->operand], NULL);
                if (value_text == NULL)
                    break;
            } else {
                value_text = (char *)arena_alloc(&context->arena, sizeof "id_unknown");
                if (value_text == NULL) {
                    walk_fail(context, "Out of memory building the QSC expression tree");
                    break;
                }
                memcpy(value_text, "id_unknown", sizeof "id_unknown");
            }
            qsc_ast *node = new_node(context, QSC_AST_IDENTIFIER);
            if (node == NULL)
                break;
            node->text = value_text;
            if (!list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (is_unary_opcode(instruction->opcode)) {
            const char *op_text = NULL;
            operator_text(instruction->opcode, &op_text);
            if (statements.count == 0) {
                walk_fail(context, "unary expression lacks argument");
                break;
            }
            qsc_ast *argument = list_pop_tail(&statements);
            if (argument->kind == QSC_AST_UNARY || argument->kind == QSC_AST_BINARY) {
                qsc_ast *parentheses = new_node(context, QSC_AST_PARENTHESES);
                if (parentheses == NULL)
                    break;
                parentheses->first = argument;
                parentheses->depth = argument->depth + 1;
                if (!check_depth(context, parentheses->depth,
                                 "QVM expression nesting exceeds 128"))
                    break;
                argument = parentheses;
            }
            qsc_ast *node = new_node(context, QSC_AST_UNARY);
            if (node == NULL)
                break;
            node->text = op_text;
            node->first = argument;
            node->depth = argument->depth + 1;
            if (!check_depth(context, node->depth,
                             "QVM expression nesting exceeds 128"))
                break;
            if (!list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (is_binary_opcode(instruction->opcode)) {
            const char *op_text = NULL;
            operator_text(instruction->opcode, &op_text);
            if (statements.count < 2) {
                walk_fail(context, "binary expression lacks arguments");
                break;
            }
            qsc_ast *right = list_pop_tail(&statements);
            qsc_ast *left = list_pop_tail(&statements);
            if (right->kind == QSC_AST_BINARY) {
                qsc_ast *parentheses = new_node(context, QSC_AST_PARENTHESES);
                if (parentheses == NULL)
                    break;
                parentheses->first = right;
                parentheses->depth = right->depth + 1;
                if (!check_depth(context, parentheses->depth,
                                 "QVM expression nesting exceeds 128"))
                    break;
                right = parentheses;
            }
            if (left->kind == QSC_AST_BINARY) {
                qsc_ast *parentheses = new_node(context, QSC_AST_PARENTHESES);
                if (parentheses == NULL)
                    break;
                parentheses->first = left;
                parentheses->depth = left->depth + 1;
                if (!check_depth(context, parentheses->depth,
                                 "QVM expression nesting exceeds 128"))
                    break;
                left = parentheses;
            }
            qsc_ast *node = new_node(context, QSC_AST_BINARY);
            if (node == NULL)
                break;
            node->text = op_text;
            node->first = left;
            node->second = right;
            node->depth = (left->depth > right->depth ? left->depth : right->depth) + 1;
            if (!check_depth(context, node->depth,
                             "QVM expression nesting exceeds 128"))
                break;
            if (!list_append(context, &statements, node))
                break;
            *address = instruction->address + instruction->size;
        } else if (instruction->opcode == QVM_OP_CALL) {
            if (statements.count == 0) {
                walk_fail(context, "call expression lacks callee");
                break;
            }
            qsc_ast *callee = list_pop_tail(&statements);
            if (callee->kind != QSC_AST_IDENTIFIER) {
                walk_fail(context, "CALL callee is not an identifier");
                break;
            }
            uint32_t skip_index;
            if (!qvm_find_instruction(context->image,
                                      instruction->address + instruction->size,
                                      &skip_index) ||
                context->image->instructions[skip_index].opcode != QVM_OP_BRA) {
                walk_fail(context, "CALL must be followed by its argument skip BRA");
                break;
            }
            const qvm_instruction *skip = &context->image->instructions[skip_index];
            int64_t after_arguments =
                (int64_t)skip->address + skip->size + (int32_t)skip->operand;
            if ((int32_t)skip->operand < 0) {
                walk_fail(context, "CALL argument skip BRA must jump forward");
                break;
            }
            qsc_ast *call = new_node(context, QSC_AST_CALL);
            if (call == NULL)
                break;
            call->callee = callee;
            int call_ok = 1;
            for (uint32_t target_index = 0;
                 target_index < instruction->call_target_count; target_index++) {
                int32_t jump = instruction->call_targets[target_index];
                if (jump < (int64_t)skip->address + skip->size ||
                    jump >= after_arguments) {
                    walk_fail(context, "CALL argument entry is outside its inline argument region");
                    call_ok = 0;
                    break;
                }
                uint32_t argument_address = (uint32_t)jump;
                qsc_ast_list arguments = walk(context, &argument_address, 0xFFFFFFFFu);
                if (context->failed) {
                    call_ok = 0;
                    break;
                }
                uint32_t terminator_index = 0;
                int has_terminator = qvm_find_instruction(
                    context->image, argument_address, &terminator_index);
                if (arguments.count != 1 || !has_terminator ||
                    argument_address >= after_arguments ||
                    (context->image->instructions[terminator_index].opcode != QVM_OP_BRK &&
                     context->image->instructions[terminator_index].opcode != QVM_OP_RET)) {
                    walk_fail(context, "CALL argument must be one expression ending with BRK or RET");
                    call_ok = 0;
                    break;
                }
                if (!list_append(context, &call->arguments, arguments.head->node)) {
                    call_ok = 0;
                    break;
                }
            }
            if (!call_ok)
                break;
            if (call->depth < 129) {
                size_t depth = 1;
                for (qsc_ast_link *link = call->arguments.head;
                     link != NULL; link = link->next) {
                    if (link->node->depth + 1 > depth)
                        depth = link->node->depth + 1;
                }
                call->depth = depth;
            }
            if (!check_depth(context, call->depth,
                             "QVM expression nesting exceeds 128"))
                break;
            if (!list_append(context, &statements, call))
                break;
            uint32_t ex_address = instruction->address + instruction->size;
            uint32_t ex_index;
            if (qvm_find_instruction(context->image, ex_address, &ex_index)) {
                const qvm_instruction *ex = &context->image->instructions[ex_index];
                *address = ex->address + ex->size + (uint32_t)(int32_t)ex->operand;
            } else {
                *address = ex_address;
            }
        } else if (instruction->opcode == QVM_OP_BF) {
            if (statements.count == 0) {
                walk_fail(context, "conditional branch lacks test expression");
                break;
            }
            qsc_ast *test = list_pop_tail(&statements);
            int is_while = 0;
            int is_if_else = 0;
            int32_t ex_data = 0;
            uint32_t ex_address = 0;
            uint32_t ex_size = 0;
            uint32_t target_address =
                instruction->address + instruction->size +
                (uint32_t)(int32_t)instruction->operand;
            if (target_address >= 5) {
                uint32_t previous_index;
                if (qvm_find_instruction(context->image, target_address - 5,
                                         &previous_index)) {
                    const qvm_instruction *ex =
                        &context->image->instructions[previous_index];
                    if (ex->opcode == QVM_OP_BRA) {
                        ex_data = (int32_t)ex->operand;
                        ex_address = ex->address;
                        ex_size = ex->size;
                        if (ex_data < 0)
                            is_while = 1;
                        else if (ex_data > 0)
                            is_if_else = 1;
                    }
                }
            }
            if (is_while) {
                uint32_t body_address = instruction->address + instruction->size;
                qsc_ast_list body = walk(context, &body_address, 0xFFFFFFFFu);
                if (context->failed)
                    break;
                qsc_ast *node = new_node(context, QSC_AST_WHILE);
                if (node == NULL)
                    break;
                node->first = test;
                node->body = body;
                if (!list_append(context, &statements, node))
                    break;
                *address = target_address;
            } else {
                uint32_t true_address = instruction->address + instruction->size;
                qsc_ast_list true_branch = walk(context, &true_address, 0xFFFFFFFFu);
                if (context->failed)
                    break;
                *address = target_address;
                if (is_if_else) {
                    uint32_t false_address = target_address;
                    uint32_t until_address =
                        ex_address + ex_size + (uint32_t)ex_data;
                    qsc_ast_list false_branch =
                        walk(context, &false_address, until_address);
                    if (context->failed)
                        break;
                    qsc_ast *node = new_node(context, QSC_AST_IF);
                    if (node == NULL)
                        break;
                    node->first = test;
                    node->body = true_branch;
                    node->other_body = false_branch;
                    node->has_false_branch = 1;
                    if (!list_append(context, &statements, node))
                        break;
                    *address = until_address;
                } else {
                    qsc_ast *node = new_node(context, QSC_AST_IF);
                    if (node == NULL)
                        break;
                    node->first = test;
                    node->body = true_branch;
                    if (!list_append(context, &statements, node))
                        break;
                }
            }
        } else {
            char message[96];
            snprintf(message, sizeof message, "Unsupported opcode: %s",
                     qvm_opcode_name(instruction->opcode));
            walk_fail(context, message);
            break;
        }
    }

    context->depth--;
    return statements;
}

/* ---- source rendering -------------------------------------------------- */

typedef struct qsc_render_context {
    char *error;
    size_t error_size;
    int failed;
} qsc_render_context;

static int render_out_of_memory(qsc_render_context *context)
{
    if (!context->failed) {
        context->failed = 1;
        write_error(context->error, context->error_size,
                    "Out of memory writing QSC source");
    }
    return 0;
}

static int render_node(qsc_render_context *context, qsc_text *out,
                       const qsc_ast *node, int tabs);

static int render_call(qsc_render_context *context, qsc_text *out,
                       const qsc_ast *node, int tabs)
{
    qsc_text callee;
    memset(&callee, 0, sizeof callee);
    if (!render_node(context, &callee, node->callee, tabs)) {
        qsc_text_free(&callee);
        return 0;
    }
    size_t line_length = callee.length;
    qsc_text joined;
    memset(&joined, 0, sizeof joined);
    size_t argument_index = 0;
    for (qsc_ast_link *link = node->arguments.head; link != NULL;
         link = link->next, argument_index++) {
        qsc_ast *argument = link->node;
        qsc_text rendered;
        memset(&rendered, 0, sizeof rendered);
        if (!render_node(context, &rendered, argument, tabs + 1)) {
            qsc_text_free(&rendered);
            qsc_text_free(&joined);
            qsc_text_free(&callee);
            return 0;
        }
        qsc_text piece;
        memset(&piece, 0, sizeof piece);
        int piece_ok = 1;
        if (argument->kind == QSC_AST_CALL) {
            piece_ok = qsc_text_append(&piece, "\n", 1) &&
                       qsc_text_append_tabs(&piece, tabs + 1) &&
                       qsc_text_append(&piece, rendered.data, rendered.length);
            line_length = piece.length + 2;
        } else if (line_length + rendered.length > 300) {
            piece_ok = qsc_text_append(&piece, "\n", 1) &&
                       qsc_text_append(&piece, rendered.data, rendered.length);
            line_length = piece.length + 2;
        } else {
            piece_ok = qsc_text_append(&piece, rendered.data, rendered.length);
            line_length += rendered.length + 2;
        }
        qsc_text_free(&rendered);
        if (!piece_ok) {
            qsc_text_free(&piece);
            qsc_text_free(&joined);
            qsc_text_free(&callee);
            return render_out_of_memory(context);
        }
        if (argument_index > 0)
            piece_ok = qsc_text_append(&joined, ", ", 2);
        if (piece_ok)
            piece_ok = qsc_text_append(&joined, piece.data, piece.length);
        qsc_text_free(&piece);
        if (!piece_ok) {
            qsc_text_free(&joined);
            qsc_text_free(&callee);
            return render_out_of_memory(context);
        }
    }
    int ok = qsc_text_append(out, callee.data, callee.length) &&
             qsc_text_append(out, "(", 1) &&
             qsc_text_append(out, joined.data ? joined.data : "", joined.length) &&
             qsc_text_append(out, ")", 1);
    qsc_text_free(&callee);
    qsc_text_free(&joined);
    if (!ok)
        return render_out_of_memory(context);
    return 1;
}

static int render_node(qsc_render_context *context, qsc_text *out,
                       const qsc_ast *node, int tabs)
{
    switch (node->kind) {
    case QSC_AST_NUMBER:
    case QSC_AST_CONST:
    case QSC_AST_STRING:
    case QSC_AST_IDENTIFIER:
        if (!qsc_text_append_string(out, node->text))
            return render_out_of_memory(context);
        return 1;
    case QSC_AST_UNARY:
        if (!qsc_text_append_string(out, node->text) ||
            !render_node(context, out, node->first, tabs))
            return render_out_of_memory(context);
        return 1;
    case QSC_AST_BINARY:
        if (!render_node(context, out, node->first, tabs) ||
            !qsc_text_append(out, " ", 1) ||
            !qsc_text_append_string(out, node->text) ||
            !qsc_text_append(out, " ", 1) ||
            !render_node(context, out, node->second, tabs))
            return render_out_of_memory(context);
        return 1;
    case QSC_AST_PARENTHESES:
        if (!qsc_text_append(out, "(", 1) ||
            !render_node(context, out, node->first, tabs) ||
            !qsc_text_append(out, ")", 1))
            return render_out_of_memory(context);
        return 1;
    case QSC_AST_CALL:
        return render_call(context, out, node, tabs);
    case QSC_AST_WHILE: {
        if (!qsc_text_append_tabs(out, tabs) ||
            !qsc_text_append_string(out, "while(") ||
            !render_node(context, out, node->first, tabs + 1) ||
            !qsc_text_append_string(out, ")\n") ||
            !qsc_text_append_tabs(out, tabs) ||
            !qsc_text_append_string(out, "{\n"))
            return render_out_of_memory(context);
        for (qsc_ast_link *link = node->body.head; link != NULL; link = link->next) {
            qsc_ast *statement = link->node;
            if (statement->kind == QSC_AST_IF || statement->kind == QSC_AST_WHILE) {
                if (!render_node(context, out, statement, tabs + 1) ||
                    !qsc_text_append(out, "\n", 1))
                    return render_out_of_memory(context);
            } else {
                if (!qsc_text_append_tabs(out, tabs + 1) ||
                    !render_node(context, out, statement, tabs + 1) ||
                    !qsc_text_append_string(out, ";\n"))
                    return render_out_of_memory(context);
            }
        }
        if (!qsc_text_append_tabs(out, tabs) || !qsc_text_append_string(out, "}\n"))
            return render_out_of_memory(context);
        return 1;
    }
    case QSC_AST_IF: {
        if (!qsc_text_append_tabs(out, tabs) ||
            !qsc_text_append_string(out, "if(") ||
            !render_node(context, out, node->first, tabs + 1) ||
            !qsc_text_append_string(out, ")\n") ||
            !qsc_text_append_tabs(out, tabs) ||
            !qsc_text_append_string(out, "{\n"))
            return render_out_of_memory(context);
        for (qsc_ast_link *link = node->body.head; link != NULL; link = link->next) {
            qsc_ast *statement = link->node;
            if (statement->kind == QSC_AST_IF || statement->kind == QSC_AST_WHILE) {
                if (!render_node(context, out, statement, tabs + 1))
                    return render_out_of_memory(context);
            } else {
                if (!qsc_text_append_tabs(out, tabs + 1) ||
                    !render_node(context, out, statement, tabs + 1) ||
                    !qsc_text_append_string(out, ";\n"))
                    return render_out_of_memory(context);
            }
        }
        if (!qsc_text_append_tabs(out, tabs) || !qsc_text_append_string(out, "}\n"))
            return render_out_of_memory(context);
        if (node->has_false_branch) {
            if (!qsc_text_append_tabs(out, tabs) ||
                !qsc_text_append_string(out, "else\n") ||
                !qsc_text_append_tabs(out, tabs) ||
                !qsc_text_append_string(out, "{\n"))
                return render_out_of_memory(context);
            for (qsc_ast_link *link = node->other_body.head; link != NULL;
                 link = link->next) {
                qsc_ast *statement = link->node;
                if (statement->kind == QSC_AST_IF ||
                    statement->kind == QSC_AST_WHILE) {
                    if (!render_node(context, out, statement, tabs + 1) ||
                        !qsc_text_append(out, "\n", 1))
                        return render_out_of_memory(context);
                } else {
                    if (!qsc_text_append_tabs(out, tabs + 1) ||
                        !render_node(context, out, statement, tabs + 1) ||
                        !qsc_text_append_string(out, ";\n"))
                        return render_out_of_memory(context);
                }
            }
            if (!qsc_text_append_tabs(out, tabs) || !qsc_text_append_string(out, "}\n"))
                return render_out_of_memory(context);
        }
        return 1;
    }
    }
    return 0;
}

char *qvm_decompile_qsc(const qvm_image *image, char *error, size_t error_size)
{
    if (image == NULL) {
        write_error(error, error_size, "no QVM image to decompile");
        return NULL;
    }
    if (image->instruction_count == 0) {
        char *empty = (char *)malloc(1);
        if (empty != NULL)
            empty[0] = '\0';
        return empty;
    }

    qsc_walk_context context;
    memset(&context, 0, sizeof context);
    context.image = image;
    context.remaining = 2000000;

    uint32_t address = 0;
    qsc_ast_list tree = walk(&context, &address, 0xFFFFFFFFu);
    if (context.failed) {
        write_error(error, error_size, "%s", context.error);
        arena_free(&context.arena);
        return NULL;
    }
    if (address < image->code_size) {
        uint32_t end_index;
        if (!qvm_find_instruction(image, address, &end_index) ||
            (image->instructions[end_index].opcode != QVM_OP_BRK &&
             image->instructions[end_index].opcode != QVM_OP_RET) ||
            address + image->instructions[end_index].size != image->code_size) {
            write_error(error, error_size,
                        "Unsupported trailing or unstructured QVM control flow");
            arena_free(&context.arena);
            return NULL;
        }
    }

    qsc_render_context render;
    render.error = error;
    render.error_size = error_size;
    render.failed = 0;
    qsc_text text;
    memset(&text, 0, sizeof text);
    for (qsc_ast_link *link = tree.head; link != NULL; link = link->next) {
        if (!render_node(&render, &text, link->node, 0)) {
            if (!render.failed)
                write_error(error, error_size, "Unable to render QSC expression");
            qsc_text_free(&text);
            arena_free(&context.arena);
            return NULL;
        }
        if (link->node->kind != QSC_AST_IF && link->node->kind != QSC_AST_WHILE) {
            if (!qsc_text_append_string(&text, ";\n")) {
                render_out_of_memory(&render);
                qsc_text_free(&text);
                arena_free(&context.arena);
                return NULL;
            }
        }
        if (text.length > QSC_MAX_SOURCE_BYTES) {
            write_error(error, error_size, "Decompiled QSC exceeds 4 MiB");
            qsc_text_free(&text);
            arena_free(&context.arena);
            return NULL;
        }
    }
    arena_free(&context.arena);
    if (text.data == NULL) {
        text.data = (char *)malloc(1);
        if (text.data != NULL)
            text.data[0] = '\0';
    }
    return text.data;
}
