/*
 * QSC source lexer — see qsc_lexer.h.
 */
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qsc_lexer.h"

typedef struct lexer_state {
    const char *source;
    size_t length;
    size_t position;
    uint32_t line;
    uint32_t column;
    qsc_token_list *tokens;
} lexer_state;

static void lexer_fail(lexer_state *lexer, const char *format, ...)
{
    if (!lexer->tokens->ok)
        return;
    char message[192];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    lexer->tokens->ok = 0;
    snprintf(lexer->tokens->error, sizeof lexer->tokens->error,
             "lex error at %u:%u: %s", lexer->line, lexer->column, message);
}

static int lexer_at_end(const lexer_state *lexer)
{
    return lexer->position >= lexer->length;
}

static char lexer_peek(const lexer_state *lexer, size_t offset)
{
    if (lexer->position + offset >= lexer->length)
        return '\0';
    return lexer->source[lexer->position + offset];
}

static char lexer_advance(lexer_state *lexer)
{
    char character = lexer->source[lexer->position++];
    if (character == '\n') {
        lexer->line++;
        lexer->column = 1;
    } else {
        lexer->column++;
    }
    return character;
}

static char *copy_lexeme(const char *start, size_t length)
{
    char *copy = (char *)malloc(length + 1);
    if (copy == NULL)
        return NULL;
    memcpy(copy, start, length);
    copy[length] = '\0';
    return copy;
}

static int token_push(qsc_token_list *tokens, qsc_token token)
{
    if (tokens->count == tokens->capacity) {
        size_t next_capacity = tokens->capacity ? tokens->capacity * 2 : 64;
        qsc_token *grown =
            (qsc_token *)realloc(tokens->items, next_capacity * sizeof(qsc_token));
        if (grown == NULL) {
            free(token.lexeme);
            snprintf(tokens->error, sizeof tokens->error,
                     "lex error at %u:%u: out of memory", token.line, token.column);
            tokens->ok = 0;
            return 0;
        }
        tokens->items = grown;
        tokens->capacity = next_capacity;
    }
    tokens->items[tokens->count++] = token;
    return 1;
}

static void lexer_skip_trivia(lexer_state *lexer)
{
    while (!lexer_at_end(lexer)) {
        char character = lexer_peek(lexer, 0);
        if (character == ' ' || character == '\t' || character == '\r' ||
            character == '\n') {
            lexer_advance(lexer);
        } else if (character == '/' && lexer_peek(lexer, 1) == '/') {
            while (!lexer_at_end(lexer) && lexer_peek(lexer, 0) != '\n')
                lexer_advance(lexer);
        } else if (character == '/' && lexer_peek(lexer, 1) == '*') {
            uint32_t start_line = lexer->line;
            uint32_t start_column = lexer->column;
            lexer_advance(lexer);
            lexer_advance(lexer);
            while (!lexer_at_end(lexer) &&
                   !(lexer_peek(lexer, 0) == '*' && lexer_peek(lexer, 1) == '/'))
                lexer_advance(lexer);
            if (!lexer_at_end(lexer)) {
                lexer_advance(lexer);
                lexer_advance(lexer);
            } else {
                lexer->line = start_line;
                lexer->column = start_column;
                lexer_fail(lexer, "unterminated block comment");
                return;
            }
        } else {
            break;
        }
    }
}

static int is_identifier_char(char character)
{
    return isalnum((unsigned char)character) || character == '_';
}

static void lexer_lex_identifier(lexer_state *lexer, uint32_t line,
                                 uint32_t column)
{
    size_t start = lexer->position;
    while (!lexer_at_end(lexer)) {
        char character = lexer_peek(lexer, 0);
        if (is_identifier_char(character)) {
            lexer_advance(lexer);
            continue;
        }
        if (character == '.' && is_identifier_char(lexer_peek(lexer, 1))) {
            lexer_advance(lexer);
            continue;
        }
        break;
    }
    qsc_token token;
    memset(&token, 0, sizeof token);
    token.lexeme = copy_lexeme(lexer->source + start, lexer->position - start);
    if (token.lexeme == NULL) {
        lexer_fail(lexer, "out of memory");
        return;
    }
    token.line = line;
    token.column = column;
    if (strcmp(token.lexeme, "TRUE") == 0)
        token.kind = QSC_TOKEN_TRUE;
    else if (strcmp(token.lexeme, "FALSE") == 0)
        token.kind = QSC_TOKEN_FALSE;
    else if (strcmp(token.lexeme, "if") == 0)
        token.kind = QSC_TOKEN_IF;
    else if (strcmp(token.lexeme, "else") == 0)
        token.kind = QSC_TOKEN_ELSE;
    else if (strcmp(token.lexeme, "while") == 0)
        token.kind = QSC_TOKEN_WHILE;
    else
        token.kind = QSC_TOKEN_IDENT;
    if (!token_push(lexer->tokens, token))
        return;
}

static void lexer_lex_number(lexer_state *lexer, uint32_t line, uint32_t column)
{
    size_t start = lexer->position;
    qsc_token token;
    memset(&token, 0, sizeof token);
    token.line = line;
    token.column = column;

    if (lexer_peek(lexer, 0) == '0' &&
        (lexer_peek(lexer, 1) == 'x' || lexer_peek(lexer, 1) == 'X')) {
        lexer_advance(lexer);
        lexer_advance(lexer);
        size_t hex_start = lexer->position;
        while (!lexer_at_end(lexer) &&
               isxdigit((unsigned char)lexer_peek(lexer, 0)))
            lexer_advance(lexer);
        if (lexer->position == hex_start) {
            lexer->line = line;
            lexer->column = column;
            lexer_fail(lexer, "malformed hex literal");
            return;
        }
        token.kind = QSC_TOKEN_HEX;
        token.lexeme =
            copy_lexeme(lexer->source + start, lexer->position - start);
        if (token.lexeme == NULL) {
            lexer_fail(lexer, "out of memory");
            return;
        }
        errno = 0;
        unsigned long long value = strtoull(token.lexeme + 2, NULL, 16);
        if (errno == ERANGE || value > UINT32_MAX) {
            free(token.lexeme);
            lexer_fail(lexer, "hex literal exceeds 32 bits");
            return;
        }
        token.int_value = (int32_t)(uint32_t)value;
        token_push(lexer->tokens, token);
        return;
    }

    while (!lexer_at_end(lexer) && isdigit((unsigned char)lexer_peek(lexer, 0)))
        lexer_advance(lexer);
    int is_float = 0;
    if (lexer_peek(lexer, 0) == '.' &&
        isdigit((unsigned char)lexer_peek(lexer, 1))) {
        is_float = 1;
        lexer_advance(lexer);
        while (!lexer_at_end(lexer) && isdigit((unsigned char)lexer_peek(lexer, 0)))
            lexer_advance(lexer);
    }
    if (lexer_peek(lexer, 0) == 'e' || lexer_peek(lexer, 0) == 'E') {
        is_float = 1;
        lexer_advance(lexer);
        if (lexer_peek(lexer, 0) == '+' || lexer_peek(lexer, 0) == '-')
            lexer_advance(lexer);
        size_t exponent_start = lexer->position;
        while (!lexer_at_end(lexer) && isdigit((unsigned char)lexer_peek(lexer, 0)))
            lexer_advance(lexer);
        if (lexer->position == exponent_start) {
            lexer_fail(lexer, "malformed float exponent");
            return;
        }
    }

    token.lexeme = copy_lexeme(lexer->source + start, lexer->position - start);
    if (token.lexeme == NULL) {
        lexer_fail(lexer, "out of memory");
        return;
    }
    if (is_float) {
        token.kind = QSC_TOKEN_FLOAT;
        token.float_value = strtof(token.lexeme, NULL);
        if (!isfinite(token.float_value)) {
            free(token.lexeme);
            lexer_fail(lexer, "float literal is outside finite float32 range");
            return;
        }
    } else {
        token.kind = QSC_TOKEN_INT;
        errno = 0;
        unsigned long long value = strtoull(token.lexeme, NULL, 10);
        if (errno == ERANGE || value > UINT32_MAX) {
            free(token.lexeme);
            lexer_fail(lexer, "integer literal exceeds 32 bits");
            return;
        }
        token.int_value = (int32_t)(uint32_t)value;
    }
    token_push(lexer->tokens, token);
}

static void lexer_lex_string(lexer_state *lexer, uint32_t line, uint32_t column)
{
    lexer_advance(lexer);
    size_t capacity = 32;
    size_t length = 0;
    char *value = (char *)malloc(capacity);
    if (value == NULL) {
        lexer_fail(lexer, "out of memory");
        return;
    }
    while (!lexer_at_end(lexer) && lexer_peek(lexer, 0) != '"') {
        char character = lexer_advance(lexer);
        if (character == '\\' && !lexer_at_end(lexer)) {
            char escape = lexer_advance(lexer);
            switch (escape) {
            case 'n': character = '\n'; break;
            case 't': character = '\t'; break;
            case 'r': character = '\r'; break;
            case '"': character = '"'; break;
            case '\\': character = '\\'; break;
            default: character = escape; break;
            }
        }
        if (length + 1 >= capacity) {
            capacity *= 2;
            char *grown = (char *)realloc(value, capacity);
            if (grown == NULL) {
                free(value);
                lexer_fail(lexer, "out of memory");
                return;
            }
            value = grown;
        }
        value[length++] = character;
    }
    if (lexer_at_end(lexer)) {
        free(value);
        lexer->line = line;
        lexer->column = column;
        lexer_fail(lexer, "unterminated string literal");
        return;
    }
    lexer_advance(lexer);
    value[length] = '\0';

    qsc_token token;
    memset(&token, 0, sizeof token);
    token.kind = QSC_TOKEN_STRING;
    token.lexeme = value;
    token.line = line;
    token.column = column;
    token_push(lexer->tokens, token);
}

static void lexer_push_operator(lexer_state *lexer, const char *text,
                                size_t length, uint32_t line, uint32_t column)
{
    for (size_t index = 0; index < length; index++)
        lexer_advance(lexer);
    qsc_token token;
    memset(&token, 0, sizeof token);
    token.kind = QSC_TOKEN_OPERATOR;
    token.lexeme = copy_lexeme(text, length);
    token.line = line;
    token.column = column;
    if (token.lexeme == NULL) {
        lexer_fail(lexer, "out of memory");
        return;
    }
    token_push(lexer->tokens, token);
}

static void lexer_push_single(lexer_state *lexer, qsc_token_kind kind,
                              const char *text, uint32_t line, uint32_t column)
{
    lexer_advance(lexer);
    qsc_token token;
    memset(&token, 0, sizeof token);
    token.kind = kind;
    token.lexeme = copy_lexeme(text, 1);
    token.line = line;
    token.column = column;
    if (token.lexeme == NULL) {
        lexer_fail(lexer, "out of memory");
        return;
    }
    token_push(lexer->tokens, token);
}

int qsc_lex(const char *source, size_t length, qsc_token_list *tokens)
{
    memset(tokens, 0, sizeof *tokens);
    tokens->ok = 1;
    if (source == NULL || length > 4 * 1024 * 1024 ||
        memchr(source, '\0', length) != NULL) {
        tokens->ok = 0;
        snprintf(tokens->error, sizeof tokens->error,
                 "lex error at 1:1: source exceeds 4 MiB or contains a NUL byte");
        return 0;
    }
    lexer_state lexer;
    memset(&lexer, 0, sizeof lexer);
    lexer.source = source;
    lexer.length = length;
    lexer.position = 0;
    lexer.line = 1;
    lexer.column = 1;
    lexer.tokens = tokens;

    while (tokens->ok) {
        lexer_skip_trivia(&lexer);
        if (!tokens->ok)
            return 0;
        if (lexer_at_end(&lexer))
            break;
        uint32_t line = lexer.line;
        uint32_t column = lexer.column;
        char character = lexer_peek(&lexer, 0);

        if (isalpha((unsigned char)character) || character == '_') {
            lexer_lex_identifier(&lexer, line, column);
            continue;
        }
        if (isdigit((unsigned char)character)) {
            lexer_lex_number(&lexer, line, column);
            continue;
        }
        if (character == '"') {
            lexer_lex_string(&lexer, line, column);
            continue;
        }

        switch (character) {
        case '(': lexer_push_single(&lexer, QSC_TOKEN_LPAREN, "(", line, column); continue;
        case ')': lexer_push_single(&lexer, QSC_TOKEN_RPAREN, ")", line, column); continue;
        case '{': lexer_push_single(&lexer, QSC_TOKEN_LBRACE, "{", line, column); continue;
        case '}': lexer_push_single(&lexer, QSC_TOKEN_RBRACE, "}", line, column); continue;
        case ',': lexer_push_single(&lexer, QSC_TOKEN_COMMA, ",", line, column); continue;
        case ';': lexer_push_single(&lexer, QSC_TOKEN_SEMICOLON, ";", line, column); continue;
        default: break;
        }

        char next = lexer_peek(&lexer, 1);
        if (character == '<' && next == '<') { lexer_push_operator(&lexer, "<<", 2, line, column); continue; }
        if (character == '>' && next == '>') { lexer_push_operator(&lexer, ">>", 2, line, column); continue; }
        if (character == '&' && next == '&') { lexer_push_operator(&lexer, "&&", 2, line, column); continue; }
        if (character == '|' && next == '|') { lexer_push_operator(&lexer, "||", 2, line, column); continue; }
        if (character == '=' && next == '=') { lexer_push_operator(&lexer, "==", 2, line, column); continue; }
        if (character == '!' && next == '=') { lexer_push_operator(&lexer, "!=", 2, line, column); continue; }
        if (character == '<' && next == '=') { lexer_push_operator(&lexer, "<=", 2, line, column); continue; }
        if (character == '>' && next == '=') { lexer_push_operator(&lexer, ">=", 2, line, column); continue; }
        switch (character) {
        case '+': case '-': case '*': case '/':
        case '&': case '|': case '^':
        case '<': case '>': case '=':
        case '~': case '!': {
            char text[2];
            text[0] = character;
            text[1] = '\0';
            lexer_push_operator(&lexer, text, 1, line, column);
            continue;
        }
        default:
            break;
        }
        lexer_fail(&lexer, "unexpected character '%c'", character);
        return 0;
    }

    qsc_token end;
    memset(&end, 0, sizeof end);
    end.kind = QSC_TOKEN_END;
    end.line = lexer.line;
    end.column = lexer.column;
    if (!token_push(tokens, end))
        return 0;
    return 1;
}

void qsc_token_list_free(qsc_token_list *tokens)
{
    if (tokens == NULL)
        return;
    for (size_t index = 0; index < tokens->count; index++)
        free(tokens->items[index].lexeme);
    free(tokens->items);
    memset(tokens, 0, sizeof *tokens);
}

const char *qsc_token_kind_name(qsc_token_kind kind)
{
    switch (kind) {
    case QSC_TOKEN_END: return "End";
    case QSC_TOKEN_IDENT: return "Ident";
    case QSC_TOKEN_TRUE: return "KwTrue";
    case QSC_TOKEN_FALSE: return "KwFalse";
    case QSC_TOKEN_IF: return "KwIf";
    case QSC_TOKEN_ELSE: return "KwElse";
    case QSC_TOKEN_WHILE: return "KwWhile";
    case QSC_TOKEN_INT: return "IntLit";
    case QSC_TOKEN_HEX: return "HexLit";
    case QSC_TOKEN_FLOAT: return "FloatLit";
    case QSC_TOKEN_STRING: return "StringLit";
    case QSC_TOKEN_LPAREN: return "LParen";
    case QSC_TOKEN_RPAREN: return "RParen";
    case QSC_TOKEN_LBRACE: return "LBrace";
    case QSC_TOKEN_RBRACE: return "RBrace";
    case QSC_TOKEN_COMMA: return "Comma";
    case QSC_TOKEN_SEMICOLON: return "Semicolon";
    case QSC_TOKEN_OPERATOR: return "Op";
    }
    return "?";
}
