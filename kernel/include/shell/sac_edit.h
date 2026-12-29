#pragma once
#include "sac_pipeline.h"
#include <stdint.h>

static inline bool sac_edit_token_equals(const char *token, uint32_t length, const char *keyword)
{
    uint32_t i = 0;
    while (i < length && keyword[i])
    {
        char ch = token[i];
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != keyword[i]) return false;
        ++i;
    }
    return i == length && !keyword[i];
}

static inline char sac_edit_pair(char ch)
{
    switch (ch)
    {
    case '(': return ')';
    case '[': return ']';
    case '{': return '}';
    case '"': return '"';
    case '\'': return '\'';
    default: return 0;
    }
}

static inline int sac_keyword_token(const char *token, uint32_t token_len)
{
    static const char *kKeywords[] = {
        "if", "else", "while", "for", "from", "to", "step", "fn", "shell", "command", "end",
        "continue", "break", "return", "yield", "stream", "switch", "case", "default", "try", "catch", "async", "await", "export", "unexport", "defer", "throw", "assert", "let", "const", "unset",
        "goto", "call", "include", "as", "exit", "input", "wait", "list", "title", "help", "in",
        "add", "sub", "mul", "div", "pow", "mod",
        "rand", "seed", "pick",
        "and", "nand", "or", "xor", "nor", "not",
        "band", "bnand", "bor", "bxor", "bnor", "bnot", "shl", "shr", "rol", "ror",
        "cmp", "eq", "neq", "lt", "lte", "gt", "gte", "abs",
        "map", "filter", "null", "exists", "isfile", "isdir", "true", "false", "void"};

    for (uint32_t i = 0u; i < sizeof(kKeywords) / sizeof(kKeywords[0]); ++i)
    {
        if (sac_edit_token_equals(token, token_len, kKeywords[i]))
            return 1;
    }

    return 0;
}


static inline bool sac_edit_opens_block(const char *word, uint32_t length)
{
    return sac_edit_token_equals(word, length, "switch") || sac_edit_token_equals(word, length, "try") || sac_edit_token_equals(word, length, "if") || sac_edit_token_equals(word, length, "while") ||
           sac_edit_token_equals(word, length, "for") || sac_edit_token_equals(word, length, "fn") ||
           sac_edit_token_equals(word, length, "shell") || sac_edit_token_equals(word, length, "command");
}

static inline bool sac_keyword_assigns_first_arg(const char *token, uint32_t token_len)
{
    static const char *kAssigningKeywords[] = {
        "let", "const", "unset", "list", "input", "fn", "shell", "command", "for", "pick",
        "add", "sub", "mul", "div", "pow", "mod",
        "rand",
        "and", "nand", "or", "xor", "nor", "not",
        "band", "bnand", "bor", "bxor", "bnor", "bnot",
        "shl", "shr", "rol", "ror",
        "cmp", "eq", "neq", "lt", "lte", "gt", "gte", "abs"};

    for (uint32_t i = 0u; i < sizeof(kAssigningKeywords) / sizeof(kAssigningKeywords[0]); ++i)
    {
        if (sac_edit_token_equals(token, token_len, kAssigningKeywords[i]))
            return true;
    }

    return false;
}
