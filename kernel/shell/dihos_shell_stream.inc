enum { DIHOS_STREAM_LINE_CAP = 65536, DIHOS_STREAM_BLOCK = 4096 };
enum { STREAM_MATCH, STREAM_HEAD, STREAM_FIELD, STREAM_LINES, STREAM_WORDS, STREAM_CHARS, STREAM_SUM };

typedef struct dihos_stream_filter
{
    int action;
    const char *needle;
    uint64_t seen;
    uint32_t remaining;
    uint8_t folded, invert, number, spaces;
    uint32_t field, width, places;
    int64_t sum;
} dihos_stream_filter;

static const char *dihos_stream_option(const char *word, const char *key)
{
    const size_t len = strlen(key);
    return !strncmp(word, key, len) && word[len] == '=' ? word + len + 1u : 0;
}

static int dihos_stream_filter_init(dihos_stream_filter *filter, const dihos_token *tokens,
                                    uint32_t start, uint32_t end, int last)
{
    if (last && end - start == 2 && !strcmp(tokens[start].text, "math") &&
        !strcmp(tokens[start + 1].text, "sum"))
    {
        filter->action = STREAM_SUM;
        return 1;
    }
    if (end - start < 2u || strcmp(tokens[start].text, "text")) return 0;
    // Let the regular argument parser handle quoted option-like data.
    for (unsigned i = start + 2; i < end; ++i)
        if (tokens[i].literal && (strchr(tokens[i].text, '=') || tokens[i].text[0] == '-')) return 0;
    const char *action = tokens[start + 1u].text;
    if (!strcmp(action, "field"))
    {
        const char *field = 0, *delimiter = ",";
        for (uint32_t i = start + 2; i < end; ++i)
        {
            const char *word = tokens[i].text, *value;
            if ((value = dihos_stream_option(word, "field"))) field = value;
            else if ((value = dihos_stream_option(word, "delim"))) delimiter = value;
            else if (!field && !strchr(word, '=')) field = word;
            else return 0;
        }
        if (!field || dihos_parse_u32(field, &filter->field) || !filter->field) return 0;
        filter->action = STREAM_FIELD;
        filter->spaces = !strcmp(delimiter, "space");
        if (!strcmp(delimiter, "tab")) delimiter = "\t";
        else if (!strncmp(delimiter, "literal:", 8)) delimiter += 8;
        filter->needle = delimiter;
        filter->width = (uint32_t)strlen(delimiter);
        return filter->width && !strchr(delimiter, '\n') && !strchr(delimiter, '\r');
    }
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
        case STREAM_FIELD:
        {
            uint32_t first, width;
            if (length && line[length-1] == '\r') --length;
            if (!dihos_pick_field(line, 0, length, filter->field, filter->spaces,
                                  filter->needle, filter->width, &first, &width)) return 0;
            memmove(line, line + first, width);
            line[length = width] = 0;
            break;
        }
        case STREAM_SUM:
        {
            ++filter->seen;
            while (length && dihos_is_space(*line)) { ++line; --length; }
            while (length && dihos_is_space(line[length-1])) --length;
            if (!length) return 0;
            line[length] = 0;
            unsigned places = dihos_decimal_places(line);
            if (places > 6) { terminal_error("Use at most six decimal places."); return -1; }
            while (filter->places < places)
            {
                if (__builtin_mul_overflow(filter->sum, (int64_t)10, &filter->sum))
                {
                    terminal_error("Scaled sum exceeds signed 64-bit range.");
                    return -1;
                }
                ++filter->places;
            }
            int64_t number;
            if (dihos_scaled_integer(line, length, filter->places, &number))
            {
                char at[24];
                dihos_u64_to_dec(filter->seen, at, sizeof(at));
                dihos_error3("Expected a number on line ", at, ".");
                return -1;
            }
            if (__builtin_add_overflow(filter->sum, number, &filter->sum))
            {
                terminal_error("The total exceeds the signed 64-bit range.");
                return -1;
            }
            return 0;
        }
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
                                     uint32_t stages, const char *redirect, int append, int override, const char *target, int *result)
{
    if ((stages < 2u && !redirect) || ends[0] - starts[0] != 3u ||
        strcmp(tokens[starts[0]].text, "files") || strcmp(tokens[starts[0] + 1u].text, "read") ||
        tokens[starts[0] + 2u].type != DIHOS_TOK_WORD || strchr(tokens[starts[0] + 2u].text, '=')) return 0;
    dihos_stream_filter filters[DIHOS_SHELL_PIPELINE_MAX] = {{0}};
    for (uint32_t i = 1; i < stages; ++i)
        if (!dihos_stream_filter_init(&filters[i - 1u], tokens, starts[i], ends[i], i + 1u == stages)) return 0;

    if (target && (stages < 2 || filters[stages - 2].action < STREAM_LINES)) return 0;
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
    const int count_only = stages == 2u && filters[0].action >= STREAM_LINES && filters[0].action != STREAM_SUM;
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
        char number[32];
        dihos_stream_filter *last = &filters[stages - 2];
        ksb summary;
        ksb_init(&summary, line, 64u);
        if (last->action == STREAM_SUM)
        {
            uint64_t n = last->sum < 0 ? 0u - (uint64_t)last->sum : (uint64_t)last->sum;
            unsigned scale = 1;
            for (unsigned i = 0; i < last->places; ++i) scale *= 10;
            if (last->sum < 0) ksb_putc(&summary, '-');
            dihos_u64_to_dec(n / scale, number, sizeof(number));
            ksb_puts(&summary, number);
            if (n % scale) ksb_putc(&summary, '.');
            while (n % scale)
            {
                scale /= 10;
                ksb_putc(&summary, (char)('0' + n / scale % 10));
            }
            dihos_copy_trunc(number, sizeof(number), line);
        }
        else
        {
            dihos_u64_to_dec(last->seen, number, sizeof(number));
            ksb_puts(&summary, "count: ");
            ksb_puts(&summary, number);
        }
        ksb_putc(&summary, '\n');
        if (target)
        {
            failed = dihos_script_capture(G_shell.script_runner, target, number, DIHOS_CAPTURE_NUMBER);
            if (failed) terminal_error("Cannot store the count in that binding.");
        }
        else failed = dihos_stream_write(out, line, (uint32_t)summary.len);
    }
    if (out) *result = dihos_output_close(out, failed);
    else if (!failed) *result = 0;
done:
    if (line) pmem_free_pages(line, pages);
    kfile_close(&file);
    return 1;
}

// Typed streams use the same option and delimiter rules as files read.
int dihos_stream_parse_field(char *command, dihos_stream_stage *stage)
{
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0;
    dihos_stream_filter field = {0};
    if (dihos_tokenize(command, tokens, &count) || count < 3) return -1;
    for (unsigned i = 0; i < count; ++i)
        if (tokens[i].type != DIHOS_TOK_WORD) return -1;
    if (strcmp(tokens[0].text, "text") || strcmp(tokens[1].text, "field") ||
        !dihos_stream_filter_init(&field, tokens, 0, count, 0) ||
        field.width >= sizeof(stage->parameter)) return -1;
    stage->remaining = field.field;
    stage->spaces = field.spaces;
    memcpy(stage->parameter, field.needle, field.width + 1);
    return 0;
}

int dihos_stream_get_field(const dihos_stream_stage *stage, const char *line,
                           uint32_t *first, uint32_t *width)
{
    return dihos_pick_field(line, 0, (uint32_t)strlen(line), stage->remaining, stage->spaces,
                            stage->parameter, (uint32_t)strlen(stage->parameter), first, width);
}

// A cooperative producer can outlive the current shell dispatch. Keep the
// owning session and a write buffer until the consumer commits or cancels.
typedef struct dihos_stream_writer
{
    dihos_shell_session *session;
    dihos_output_file file;
    uint32_t used;
    char block[4096];
} dihos_stream_writer;

enum { DIHOS_WRITER_PAGES = (sizeof(dihos_stream_writer) + 4095) / 4096 };

static char *dihos_destination_args(char *args, int *override)
{
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0;
    if (dihos_tokenize(args, tokens, &count) || !count || count > 2 ||
        tokens[0].type != DIHOS_TOK_WORD || !*tokens[0].text ||
        (count == 2 && (tokens[1].type != DIHOS_TOK_WORD || tokens[1].literal ||
                       strcmp(tokens[1].text, "unsafe=yes")))) return 0;
    *override = count == 2;
    return tokens[0].text;
}

dihos_diagnostic_log *dihos_stream_log_open(dihos_shell_session *session, char *args, int append,
                                             const char *input, const char *output)
{
    int override, other;
    char *path = dihos_destination_args(args, &override);
    char copy[DIHOS_SCRIPT_LINE_CAP], *destination = 0;
    if (output)
    {
        dihos_copy_trunc(copy, sizeof(copy), output);
        destination = dihos_destination_args(copy, &other);
        if (!destination) return 0;
    }
    if (!path) return 0;
    dihos_shell_session *previous = dihos_shell_enter(session);
    dihos_diagnostic_log *log = dihos_diagnostic_open(path, append, override, destination, input);
    dihos_shell_leave(previous);
    return log;
}

int dihos_stream_log_close(dihos_shell_session *session, dihos_diagnostic_log *log)
{
    dihos_shell_session *previous = dihos_shell_enter(session);
    int rc = dihos_diagnostic_close(log);
    dihos_shell_leave(previous);
    return rc;
}

dihos_stream_writer *dihos_stream_output_open(dihos_shell_session *session, char *args,
                                              int append, const char *source)
{
    int override;
    char *path = dihos_destination_args(args, &override);
    if (!path) return 0;
    dihos_stream_writer *writer = pmem_alloc_pages(DIHOS_WRITER_PAGES);
    if (!writer) return 0;
    dihos_shell_session *previous = dihos_shell_enter(session);
    int rc = dihos_output_open(&writer->file, path, append, override, source);
    dihos_shell_leave(previous);
    if (rc)
    {
        pmem_free_pages(writer, DIHOS_WRITER_PAGES);
        return 0;
    }
    writer->session = session;
    writer->used = 0;
    return writer;
}

int dihos_stream_output_line(dihos_stream_writer *writer, const char *text)
{
    uint32_t length = (uint32_t)strlen(text);
    if (length >= sizeof(writer->block)) return -1;
    if (writer->used + length + 1 > sizeof(writer->block))
    {
        if (dihos_output_write(&writer->file, writer->block, writer->used)) return -1;
        writer->used = 0;
    }
    memcpy(writer->block + writer->used, text, length);
    writer->used += length;
    writer->block[writer->used++] = '\n';
    return 0;
}

int dihos_stream_output_end(dihos_stream_writer *writer, int abort)
{
    dihos_shell_session *previous = dihos_shell_enter(writer->session);
    int failed = abort || dihos_output_write(&writer->file, writer->block, writer->used);
    int rc = dihos_output_close_impl(&writer->file, failed, abort);
    dihos_shell_leave(previous);
    pmem_free_pages(writer, DIHOS_WRITER_PAGES);
    return rc;
}
