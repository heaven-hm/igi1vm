/*
 * QSC statement/expression parser (ported from the web editor's qsc_parser).
 *
 * Pratt-precedence parser for the script form produced by the decompiler:
 * call statements, assignment and arithmetic expressions, nested calls,
 * if/else and while blocks.  The decompiler tests use it as a syntax gate
 * over every source it emits.
 * Ported from heaven-hm/project-igi-qvm-editor-web (Heaven-HM; MIT at the
 * time of porting) by the same copyright holder.
 */
#ifndef IGI1VM_QSC_PARSER_H
#define IGI1VM_QSC_PARSER_H

#include <stddef.h>
#include <stdint.h>

#include "qsc_lexer.h"

typedef enum qsc_parse_kind {
    QSC_PARSE_PROGRAM,
    QSC_PARSE_BLOCK,
    QSC_PARSE_EXPR_STMT,
    QSC_PARSE_IF,
    QSC_PARSE_WHILE,
    QSC_PARSE_CALL,
    QSC_PARSE_BINARY,
    QSC_PARSE_UNARY,
    QSC_PARSE_INT,
    QSC_PARSE_FLOAT,
    QSC_PARSE_BOOL,
    QSC_PARSE_STRING,
    QSC_PARSE_IDENT
} qsc_parse_kind;

typedef struct qsc_parse_node {
    qsc_parse_kind kind;
    uint32_t depth;
    uint32_t line;
    uint32_t column;
    int32_t int_value;
    float float_value;
    int bool_value;
    char *text;
    struct qsc_parse_node **children;
    size_t child_count;
    size_t child_capacity;
} qsc_parse_node;

qsc_parse_node *qsc_parse_tokens(const qsc_token_list *tokens,
                                 char *error, size_t error_size);
void qsc_parse_node_free(qsc_parse_node *node);

#endif
