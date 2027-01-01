/*
 * QSC source lexer (ported from the web editor's qsc_lexer).
 *
 * Recognises the identifiers (including dotted names), integer/hex/float and
 * string literals, the TRUE/FALSE/if/else/while keywords, punctuation and
 * the QSC operator set.  Line/column diagnostics and the input limits match
 * the original parser.
 * Ported from heaven-hm/project-igi-qvm-editor-web (Heaven-HM; MIT at the
 * time of porting) by the same copyright holder.
 */
#ifndef IGI1VM_QSC_LEXER_H
#define IGI1VM_QSC_LEXER_H

#include <stddef.h>
#include <stdint.h>

typedef enum qsc_token_kind {
    QSC_TOKEN_END,
    QSC_TOKEN_IDENT,
    QSC_TOKEN_TRUE,
    QSC_TOKEN_FALSE,
    QSC_TOKEN_IF,
    QSC_TOKEN_ELSE,
    QSC_TOKEN_WHILE,
    QSC_TOKEN_INT,
    QSC_TOKEN_HEX,
    QSC_TOKEN_FLOAT,
    QSC_TOKEN_STRING,
    QSC_TOKEN_LPAREN,
    QSC_TOKEN_RPAREN,
    QSC_TOKEN_LBRACE,
    QSC_TOKEN_RBRACE,
    QSC_TOKEN_COMMA,
    QSC_TOKEN_SEMICOLON,
    QSC_TOKEN_OPERATOR
} qsc_token_kind;

typedef struct qsc_token {
    qsc_token_kind kind;
    char *lexeme;
    int32_t int_value;
    float float_value;
    uint32_t line;
    uint32_t column;
} qsc_token;

typedef struct qsc_token_list {
    qsc_token *items;
    size_t count;
    size_t capacity;
    int ok;
    char error[256];
} qsc_token_list;

int qsc_lex(const char *source, size_t length, qsc_token_list *tokens);
void qsc_token_list_free(qsc_token_list *tokens);
const char *qsc_token_kind_name(qsc_token_kind kind);

#endif
