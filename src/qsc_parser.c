/*
 * QSC source parser — see qsc_parser.h.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qsc_parser.h"


#define QSC_MAX_CALLS 4096u
#define QSC_MAX_ARGS 65536u

typedef struct operator_info {
    int binding_power;
    int right_associative;
} operator_info;

typedef struct qsc_parser {
    const qsc_token_list *tokens;
    size_t position;
    size_t nesting;
    uint32_t call_count;
    uint32_t arg_count;
    int failed;
    char error[256];
} qsc_parser;

static void parser_die(qsc_parser *parser, const qsc_token *token,
                       const char *message)
{
    if (parser->failed)
        return;
    parser->failed = 1;
    if (token->lexeme != NULL)
        snprintf(parser->error, sizeof parser->error,
                 "parse error at %u:%u: %s (got %s '%s')", token->line,
                 token->column, message, qsc_token_kind_name(token->kind),
                 token->lexeme);
    else
        snprintf(parser->error, sizeof parser->error,
                 "parse error at %u:%u: %s (got %s)", token->line,
                 token->column, message, qsc_token_kind_name(token->kind));
}

static const qsc_token *parser_peek(const qsc_parser *parser, size_t offset)
{
    size_t index = parser->position + offset;
    if (index < parser->tokens->count)
        return &parser->tokens->items[index];
    return &parser->tokens->items[parser->tokens->count - 1];
}

static const qsc_token *parser_advance(qsc_parser *parser)
{
    return &parser->tokens->items[parser->position++];
}

static int parser_at_end(const qsc_parser *parser)
{
    return parser_peek(parser, 0)->kind == QSC_TOKEN_END;
}

static void parser_expect(qsc_parser *parser, qsc_token_kind kind,
                          const char *what)
{
    if (parser_peek(parser, 0)->kind != kind) {
        char message[128];
        snprintf(message, sizeof message, "expected %s", what);
        parser_die(parser, parser_peek(parser, 0), message);
        return;
    }
    parser_advance(parser);
}

static int parser_enter(qsc_parser *parser)
{
    parser->nesting++;
    if (parser->nesting > 128) {
        parser_die(parser, parser_peek(parser, 0),
                   "syntax nesting exceeds 128");
        return 0;
    }
    return 1;
}

static void parser_leave(qsc_parser *parser)
{
    if (parser->nesting > 0)
        parser->nesting--;
}

static char *duplicate_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1);
    if (copy != NULL)
        memcpy(copy, text, length + 1);
    return copy;
}

static qsc_parse_node *parser_new_node(qsc_parser *parser, int kind,
                                       const qsc_token *at)
{
    qsc_parse_node *node = (qsc_parse_node *)calloc(1, sizeof(qsc_parse_node));
    if (node == NULL) {
        parser_die(parser, at, "out of memory");
        return NULL;
    }
    node->kind = kind;
    node->depth = 1;
    node->line = at->line;
    node->column = at->column;
    return node;
}

static int parser_add_child(qsc_parser *parser, qsc_parse_node *node,
                            qsc_parse_node *child, const qsc_token *at)
{
    if (node->child_count == node->child_capacity) {
        size_t next_capacity = node->child_capacity ? node->child_capacity * 2 : 4;
        qsc_parse_node **grown = (qsc_parse_node **)realloc(
            node->children, next_capacity * sizeof(qsc_parse_node *));
        if (grown == NULL) {
            parser_die(parser, at, "out of memory");
            return 0;
        }
        node->children = grown;
        node->child_capacity = next_capacity;
    }
    node->children[node->child_count++] = child;
    return 1;
}

void qsc_parse_node_free(qsc_parse_node *node)
{
    if (node == NULL)
        return;
    for (size_t index = 0; index < node->child_count; index++)
        qsc_parse_node_free(node->children[index]);
    free(node->children);
    free(node->text);
    free(node);
}

static operator_info infix_info(const char *op)
{
    operator_info info = { 0, 0 };
    if (strcmp(op, "=") == 0) {
        info.binding_power = 10;
        info.right_associative = 1;
    } else if (strcmp(op, "||") == 0) {
        info.binding_power = 20;
    } else if (strcmp(op, "&&") == 0) {
        info.binding_power = 30;
    } else if (strcmp(op, "|") == 0) {
        info.binding_power = 40;
    } else if (strcmp(op, "^") == 0) {
        info.binding_power = 50;
    } else if (strcmp(op, "&") == 0) {
        info.binding_power = 60;
    } else if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) {
        info.binding_power = 70;
    } else if (strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
               strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) {
        info.binding_power = 80;
    } else if (strcmp(op, "<<") == 0 || strcmp(op, ">>") == 0) {
        info.binding_power = 90;
    } else if (strcmp(op, "+") == 0 || strcmp(op, "-") == 0) {
        info.binding_power = 100;
    } else if (strcmp(op, "*") == 0 || strcmp(op, "/") == 0) {
        info.binding_power = 110;
    }
    return info;
}

static int is_prefix_operator(const char *op)
{
    return strcmp(op, "-") == 0 || strcmp(op, "!") == 0 ||
           strcmp(op, "~") == 0 || strcmp(op, "+") == 0;
}

static qsc_parse_node *parse_expression(qsc_parser *parser, int min_binding);
static qsc_parse_node *parse_statement(qsc_parser *parser);

static qsc_parse_node *parse_call(qsc_parser *parser, const qsc_token *callee)
{
    qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_CALL, callee);
    if (node == NULL)
        return NULL;
    node->text = duplicate_text(callee->lexeme);
    if (node->text == NULL) {
        qsc_parse_node_free(node);
        parser_die(parser, callee, "out of memory");
        return NULL;
    }
    parser_expect(parser, QSC_TOKEN_LPAREN, "'('");
    if (parser->failed)
        goto fail;
    parser->call_count++;
    if (parser->call_count > QSC_MAX_CALLS) {
        parser_die(parser, callee, "call count exceeds kMaxCalls (4096)");
        goto fail;
    }
    if (parser_peek(parser, 0)->kind != QSC_TOKEN_RPAREN) {
        for (;;) {
            qsc_parse_node *argument = parse_expression(parser, 0);
            if (parser->failed)
                goto fail;
            parser->arg_count++;
            if (parser->arg_count > QSC_MAX_ARGS) {
                qsc_parse_node_free(argument);
                parser_die(parser, callee, "argument count exceeds kMaxArgs (65536)");
                goto fail;
            }
            if (!parser_add_child(parser, node, argument, callee)) {
                qsc_parse_node_free(argument);
                goto fail;
            }
            if (parser_peek(parser, 0)->kind == QSC_TOKEN_COMMA) {
                parser_advance(parser);
                continue;
            }
            break;
        }
    }
    parser_expect(parser, QSC_TOKEN_RPAREN, "')'");
    if (parser->failed)
        goto fail;
    return node;
fail:
    qsc_parse_node_free(node);
    return NULL;
}

static qsc_parse_node *parse_prefix(qsc_parser *parser)
{
    if (!parser_enter(parser))
        return NULL;
    const qsc_token *token = parser_peek(parser, 0);
    qsc_parse_node *result = NULL;
    switch (token->kind) {
    case QSC_TOKEN_INT:
    case QSC_TOKEN_HEX: {
        qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_INT, token);
        if (node != NULL) {
            node->int_value = token->int_value;
            parser_advance(parser);
        }
        result = node;
        break;
    }
    case QSC_TOKEN_FLOAT: {
        qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_FLOAT, token);
        if (node != NULL) {
            node->float_value = token->float_value;
            parser_advance(parser);
        }
        result = node;
        break;
    }
    case QSC_TOKEN_STRING: {
        qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_STRING, token);
        if (node != NULL) {
            node->text = duplicate_text(token->lexeme);
            if (node->text == NULL) {
                qsc_parse_node_free(node);
                parser_die(parser, token, "out of memory");
                node = NULL;
            } else {
                parser_advance(parser);
            }
        }
        result = node;
        break;
    }
    case QSC_TOKEN_TRUE:
    case QSC_TOKEN_FALSE: {
        qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_BOOL, token);
        if (node != NULL) {
            node->bool_value = token->kind == QSC_TOKEN_TRUE;
            parser_advance(parser);
        }
        result = node;
        break;
    }
    case QSC_TOKEN_IDENT: {
        qsc_token identifier = *token;
        parser_advance(parser);
        if (parser_peek(parser, 0)->kind == QSC_TOKEN_LPAREN) {
            result = parse_call(parser, &identifier);
        } else {
            qsc_parse_node *node =
                parser_new_node(parser, QSC_PARSE_IDENT, &identifier);
            if (node != NULL) {
                node->text = duplicate_text(identifier.lexeme);
                if (node->text == NULL) {
                    qsc_parse_node_free(node);
                    parser_die(parser, &identifier, "out of memory");
                    node = NULL;
                }
            }
            result = node;
        }
        break;
    }
    case QSC_TOKEN_LPAREN: {
        parser_advance(parser);
        qsc_parse_node *inner = parse_expression(parser, 0);
        if (inner != NULL) {
            parser_expect(parser, QSC_TOKEN_RPAREN, "')'");
            if (parser->failed) {
                qsc_parse_node_free(inner);
                inner = NULL;
            }
        }
        result = inner;
        break;
    }
    case QSC_TOKEN_OPERATOR: {
        if (!is_prefix_operator(token->lexeme)) {
            parser_die(parser, token, "unexpected operator in prefix position");
            break;
        }
        qsc_token op = *token;
        parser_advance(parser);
        qsc_parse_node *operand = parse_prefix(parser);
        if (operand == NULL)
            break;
        if (strcmp(op.lexeme, "+") == 0) {
            result = operand;
            break;
        }
        qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_UNARY, &op);
        if (node == NULL) {
            qsc_parse_node_free(operand);
            break;
        }
        node->text = duplicate_text(op.lexeme);
        if (node->text == NULL) {
            qsc_parse_node_free(operand);
            qsc_parse_node_free(node);
            parser_die(parser, &op, "out of memory");
            break;
        }
        node->depth = operand->depth + 1;
        if (node->depth > 128) {
            qsc_parse_node_free(operand);
            qsc_parse_node_free(node);
            parser_die(parser, &op, "expression nesting exceeds 128");
            break;
        }
        if (!parser_add_child(parser, node, operand, &op)) {
            qsc_parse_node_free(operand);
            qsc_parse_node_free(node);
            break;
        }
        result = node;
        break;
    }
    default:
        parser_die(parser, token, "expected expression");
        break;
    }
    parser_leave(parser);
    return result;
}

static qsc_parse_node *parse_expression(qsc_parser *parser, int min_binding)
{
    if (!parser_enter(parser))
        return NULL;
    qsc_parse_node *left = parse_prefix(parser);
    while (left != NULL && !parser->failed) {
        const qsc_token *token = parser_peek(parser, 0);
        if (token->kind != QSC_TOKEN_OPERATOR)
            break;
        operator_info info = infix_info(token->lexeme);
        if (info.binding_power == 0 || info.binding_power < min_binding)
            break;
        qsc_token op = *token;
        parser_advance(parser);
        int right_min = info.right_associative ? info.binding_power
                                               : info.binding_power + 1;
        qsc_parse_node *right = parse_expression(parser, right_min);
        if (parser->failed) {
            qsc_parse_node_free(left);
            qsc_parse_node_free(right);
            left = NULL;
            break;
        }
        qsc_parse_node *binary = parser_new_node(parser, QSC_PARSE_BINARY, &op);
        if (binary == NULL) {
            qsc_parse_node_free(left);
            qsc_parse_node_free(right);
            left = NULL;
            break;
        }
        binary->text = duplicate_text(op.lexeme);
        if (binary->text == NULL) {
            qsc_parse_node_free(left);
            qsc_parse_node_free(right);
            qsc_parse_node_free(binary);
            parser_die(parser, &op, "out of memory");
            left = NULL;
            break;
        }
        binary->depth = (left->depth > right->depth ? left->depth : right->depth) + 1;
        if (binary->depth > 128) {
            qsc_parse_node_free(left);
            qsc_parse_node_free(right);
            qsc_parse_node_free(binary);
            parser_die(parser, &op, "expression nesting exceeds 128");
            left = NULL;
            break;
        }
        if (!parser_add_child(parser, binary, left, &op)) {
            qsc_parse_node_free(left);
            qsc_parse_node_free(right);
            qsc_parse_node_free(binary);
            left = NULL;
            break;
        }
        if (!parser_add_child(parser, binary, right, &op)) {
            qsc_parse_node_free(right);
            qsc_parse_node_free(binary);
            left = NULL;
            break;
        }
        left = binary;
    }
    parser_leave(parser);
    return left;
}

static qsc_parse_node *parse_if(qsc_parser *parser)
{
    const qsc_token *keyword = parser_peek(parser, 0);
    parser_advance(parser);
    parser_expect(parser, QSC_TOKEN_LPAREN, "'(' after 'if'");
    if (parser->failed)
        return NULL;
    qsc_parse_node *condition = parse_expression(parser, 0);
    if (condition == NULL)
        return NULL;
    parser_expect(parser, QSC_TOKEN_RPAREN, "')' after if-condition");
    if (parser->failed) {
        qsc_parse_node_free(condition);
        return NULL;
    }
    qsc_parse_node *then_statement = parse_statement(parser);
    if (then_statement == NULL) {
        qsc_parse_node_free(condition);
        return NULL;
    }
    qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_IF, keyword);
    if (node == NULL) {
        qsc_parse_node_free(condition);
        qsc_parse_node_free(then_statement);
        return NULL;
    }
    if (!parser_add_child(parser, node, condition, keyword)) {
        qsc_parse_node_free(condition);
        qsc_parse_node_free(then_statement);
        qsc_parse_node_free(node);
        return NULL;
    }
    if (!parser_add_child(parser, node, then_statement, keyword)) {
        qsc_parse_node_free(then_statement);
        qsc_parse_node_free(node);
        return NULL;
    }
    if (parser_peek(parser, 0)->kind == QSC_TOKEN_ELSE) {
        parser_advance(parser);
        qsc_parse_node *else_statement = parse_statement(parser);
        if (else_statement == NULL) {
            qsc_parse_node_free(node);
            return NULL;
        }
        if (!parser_add_child(parser, node, else_statement, keyword)) {
            qsc_parse_node_free(else_statement);
            qsc_parse_node_free(node);
            return NULL;
        }
    }
    return node;
}

static qsc_parse_node *parse_while(qsc_parser *parser)
{
    const qsc_token *keyword = parser_peek(parser, 0);
    parser_advance(parser);
    parser_expect(parser, QSC_TOKEN_LPAREN, "'(' after 'while'");
    if (parser->failed)
        return NULL;
    qsc_parse_node *condition = parse_expression(parser, 0);
    if (condition == NULL)
        return NULL;
    parser_expect(parser, QSC_TOKEN_RPAREN, "')' after while-condition");
    if (parser->failed) {
        qsc_parse_node_free(condition);
        return NULL;
    }
    qsc_parse_node *body = parse_statement(parser);
    if (body == NULL) {
        qsc_parse_node_free(condition);
        return NULL;
    }
    qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_WHILE, keyword);
    if (node == NULL) {
        qsc_parse_node_free(condition);
        qsc_parse_node_free(body);
        return NULL;
    }
    if (!parser_add_child(parser, node, condition, keyword)) {
        qsc_parse_node_free(condition);
        qsc_parse_node_free(body);
        qsc_parse_node_free(node);
        return NULL;
    }
    if (!parser_add_child(parser, node, body, keyword)) {
        qsc_parse_node_free(body);
        qsc_parse_node_free(node);
        return NULL;
    }
    return node;
}

static qsc_parse_node *parse_block(qsc_parser *parser)
{
    const qsc_token *opening = parser_peek(parser, 0);
    parser_expect(parser, QSC_TOKEN_LBRACE, "'{'");
    if (parser->failed)
        return NULL;
    qsc_parse_node *node = parser_new_node(parser, QSC_PARSE_BLOCK, opening);
    if (node == NULL)
        return NULL;
    while (parser_peek(parser, 0)->kind != QSC_TOKEN_RBRACE &&
           !parser_at_end(parser)) {
        qsc_parse_node *statement = parse_statement(parser);
        if (statement == NULL) {
            qsc_parse_node_free(node);
            return NULL;
        }
        if (!parser_add_child(parser, node, statement, opening)) {
            qsc_parse_node_free(statement);
            qsc_parse_node_free(node);
            return NULL;
        }
    }
    parser_expect(parser, QSC_TOKEN_RBRACE, "'}'");
    if (parser->failed) {
        qsc_parse_node_free(node);
        return NULL;
    }
    return node;
}

static qsc_parse_node *parse_statement(qsc_parser *parser)
{
    if (!parser_enter(parser))
        return NULL;
    const qsc_token *token = parser_peek(parser, 0);
    qsc_parse_node *result = NULL;
    switch (token->kind) {
    case QSC_TOKEN_IF:
        result = parse_if(parser);
        break;
    case QSC_TOKEN_WHILE:
        result = parse_while(parser);
        break;
    case QSC_TOKEN_LBRACE:
        result = parse_block(parser);
        break;
    case QSC_TOKEN_SEMICOLON: {
        parser_advance(parser);
        result = parser_new_node(parser, QSC_PARSE_BLOCK, token);
        break;
    }
    default: {
        qsc_parse_node *expression = parse_expression(parser, 0);
        if (expression == NULL)
            break;
        parser_expect(parser, QSC_TOKEN_SEMICOLON, "';'");
        if (parser->failed) {
            qsc_parse_node_free(expression);
            break;
        }
        qsc_parse_node *node =
            parser_new_node(parser, QSC_PARSE_EXPR_STMT, token);
        if (node == NULL) {
            qsc_parse_node_free(expression);
            break;
        }
        if (!parser_add_child(parser, node, expression, token)) {
            qsc_parse_node_free(expression);
            qsc_parse_node_free(node);
            break;
        }
        result = node;
        break;
    }
    }
    parser_leave(parser);
    return result;
}

qsc_parse_node *qsc_parse_tokens(const qsc_token_list *tokens,
                                 char *error, size_t error_size)
{
    if (tokens->count == 0 ||
        tokens->items[tokens->count - 1].kind != QSC_TOKEN_END) {
        if (error != NULL && error_size > 0)
            snprintf(error, error_size, "no tokens");
        return NULL;
    }
    qsc_parser parser;
    memset(&parser, 0, sizeof parser);
    parser.tokens = tokens;
    const qsc_token *start = parser_peek(&parser, 0);
    qsc_parse_node *program =
        parser_new_node(&parser, QSC_PARSE_PROGRAM, start);
    if (program == NULL)
        return NULL;
    while (!parser_at_end(&parser) && !parser.failed) {
        qsc_parse_node *statement = parse_statement(&parser);
        if (statement == NULL)
            break;
        if (!parser_add_child(&parser, program, statement, start)) {
            qsc_parse_node_free(statement);
            break;
        }
    }
    if (parser.failed) {
        if (error != NULL && error_size > 0)
            snprintf(error, error_size, "%s", parser.error);
        qsc_parse_node_free(program);
        return NULL;
    }
    return program;
}

int qsc_source_parses(const char *source, size_t length,
                      char *error, size_t error_size)
{
    qsc_token_list tokens;
    if (!qsc_lex(source, length, &tokens)) {
        if (error != NULL && error_size > 0)
            snprintf(error, error_size, "%s", tokens.error);
        qsc_token_list_free(&tokens);
        return 0;
    }
    qsc_parse_node *program = qsc_parse_tokens(&tokens, error, error_size);
    qsc_token_list_free(&tokens);
    if (program == NULL)
        return 0;
    qsc_parse_node_free(program);
    return 1;
}
