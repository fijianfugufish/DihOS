enum { DIHOS_STREAM_LINE_CAP = 65536, DIHOS_STREAM_BLOCK = 4096 };
enum { STREAM_MATCH, STREAM_HEAD, STREAM_LINES, STREAM_WORDS, STREAM_CHARS };

typedef struct dihos_stream_filter
{
    int action;
    const char *needle;
    uint64_t seen;
    uint32_t remaining;
    uint8_t folded, invert, number;
} dihos_stream_filter;

static const char *dihos_stream_option(const char *word, const char *key)
{
    const size_t len = strlen(key);
    return !strncmp(word, key, len) && word[len] == '=' ? word + len + 1u : 0;
}

static int dihos_stream_filter_init(dihos_stream_filter *filter, const dihos_token *tokens,
                                    uint32_t start, uint32_t end, int last)
{
    if (end - start < 2u || strcmp(tokens[start].text, "text")) return 0;
    const char *action = tokens[start + 1u].text;
    if (!strcmp(action, "match")) filter->action = STREAM_MATCH;
    else if (!strcmp(action, "head")) { filter->action = STREAM_HEAD; filter->remaining = 10u; }
    else if (last && !strcmp(action, "count")) filter->action = STREAM_LINES;
    else return 0;
    for (uint32_t i = start + 2u; i < end; ++i)
    {
        const char *word = tokens[i].text, *value;
        if (filter->action == STREAM_MATCH)
        {
            if ((value = dihos_stream_option(word, "match")) || (value = dihos_stream_option(word, "needle")))
            {
                if (filter->needle) return 0;
                filter->needle = value;
            }
            else if ((value = dihos_stream_option(word, "ignore_case"))) filter->folded = dihos_is_yes(value);
            else if ((value = dihos_stream_option(word, "invert"))) filter->invert = dihos_is_yes(value);
            else if ((value = dihos_stream_option(word, "number"))) filter->number = dihos_is_yes(value);
            else if (!filter->needle && !strchr(word, '=')) filter->needle = word;
            else return 0;
        }
        else if (filter->action == STREAM_HEAD)
        {
            value = dihos_stream_option(word, "lines");
            if (!value && i == start + 2u && end - start == 3u)
                value = word[0] == '-' ? word + 1u : word;
            if (!value || dihos_parse_u32(value, &filter->remaining)) return 0;
            if (!filter->remaining) filter->remaining = 1u;
            if (filter->remaining > DIHOS_SHELL_TAIL_RING_MAX) filter->remaining = DIHOS_SHELL_TAIL_RING_MAX;
        }
        else
        {
            value = dihos_stream_option(word, "mode");
            if (!value) return 0;
            if (!strcmp(value, "lines")) filter->action = STREAM_LINES;
            else if (!strcmp(value, "words")) filter->action = STREAM_WORDS;
            else if (!strcmp(value, "chars")) filter->action = STREAM_CHARS;
            else return 0;
        }
    }
    return filter->action != STREAM_MATCH || (filter->needle && *filter->needle);
}

static int dihos_stream_write(dihos_output_file *out, char *text, uint32_t length)
{
    if (out) return dihos_output_write(out, text, length);
    text[length] = 0;
    terminal_print_inline(text);
    return 0;
}

static int dihos_stream_line(dihos_stream_filter *filters, uint32_t count, char *line,
                             uint32_t length, dihos_output_file *out, int *stop)
{
    line[length] = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        dihos_stream_filter *filter = &filters[i];
        switch (filter->action)
        {
        case STREAM_MATCH:
            ++filter->seen;
            if (dihos_match_cell(line, filter->needle, filter->folded) == filter->invert) return 0;
            if (filter->number)
            {
                char number[24];
                dihos_u64_to_dec(filter->seen, number, sizeof(number));
                const uint32_t n = (uint32_t)strlen(number);
                if (length + n + 1u > DIHOS_STREAM_LINE_CAP)
                {
                    terminal_error("numbered text stream line exceeds 64 KiB");
                    return -1;
                }
                memmove(line + n + 1u, line, length + 1u);
                memcpy(line, number, n);
                line[n] = ':';
                length += n + 1u;
            }
            break;
        case STREAM_HEAD:
            if (!filter->remaining) { *stop = 1; return 0; }
            if (!--filter->remaining) *stop = 1;
            break;
        case STREAM_LINES: ++filter->seen; return 0;
        case STREAM_WORDS:
        {
            int in_word = 0;
            for (uint32_t j = 0; j < length; ++j)
            {
                if (dihos_is_space(line[j])) in_word = 0;
                else if (!in_word) { in_word = 1; ++filter->seen; }
            }
            return 0;
        }
        case STREAM_CHARS: filter->seen += (uint64_t)length + 1u; return 0;
        }
    }
    line[length++] = '\n';
    return dihos_stream_write(out, line, length) ? -1 : 0;
}

static int dihos_try_stream_pipeline(dihos_token *tokens, const uint32_t *starts, const uint32_t *ends,
                                     uint32_t stages, const char *redirect, int append, int override, int *result)
{
    if ((stages < 2u && !redirect) || ends[0] - starts[0] != 3u ||
        strcmp(tokens[starts[0]].text, "files") || strcmp(tokens[starts[0] + 1u].text, "read") ||
        tokens[starts[0] + 2u].type != DIHOS_TOK_WORD || strchr(tokens[starts[0] + 2u].text, '=')) return 0;
    dihos_stream_filter filters[DIHOS_SHELL_PIPELINE_MAX] = {{0}};
    for (uint32_t i = 1; i < stages; ++i)
        if (!dihos_stream_filter_init(&filters[i - 1u], tokens, starts[i], ends[i], i + 1u == stages)) return 0;

    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    KFile file;
    *result = -1;
    if (dihos_resolve_raw_path(tokens[starts[0] + 2u].text, friendly, raw) || kfile_open(&file, raw, KFILE_READ))
    {
        terminal_error("could not open stream input");
        return 1;
    }
    const uint32_t pages = (DIHOS_STREAM_LINE_CAP + 2u + DIHOS_STREAM_BLOCK + 4095u) / 4096u;
    char *line = (char *)pmem_alloc_pages(pages);
    dihos_output_file output;
    dihos_output_file *out = 0;
    if (!line) { terminal_error("could not allocate stream buffer"); goto done; }
    if (redirect)
    {
        if (dihos_output_open(&output, redirect, append, override, raw)) goto done;
        out = &output;
    }
    char *block = line + DIHOS_STREAM_LINE_CAP + 2u;
    uint32_t length = 0;
    int stop = 0, failed = 0;
    const int count_only = stages == 2u && filters[0].action >= STREAM_LINES;
    int has_line = 0, in_word = 0;
    for (uint32_t i = 0; i + 1u < stages; ++i)
        if (filters[i].action == STREAM_HEAD && !filters[i].remaining) stop = 1;
    while (!stop)
    {
        uint32_t bytes = 0;
        if (kfile_read(&file, block, DIHOS_STREAM_BLOCK, &bytes))
        {
            terminal_error("could not read stream input");
            failed = 1;
            break;
        }
        if (!bytes) break;
        if (count_only)
        {
            dihos_stream_filter *filter = &filters[0];
            for (uint32_t i = 0; i < bytes; ++i)
            {
                const char ch = block[i];
                if (!ch)
                {
                    terminal_error("text stream contains a NUL byte");
                    failed = stop = 1;
                    break;
                }
                has_line = ch != '\n';
                if (filter->action == STREAM_CHARS) ++filter->seen;
                else if (filter->action == STREAM_LINES) filter->seen += ch == '\n';
                else if (dihos_is_space(ch)) in_word = 0;
                else if (!in_word) { in_word = 1; ++filter->seen; }
            }
            continue;
        }
        for (uint32_t i = 0; i < bytes && !stop; ++i)
        {
            if (block[i] == '\n')
            {
                if (dihos_stream_line(filters, stages - 1u, line, length, out, &stop))
                    failed = stop = 1;
                length = 0;
            }
            else if (!block[i] || length == DIHOS_STREAM_LINE_CAP)
            {
                terminal_error(!block[i] ? "text stream contains a NUL byte" : "text stream line exceeds 64 KiB");
                failed = stop = 1;
            }
            else line[length++] = block[i];
        }
    }
    if (count_only && has_line && filters[0].action != STREAM_WORDS) ++filters[0].seen;
    if (!failed && !stop && length) failed = dihos_stream_line(filters, stages - 1u, line, length, out, &stop) != 0;
    if (!failed && stages > 1u && filters[stages - 2u].action >= STREAM_LINES)
    {
        char number[24];
        ksb summary;
        dihos_u64_to_dec(filters[stages - 2u].seen, number, sizeof(number));
        ksb_init(&summary, line, 64u);
        ksb_puts(&summary, "count: ");
        ksb_puts(&summary, number);
        ksb_putc(&summary, '\n');
        failed = dihos_stream_write(out, line, (uint32_t)summary.len);
    }
    if (out) *result = dihos_output_close(out, failed);
    else if (!failed) *result = 0;
done:
    if (line) pmem_free_pages(line, pages);
    kfile_close(&file);
    return 1;
}
