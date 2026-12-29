#pragma once
#include "sac_edit.h"

// A fold is a view over the original bytes, never a document edit.
struct SacFold
{
    uint32_t start, close, hidden;

    bool Toggle(const char *text, uint32_t size, uint32_t line)
    {
        const bool undo = hidden && start == line;
        *this = {};
        if (undo) return true;
        uint32_t depth = 0, rows = 0;
        for (uint32_t at = line; at < size; ++rows)
        {
            uint32_t end = at;
            while (end < size && text[end] != '\n') ++end;
            uint32_t word = at;
            while (word < end && (text[word] == ' ' || text[word] == '\t')) ++word;
            uint32_t stop = word;
            while (stop < end && text[stop] > ' ') ++stop;
            if (sac_edit_opens_block(text + word, stop - word)) ++depth;
            else if (!depth) return false;
            else if (sac_edit_token_equals(text + word, stop - word, "end") && !--depth)
            {
                *this = {line, at, rows};
                return true;
            }
            at = end + 1;
        }
        return false;
    }

    uint32_t Last(uint32_t line) const { return hidden && line == start ? close : line; }
    uint32_t First(uint32_t line) const { return hidden && line == close ? start : line; }
};

// Check incomplete input locally. Never run a command or read a file while drawing.
static inline const char *sac_line_issue(const char *s, uint32_t n)
{
    while (n && (*s == ' ' || *s == '\t')) { ++s; --n; }
    if (!n || *s == '#') return nullptr;
    uint32_t word = 0;
    while (word < n && s[word] > ' ') ++word;
    const bool expression = sac_edit_token_equals(s, word, "let") ||
        sac_edit_token_equals(s, word, "const") || sac_edit_token_equals(s, word, "if") ||
        sac_edit_token_equals(s, word, "while") || sac_edit_token_equals(s, word, "return") ||
        sac_edit_token_equals(s, word, "fn") || sac_edit_token_equals(s, word, "assert");
    char stack[64];
    uint32_t depth = 0;
    bool quote = false;
    for (uint32_t i = 0; i < n; ++i)
    {
        const char c = s[i];
        if (c == '\\') { ++i; continue; }
        if (c == '"') quote = !quote;
        if (quote || !expression) continue;
        if (c == '(' || c == '[' || c == '{')
        {
            if (depth == sizeof(stack)) return nullptr;
            stack[depth++] = sac_edit_pair(c);
        }
        else if (c == ')' || c == ']' || c == '}')
        {
            if (!depth || stack[--depth] != c) return "Unexpected closing bracket";
        }
    }
    if (quote) return "Unclosed quote";
    return depth ? "Missing closing bracket" : nullptr;
}

// Return a local function's declaration for a direct call at the start of
// a line. Scan only on an explicit request, including forward declarations.
static inline bool sac_local_signature(const char *text, uint32_t size, uint32_t line,
                                       char *out, uint32_t capacity)
{
    while (line < size && (text[line] == ' ' || text[line] == '\t')) ++line;
    uint32_t n = 0;
    while (line+n < size && text[line+n] > ' ' && text[line+n] != '(') ++n;
    if (!n || !capacity) return false;
    for (uint32_t at = 0; at < size;)
    {
        uint32_t end = at;
        while (end < size && text[end] != '\n' && text[end] != '\r') ++end;
        while (at < end && (text[at] == ' ' || text[at] == '\t')) ++at;
        if (at + 2 < end && sac_edit_token_equals(text+at, 2, "fn") && text[at+2] <= ' ')
        {
            uint32_t name = at + 3;
            while (name < end && text[name] <= ' ') ++name;
            uint32_t i = 0;
            while (i < n && name+i < end && text[name+i] == text[line+i]) ++i;
            if (i == n && (name+i == end || text[name+i] <= ' ' || text[name+i] == '('))
            {
                i = 0;
                while (at < end && i+1 < capacity) out[i++] = text[at++];
                out[i] = 0;
                return true;
            }
        }
        at = end + 1;
    }
    return false;
}
