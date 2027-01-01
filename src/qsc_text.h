/*
 * Growable text buffer shared by the QSC decompiler and the QSC->QVM
 * assembly emitter.
 */
#ifndef IGI1VM_QSC_TEXT_H
#define IGI1VM_QSC_TEXT_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct qsc_text {
    char *data;
    size_t length;
    size_t capacity;
} qsc_text;

static int qsc_text_reserve(qsc_text *text, size_t extra)
{
    if (text->data != NULL && text->length + extra + 1 <= text->capacity)
        return 1;
    size_t capacity = text->capacity ? text->capacity : 256;
    while (capacity < text->length + extra + 1)
        capacity *= 2;
    char *grown = (char *)realloc(text->data, capacity);
    if (grown == NULL)
        return 0;
    text->data = grown;
    text->capacity = capacity;
    if (text->length == 0)
        text->data[0] = '\0';
    return 1;
}

static int qsc_text_append(qsc_text *text, const char *bytes, size_t length)
{
    if (!qsc_text_reserve(text, length))
        return 0;
    if (length > 0)
        memcpy(text->data + text->length, bytes, length);
    text->length += length;
    text->data[text->length] = '\0';
    return 1;
}

static int qsc_text_append_string(qsc_text *text, const char *string)
{
    return qsc_text_append(text, string, strlen(string));
}

static int qsc_text_append_tabs(qsc_text *text, int tabs)
{
    for (int index = 0; index < tabs; index++)
        if (!qsc_text_append(text, "\t", 1))
            return 0;
    return 1;
}

static void qsc_text_free(qsc_text *text)
{
    free(text->data);
    text->data = NULL;
    text->length = 0;
    text->capacity = 0;
}

#endif
