#pragma once
#include <stdint.h>

// Match the shell lexer. A quoted or escaped separator and logical OR
// cannot continue a pipeline onto the next physical line.
static inline int sac_trailing_pipe(const char *line, uint32_t size)
{
    while (size && (line[size-1] == ' ' || line[size-1] == '\t' || line[size-1] == '\r')) --size;
    if (!size || (line[size-1] != '|' && line[size-1] != '&')) return 0;
    uint32_t i = 0;
    while (i < size && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (i == size || line[i] == '#') return 0;
    int quoted = 0;
    for (; i < size; ++i)
    {
        if (line[i] == '\\') { ++i; continue; }
        if (line[i] == '"') quoted = !quoted;
        if (quoted || line[i] != '|') continue;
        if (i + 1 == size) return 1;
        if (line[i+1] == '&' && i + 2 == size) return 1;
        if (line[i+1] == '|' || line[i+1] == '&') ++i;
    }
    return 0;
}

// Indent the first continuation only. Handle both LF and CRLF documents.
static inline int sac_pipe_indent(const char *data, uint32_t start, uint32_t caret)
{
    if (!sac_trailing_pipe(data + start, caret - start)) return 0;
    if (!start) return 1;
    uint32_t previous = start - 1;
    while (previous && data[previous-1] != '\n') --previous;
    return !sac_trailing_pipe(data + previous, start - previous - 1);
}
