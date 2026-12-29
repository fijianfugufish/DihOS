// Typed SAC pipelines share the normal cooperative script runner. A source
// keeps its cursor. Stateful stages own bounded buffers until stream cleanup.
// Only an explicit capture or collect materialises the output.
enum { VS_RANGE = 1, VS_LIST, VS_TABLE, VS_LINES, VS_DIRECTORY, VS_REPLAY, VS_GENERATOR };
enum { VS_MAP = 1, VS_FILTER, VS_TAKE, VS_SKIP, VS_FIELD, VS_FOLD, VS_DISTINCT, VS_BATCH, VS_FLATTEN };
enum { VS_PRINT, VS_COLLECT, VS_COUNT, VS_SUM, VS_MEAN, VS_MIN, VS_MAX, VS_REDUCE, VS_INSPECT };

#include "dihos_stream_buffers.inc"

static int vs_error(dihos_script_runner *r, const char *why)
{
    script_error(r, why);
    return -1;
}

typedef struct dihos_line_reader
{
    union { KFile file; KDir dir; };
    uint32_t at, length;
    char block[4096], line[DIHOS_SCRIPT_VAR_VALUE_CAP];
} dihos_line_reader;

enum { VS_READER_PAGES = (sizeof(dihos_line_reader) + 4095) / 4096 };

// The root lives in the runner. Allocate children only when a generator
// starts another pipeline. Never put stream state on the kernel stack.
enum { VS_STREAM_PAGES = (sizeof(dihos_value_stream) + 4095) / 4096 };

// Only an intermediate SAC producer needs a continuation. Its storage
// follows the stream in the same allocation. Copy only live entries on yield.
typedef struct dihos_stream_pause
{
    unsigned started, running, pc, loops, function, locals, pages;
    uint32_t deferred;
    dihos_script_var *vars;
    dihos_script_loop_frame *loop;
    dihos_deferred_command *tasks;
} dihos_stream_pause;

enum { VS_PAUSED_PAGES = VS_STREAM_PAGES + 3 };

// Live values, loops and cleanup commands share a small inline area. On
// growth the live frame is still in the runner, so no old data needs copying.
static int vs_save_locals(dihos_script_runner *r, dihos_stream_pause *state,
                          const dihos_script_call_frame *frame, unsigned loops, unsigned tasks)
{
    unsigned bytes = frame->var_count * sizeof(*state->vars) + loops * sizeof(*state->loop)
                     + tasks * sizeof(*state->tasks);
    unsigned capacity = state->pages ? state->pages * 4096 :
                        VS_PAUSED_PAGES * 4096 - sizeof(dihos_value_stream) - sizeof(*state);
    if (bytes > capacity)
    {
        unsigned pages = (bytes + 4095) / 4096;
        void *data = pmem_alloc_pages(pages);
        if (!data) return vs_error(r, "could not grow pipeline frame");
        if (state->pages) pmem_free_pages(state->vars, state->pages);
        state->pages = pages;
        state->vars = data;
    }
    state->locals = frame->var_count;
    state->loops = loops;
    state->deferred = tasks;
    state->loop = (dihos_script_loop_frame *)(state->vars + state->locals);
    state->tasks = (dihos_deferred_command *)(state->loop + loops);
    memcpy(state->vars, frame->vars, state->locals * sizeof(*state->vars));
    return 0;
}

static int vs_drain_paused(dihos_script_runner *r, dihos_value_stream *s)
{
    int failed = 0;
    for (; s; s = s->upstream)
        if (s->pause && sac_run_deferred(r, 0, s->pause->tasks, &s->pause->deferred)) failed = 1;
    return failed;
}

static void vs_release(dihos_value_stream *s)
{
    if (s->upstream)
    {
        vs_release(s->upstream);
        pmem_free_pages(s->upstream, s->upstream->pause ? VS_PAUSED_PAGES : VS_STREAM_PAGES);
        s->upstream = 0;
    }
    for (unsigned i = 0; i < s->stages; ++i)
    {
        dihos_stream_stage *stage = s->stage + i;
        if (stage->buffer) pmem_free_pages(stage->buffer, vs_buffer_pages(stage->action));
        stage->buffer = 0;
    }
    if (s->pause && s->pause->pages) pmem_free_pages(s->pause->vars, s->pause->pages);
    if (s->replay.data)
    {
        pmem_free_pages(s->replay.data, DIHOS_SHELL_CAPTURE_CAP / 4096u);
        s->replay.data = 0;
    }
    if (s->writer)
    {
        dihos_stream_output_end(s->writer, 1);
        s->writer = 0;
    }
    if (s->reader)
    {
        if (s->source == VS_DIRECTORY) kdir_close(&s->reader->dir);
        else kfile_close(&s->reader->file);
        pmem_free_pages(s->reader, VS_READER_PAGES);
        s->reader = 0;
    }
    s->active = 0;
}

static dihos_value_stream *vs_current(dihos_script_runner *r)
{
    return r->nested_stream ? r->nested_stream : &r->stream;
}

static dihos_value_stream *vs_running(dihos_script_runner *r)
{
    dihos_value_stream *s = vs_current(r);
    while (s->upstream && s->upstream->pause && s->upstream->pause->running)
        s = s->upstream;
    return s;
}

// Route only errors escaping the stream. Never leave a session redirected
// while another job, a GUI event or the input prompt has control.
static int vs_log_failure(dihos_script_runner *r, unsigned depth, const char *message)
{
    dihos_value_stream *s = vs_current(r);
    while (s->active && s->owner >= depth)
    {
        if (s->log)
        {
            struct dihos_diagnostic_log *previous = r->session->diagnostics;
            r->session->diagnostics = s->log;
            script_source_error(r, script_module_at(r, r->pc), r->pc, message);
            r->session->diagnostics = previous;
            return 1;
        }
        if (s == &r->stream) break;
        s = s->parent ? s->parent : &r->stream;
    }
    return 0;
}

static void vs_pop(dihos_script_runner *r)
{
    dihos_value_stream *s = vs_current(r);
    vs_drain_paused(r, s);
    if (s->log) dihos_stream_log_close(r->session, s->log);
    s->log = 0;
    vs_release(s);
    if (s != &r->stream)
    {
        r->nested_stream = s->parent;
        pmem_free_pages(s, VS_STREAM_PAGES);
    }
}

static void vs_unwind(dihos_script_runner *r, unsigned depth)
{
    while (vs_current(r)->active && vs_current(r)->owner >= depth)
        vs_pop(r);
    // A catch in a consumer may have unwound one or more producers.
    for (dihos_value_stream *s = vs_current(r)->upstream; s && s->pause; s = s->upstream)
        if (s->pause->running && s->owner >= depth)
        {
            s->pause->running = 0;
            s->stopped = 1;
        }
}

// Retained output is a snapshot. Only assemble wrapped text lines on demand.
// Header records describe subsequent rows and never count as stream items.
static int vs_replay_next(sac_parser *p, dihos_value_stream *s, sac_value *item)
{
    dihos_replay_header header;
    const char *data;
    int rc = dihos_replay_next(&s->replay, &s->offset, &header, &data);
    if (!rc) return 0;
    if (rc < 0) return vs_error(p->runner, "invalid retained output");
    if (header.kind == DIHOS_REPLAY_HEADER)
    {
        if (dihos_replay_cells(&header, data, s->labels))
            return vs_error(p->runner, "invalid retained table header");
        s->columns = header.columns;
        s->right = header.right;
        return 2;
    }
    if (header.kind == DIHOS_REPLAY_ROW)
    {
        const char *cells[DIHOS_TABLE_COLS];
        if (!s->columns || s->columns != header.columns || dihos_replay_cells(&header, data, cells))
            return vs_error(p->runner, "invalid retained table row");
        *item = sac_row_value(p, s->labels, cells, s->columns, s->right, header.types);
        return p->error ? vs_error(p->runner, p->error) : 1;
    }
    unsigned used = 0;
    for (;;)
    {
        if (header.kind != DIHOS_REPLAY_TEXT || header.bytes >= sizeof(s->input) - used)
            return vs_error(p->runner, "invalid or oversized retained line");
        memcpy(s->input + used, data, header.bytes);
        used += header.bytes;
        if (!header.continued) break;
        if (dihos_replay_next(&s->replay, &s->offset, &header, &data) != 1)
            return vs_error(p->runner, "incomplete retained line");
    }
    s->input[used] = 0;
    *item = (sac_value){SAC_STRING, 0, s->input};
    return 1;
}

static int vs_open(dihos_script_runner *r, dihos_value_stream *s)
{
    char path[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (!s->input[0] || dihos_path_resolve_raw(r->session->cwd, s->input, path, sizeof(path), raw, sizeof(raw)))
        return vs_error(r, "invalid stream file path");
    dihos_line_reader *reader = pmem_alloc_pages(VS_READER_PAGES);
    if (!reader) return vs_error(r, "could not allocate stream file buffer");
    if (s->source == VS_DIRECTORY ? kdir_open(&reader->dir, raw) : kfile_open(&reader->file, raw, KFILE_READ))
    {
        pmem_free_pages(reader, VS_READER_PAGES);
        return vs_error(r, s->source == VS_DIRECTORY ? "could not open stream directory" : "could not open stream file");
    }
    reader->at = reader->length = 0;
    script_copy(s->input, sizeof(s->input), raw);
    s->reader = reader;
    return 0;
}

static int vs_read_line(dihos_script_runner *r, dihos_line_reader *reader)
{
    unsigned used = 0;
    for (;;)
    {
        if (reader->at == reader->length)
        {
            reader->at = 0;
            if (kfile_read(&reader->file, reader->block, sizeof(reader->block), &reader->length))
                return vs_error(r, "stream file read failed");
            if (!reader->length)
            {
                if (!used) return 0;
                break;
            }
        }
        char c = reader->block[reader->at++];
        if (c == '\n') break;
        if (!c) return vs_error(r, "stream lines expects text, found a zero byte");
        if (used + 1 >= sizeof(reader->line)) return vs_error(r, "stream line exceeds SAC value limit");
        reader->line[used++] = c;
    }
    if (used && reader->line[used - 1] == '\r') --used;
    reader->line[used] = 0;
    return 1;
}

static int vs_word(sac_parser *p, const char *word)
{
    sac_skip(p);
    if (!sac_word(p, word)) return 0;
    sac_skip(p);
    return 1;
}

static int vs_integer(sac_parser *p, double *out)
{
    sac_value value = sac_parse(p, 1, 1);
    if (p->error) return sac_report(p);
    if (value.kind != SAC_INT) return vs_error(p->runner, "stream expected an integer");
    *out = value.number;
    return 0;
}

static int vs_stage(sac_parser *p, dihos_value_stream *s)
{
    if (s->sink) return vs_error(p->runner, "a stream reduction or collect must be last");
    if (vs_word(p, "math"))
    {
        if (vs_word(p, "sum")) s->sink = VS_SUM;
        else if (vs_word(p, "average") || vs_word(p, "mean")) s->sink = VS_MEAN;
        else if (vs_word(p, "min")) s->sink = VS_MIN;
        else if (vs_word(p, "max")) s->sink = VS_MAX;
        else return vs_error(p->runner, "expected math sum, average, min or max");
        return 0;
    }
    if (script_keyword(p->at, "text"))
    {
        if (s->stages == sizeof(s->stage) / sizeof(s->stage[0]))
            return vs_error(p->runner, "stream stage limit reached");
        dihos_stream_stage *stage = &s->stage[s->stages++];
        const char *start = p->at;
        int quoted = 0;
        while (*p->at && (quoted || *p->at != '|'))
        {
            if (*p->at == '\\' && p->at[1]) { p->at += 2; continue; }
            if (*p->at == '"') quoted = !quoted;
            ++p->at;
        }
        size_t bytes = p->at - start;
        memcpy(p->display, start, bytes);
        p->display[bytes] = 0;
        if (dihos_stream_parse_field(p->display, stage))
            return vs_error(p->runner, "expected text field field=N delim=...");
        stage->action = VS_FIELD;
        return 0;
    }
    if (!vs_word(p, "stream")) return vs_error(p->runner, "expected stream, text field or math after pipe");
    if (vs_word(p, "inspect")) { s->sink = VS_INSPECT; return 0; }
    if (vs_word(p, "collect")) { s->sink = VS_COLLECT; return 0; }
    if (vs_word(p, "count")) { s->sink = VS_COUNT; return 0; }
    if (s->stages == sizeof(s->stage) / sizeof(s->stage[0]))
        return vs_error(p->runner, "stream stage limit reached");
    dihos_stream_stage *stage = &s->stage[s->stages++];
    if (vs_word(p, "distinct")) { stage->action = VS_DISTINCT; return 0; }
    if (vs_word(p, "flatten")) { stage->action = VS_FLATTEN; return 0; }
    if (vs_word(p, "batch"))
    {
        double n;
        if (vs_integer(p, &n)) return -1;
        if (n < 1 || n > DIHOS_SCRIPT_VAR_VALUE_CAP / 12)
            return vs_error(p->runner, "batch size must be between 1 and 170");
        stage->remaining = (uint32_t)n;
        stage->action = VS_BATCH;
        return 0;
    }
    if (vs_word(p, "take")) stage->action = VS_TAKE;
    else if (vs_word(p, "skip")) stage->action = VS_SKIP;
    else if (vs_word(p, "map")) stage->action = VS_MAP;
    else if (vs_word(p, "filter")) stage->action = VS_FILTER;
    else if (vs_word(p, "reduce"))
    {
        sac_value seed = sac_parse(p, 1, 1);
        if (p->error) return sac_report(p);
        if (seed.kind == SAC_TABLE || sac_pack(s->output, sizeof(s->output), seed))
            return vs_error(p->runner, "invalid stream reduce seed");
        s->accumulator_kind = seed.kind;
        s->aggregate = seed.number;
        s->sink = VS_REDUCE;
        stage->action = VS_FOLD;
    }
    else return vs_error(p->runner, "unknown stream stage");
    if (stage->action == VS_SKIP || stage->action == VS_TAKE)
    {
        double n;
        if (vs_integer(p, &n)) return -1;
        if (n < 0 || n > UINT32_MAX) return vs_error(p->runner, "invalid stream count");
        stage->remaining = (uint32_t)n;
        if (!n && stage->action == VS_TAKE) s->stopped = 1;
        return 0;
    }
    if (*p->at != '{') return vs_error(p->runner, "expected {item => expression}");
    ++p->at;
    sac_skip(p);
    if (stage->action == VS_FOLD)
    {
        if (!sac_name(p, s->accumulator_name) || !script_var_declaration_valid(s->accumulator_name))
            return vs_error(p->runner, "expected accumulator name");
        sac_skip(p);
        if (*p->at != ',') return vs_error(p->runner, "expected {accumulator, item => expression}");
        ++p->at;
        sac_skip(p);
    }
    if (!sac_name(p, stage->parameter) || !script_var_declaration_valid(stage->parameter) ||
        (stage->action == VS_FOLD && !strcmp(s->accumulator_name, stage->parameter)))
        return vs_error(p->runner, "invalid stream parameter");
    sac_skip(p);
    if (strncmp(p->at, "=>", 2)) return vs_error(p->runner, "expected => in stream lambda");
    p->at += 2;
    stage->body = (unsigned)(p->at - s->line);
    // Validate even when the source is empty. Never evaluate a skipped body.
    sac_parse(p, 1, 0);
    if (p->error) return sac_report(p);
    if (*p->at != '}') return vs_error(p->runner, "expected } after stream lambda");
    ++p->at;
    sac_skip(p);
    return 0;
}

static int vs_files_read(sac_parser *p, dihos_value_stream *s)
{
    int directory = vs_word(p, "list");
    if (!directory && !vs_word(p, "read")) return vs_error(p->runner, "expected files read or list");
    const char *end = script_next_pipe(p->at);
    if (!end) return vs_error(p->runner, "expected pipe after files read");
    unsigned len = (unsigned)(end - p->at);
    memcpy(p->display, p->at, len);
    p->display[len] = 0;
    char expanded[DIHOS_SCRIPT_LINE_CAP], error[128];
    if (script_expand_vars(p->runner, p->display, expanded, sizeof(expanded), error, sizeof(error), 1))
        return vs_error(p->runner, error[0] ? error : "invalid stream file path");
    char *args = expanded, *path = script_next_token(&args);
    if (!path && directory) path = p->runner->session->cwd;
    if (!path || !*path || script_next_token(&args))
        return vs_error(p->runner, directory ? "files list expects at most one path" : "files read expects one path");
    script_copy(s->input, sizeof(s->input), path);
    s->source = directory ? VS_DIRECTORY : VS_LINES;
    p->at = end;
    return 0;
}

static int vs_function(dihos_script_runner *r, const char *start, const char **after)
{
    char name[DIHOS_SCRIPT_FUNC_NAME_CAP];
    if (!script_is_name_start(*start) || script_keyword(start, "stream") ||
        script_keyword(start, "math") || script_keyword(start, "text")) return -1;
    const char *end = start;
    while (script_is_name_char(*end)) ++end;
    if (*end == ':' && script_is_name_start(end[1]))
    {
        ++end;
        while (script_is_name_char(*end)) ++end;
    }
    if ((*end && *end != '|' && !script_is_space(*end)) || (size_t)(end - start) >= sizeof(name)) return -1;
    memcpy(name, start, end - start);
    name[end - start] = 0;
    if (after) *after = end;
    uint8_t module = script_module_at(r, r->pc);
    char *member = strchr(name, ':');
    if (!member) return script_find_function_by_name(r, name, module);
    *member++ = 0;
    int import = script_import_index(r, module, name);
    if (import < 0) return -1;
    return script_find_function_by_name(r, member, r->imports[import].target);
}

static int vs_source(dihos_script_runner *r, const char *line)
{
    if (script_stream_source(line)) return 1;
    if (!r->function_count || (!script_keyword(line, "files") && *line != '^')) return 0;
    while ((line = script_next_pipe(line)) != 0)
    {
        ++line;
        while (script_is_space(*line)) ++line;
        if (vs_function(r, line, 0) >= 0) return 1;
    }
    return 0;
}

// Keep the original source and transformations as a pull cursor. Only the
// function's yield statements advance the downstream half of the pipeline.
static int vs_bind_input(sac_parser *p, dihos_value_stream *s, int index, const char *args, int producer)
{
    dihos_script_runner *r = p->runner;
    const char *end = script_next_pipe(args);
    if (!end) end = args + strlen(args);
    if ((size_t)(end - args) >= sizeof(p->display)) return vs_error(r, "stage arguments too long");
    memcpy(p->display, args, end - args);
    p->display[end - args] = 0;
    char expanded[DIHOS_SCRIPT_LINE_CAP], error[128], *argv[DIHOS_SCRIPT_FUNC_MAX_ARGS];
    if (script_expand_vars(r, p->display, expanded, sizeof(expanded), error, sizeof(error), 1))
        return vs_error(r, error[0] ? error : "invalid function arguments");
    unsigned count = 0;
    char *cursor = expanded, *arg;
    while ((arg = script_next_token(&cursor)) != 0)
    {
        if (count == DIHOS_SCRIPT_FUNC_MAX_ARGS) return vs_error(r, "too many stage arguments");
        argv[count++] = arg;
    }
    unsigned depth = r->call_depth + 1;
    for (dihos_value_stream *prev = s->upstream; prev && prev->pause; prev = prev->upstream) ++depth;
    if (depth + (producer >= 0) > DIHOS_SCRIPT_MAX_CALL_DEPTH)
        return vs_error(r, "pipeline function depth limit reached");
    dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
    if (producer >= 0 && frame->var_count < r->functions[producer].arg_count &&
        !r->functions[producer].defaults[frame->var_count])
        return vs_error(r, "missing producer argument");
    dihos_value_stream *input = pmem_alloc_pages(producer >= 0 ? VS_PAUSED_PAGES : VS_STREAM_PAGES);
    if (!input) return vs_error(r, "could not allocate stream input");
    *input = *s;
    input->parent = 0;
    s->upstream = input;
    if (producer >= 0)
    {
        input->pause = (dihos_stream_pause *)(input + 1);
        dihos_stream_pause *state = input->pause;
        memset(state, 0, sizeof(*state));
        state->function = producer;
        state->vars = (dihos_script_var *)(state + 1);
        if (vs_save_locals(r, state, frame, 0, 0)) return -1;
    }
    if (sac_bind_shell_args(r, index, argv, count)) return -1;
    s->source = VS_GENERATOR;
    s->stages = s->stopped = 0;
    memset(s->stage, 0, sizeof(s->stage));
    p->at = end;
    return 0;
}

static int vs_prepare(dihos_script_runner *r, dihos_value_stream *s, const char *line,
                      int substitute, unsigned resume_pc)
{
    s->owner = r->call_depth;
    s->start_pc = r->pc;
    s->resume_pc = resume_pc;
    s->substitute = substitute;
    script_copy(s->line, sizeof(s->line), line);
    // Operators inside lambdas, parentheses, literals or strings are data.
    char *destination = 0, *errors = 0, *capture = 0;
    int quoted = 0, append = 0, error_append = 0, nesting = 0;
    for (char *c = s->line; *c; ++c)
    {
        if (*c == '\\' && c[1]) { ++c; continue; }
        if (*c == '"') quoted = !quoted;
        if (quoted) continue;
        if (strchr("({[", *c)) { ++nesting; continue; }
        if (strchr(")}]", *c)) { --nesting; continue; }
        if (nesting) continue;
        if (*c == '|' && c[1] == '&') return vs_error(r, "|& needs a shell text pipeline");
        if (*c == '2' && c[1] == '>' && c != s->line && script_is_space(c[-1]))
        {
            if (substitute || errors) return vs_error(r, "unexpected error redirection");
            error_append = c[2] == '>';
            *c = 0;
            c += 1 + error_append;
            errors = c + 1;
        }
        else if (*c == '>')
        {
            if (substitute || destination || capture) return vs_error(r, "unexpected output redirection");
            append = c[1] == '>';
            *c = 0;
            c += append;
            destination = c + 1;
        }
        else if (*c == '-' && c[1] == '>')
        {
            if (capture || destination) return vs_error(r, "unexpected capture");
            *c++ = 0;
            capture = c + 1;
        }
    }
    if (capture)
    {
        char *target = script_trim(capture);
        if (substitute || !script_var_declaration_valid(target) || strlen(target) >= sizeof(s->target))
            return vs_error(r, substitute ? "a substitution cannot use ->" : "expected an unreserved variable name after ->");
        dihos_script_var *slot = sac_binding(r, target, 1);
        if ((slot && slot->immutable) || dihos_shell_table_row(r->session, target, 0, 0, 0, 0) >= 0)
            return vs_error(r, "stream target is a constant or table");
        script_copy(s->target, sizeof(s->target), target);
    }
    sac_parser p = {.runner = r, .source = s->line, .at = s->line};
    int shorthand = *p.at == '$', generator = -1;
    int file_source = vs_word(&p, "files");
    uint32_t selector = 0;
    if (*p.at == '^')
    {
        ++p.at;
        if (*p.at == '^') { selector = DIHOS_REPLAY_ALL; ++p.at; }
        else if (script_is_digit(*p.at))
        {
            while (script_is_digit(*p.at))
            {
                unsigned digit = (unsigned)(*p.at++ - '0');
                if (selector > (UINT32_MAX - 1u - digit) / 10u)
                    return vs_error(r, "output reference too large");
                selector = selector * 10 + digit;
            }
            if (!selector) return vs_error(r, "output references start at 1");
        }
        else selector = 1;
        s->source = VS_REPLAY;
        sac_skip(&p);
        if (*p.at != '|' && vs_stage(&p, s)) return -1;
    }
    else if (shorthand) ++p.at;
    else if (!file_source && !vs_word(&p, "stream")) return vs_error(r, "expected stream source");
    if (selector)
    {
        if (!r->session->terminal_command || !r->session->io.replay)
            return vs_error(r, "output references require an interactive terminal");
    }
    else if (file_source)
    {
        if (vs_files_read(&p, s)) return -1;
    }
    else if (shorthand || vs_word(&p, "from"))
    {
        sac_skip(&p);
        if (!shorthand && *p.at == '$' && script_is_name_start(p.at[1])) ++p.at;
        sac_value value = sac_parse(&p, 1, 1);
        if (p.error) return sac_report(&p);
        if (value.kind != SAC_LIST && value.kind != SAC_TABLE)
            return vs_error(r, "stream from expects a list or table");
        s->source = value.kind == SAC_LIST ? VS_LIST : VS_TABLE;
        s->length = (uint32_t)value.number;
        if (sac_pack(s->input, sizeof(s->input), value)) return vs_error(r, "stream source too large");
        if (s->source == VS_LIST) s->offset = (unsigned)(sac_records(value) - value.text);
    }
    else if (vs_word(&p, "lines"))
    {
        s->source = VS_LINES;
        sac_value path = sac_parse(&p, 1, 1);
        if (p.error) return sac_report(&p);
        if (path.kind != SAC_STRING || sac_pack(s->input, sizeof(s->input), path))
            return vs_error(r, "stream lines expects a quoted path or string variable");
    }
    else if (vs_word(&p, "range"))
    {
        s->source = VS_RANGE;
        if (vs_integer(&p, &s->current)) return -1;
        if (!vs_word(&p, "to")) return vs_error(r, "expected stream range START to END");
        if (vs_integer(&p, &s->end)) return -1;
        s->step = s->current > s->end ? -1 : 1;
        if (vs_word(&p, "step") && vs_integer(&p, &s->step)) return -1;
        if (!s->step) return vs_error(r, "range step cannot be zero");
    }
    else if (vs_word(&p, "generate"))
    {
        s->source = VS_GENERATOR;
        char name[DIHOS_SCRIPT_FUNC_NAME_CAP];
        if (!sac_name(&p, name)) return vs_error(r, "expected generator function");
        generator = script_find_function_by_name(r, name, script_module_at(r, r->pc));
        if (generator < 0 || r->call_depth >= DIHOS_SCRIPT_MAX_CALL_DEPTH)
            return vs_error(r, "unknown generator or call depth limit");
        dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
        frame->var_count = 0;
        sac_skip(&p);
        if (*p.at != '(') return vs_error(r, "expected generator arguments in parentheses");
        ++p.at;
        sac_skip(&p);
        while (*p.at != ')')
        {
            sac_value arg = sac_parse(&p, 1, 1);
            if (p.error) return sac_report(&p);
            if (sac_parameter(frame, &r->functions[generator], arg))
                return vs_error(r, "generator argument type or count mismatch");
            if (*p.at == ')') break;
            if (*p.at != ',') return vs_error(r, "expected comma or )");
            ++p.at;
            sac_skip(&p);
            if (*p.at == ')') return vs_error(r, "missing generator argument");
        }
        ++p.at;
        sac_skip(&p);
    }
    else return vs_error(r, "start with stream from, lines, range or generate");
    while (*p.at == '|')
    {
        ++p.at;
        sac_skip(&p);
        const char *args;
        int index = vs_function(r, p.at, &args);
        if (index < 0)
        {
            if (vs_stage(&p, s)) return -1;
            continue;
        }
        if (s->sink) return vs_error(r, "function must precede the stream sink");
        if (vs_bind_input(&p, s, index, args, generator)) return -1;
        generator = index;
    }
    if (*p.at) return vs_error(r, "unexpected text after stream stage");
    if (!s->sink && (substitute || s->target[0])) s->sink = VS_COLLECT;
    if (generator >= 0 && r->call_frames[r->call_depth].var_count < r->functions[generator].arg_count &&
        !r->functions[generator].defaults[r->call_frames[r->call_depth].var_count])
        return vs_error(r, "missing generator argument");
    if (destination)
    {
        char error[128];
        if (script_expand_vars(r, script_trim(destination), p.display, sizeof(p.display), error, sizeof(error), 1))
            return vs_error(r, error[0] ? error : "invalid stream destination");
    }
    dihos_value_stream *source = s;
    while (source->upstream) source = source->upstream;
    if (errors)
    {
        char args[DIHOS_SCRIPT_LINE_CAP], error[128];
        if (script_expand_vars(r, script_trim(errors), args, sizeof(args), error, sizeof(error), 1))
            return vs_error(r, error[0] ? error : "invalid diagnostic destination");
        const char *input = source->source == VS_LINES || source->source == VS_DIRECTORY ? source->input : 0;
        s->log = dihos_stream_log_open(r->session, args, error_append, input, destination ? p.display : 0);
        if (!s->log) return vs_error(r, "could not open stream error log");
    }
    if (selector && !s->stopped)
    {
        source->replay.capacity = DIHOS_SHELL_CAPTURE_CAP;
        source->replay.data = pmem_alloc_pages(DIHOS_SHELL_CAPTURE_CAP / 4096u);
        if (!source->replay.data || r->session->io.replay(selector, &source->replay, r->session->io.user))
            return vs_error(r, "referenced output is missing or too large");
    }
    if ((source->source == VS_LINES || source->source == VS_DIRECTORY) && (!s->stopped || destination) && vs_open(r, source)) return -1;
    if (destination)
    {
        s->writer = dihos_stream_output_open(r->session, p.display, append, source->reader ? source->input : 0);
        if (!s->writer) return vs_error(r, "could not open stream destination");
    }
    if (generator >= 0 && !s->stopped && sac_enter(r, generator, "")) return -1;
    s->active = 1;
    return 0;
}

static int vs_start(dihos_script_runner *r, const char *line, int substitute, unsigned resume_pc)
{
    dihos_value_stream *s = vs_current(r);
    if (s->active)
    {
        // Depth increases strictly, so the call-depth limit also bounds nesting.
        if (r->call_depth <= s->owner) return vs_error(r, "stream already active in this frame");
        s = pmem_alloc_pages(VS_STREAM_PAGES);
        if (!s) return vs_error(r, "could not allocate nested stream");
        memset(s, 0, sizeof(*s));
        s->parent = r->nested_stream;
        r->nested_stream = s;
    }
    else memset(s, 0, sizeof(*s));
    if (!vs_prepare(r, s, line, substitute, resume_pc)) return 0;
    if (s->log) s->active = 1;
    else vs_pop(r);
    return -1;
}

static int vs_output(dihos_script_runner *r, const char *text)
{
    if (!vs_current(r)->writer) dihos_shell_session_print(r->session, text);
    else if (dihos_stream_output_line(vs_current(r)->writer, text))
        return vs_error(r, "stream write failed");
    return 0;
}

static int vs_emit(sac_parser *p, dihos_value_stream *s, sac_value item, sac_value *feed, unsigned start)
{
    dihos_script_runner *r = p->runner;
    for (unsigned i = start; i < s->stages; ++i)
    {
        dihos_stream_stage *stage = &s->stage[i];
        if (stage->action == VS_DISTINCT || stage->action == VS_BATCH || stage->action == VS_FLATTEN)
        {
            dihos_stage_buffer *b = vs_buffer(stage);
            if (!b) return vs_error(r, "could not allocate stream stage storage");
            if (stage->action == VS_DISTINCT)
            {
                int first = vs_first(b, item);
                if (first < 0) return vs_error(r, "stream distinct exceeds 4096 keys or 256 KiB");
                if (!first) return 0;
            }
            else if (stage->action == VS_FLATTEN)
            {
                if (item.kind != SAC_LIST) return vs_error(r, "stream flatten expects a list per item");
                if (sac_pack(b->data, DIHOS_SCRIPT_VAR_VALUE_CAP, item)) return vs_error(r, "list too large to flatten");
                b->used = (unsigned)(sac_records(item) - item.text);
                b->count = (unsigned)item.number;
                return 0;
            }
            else
            {
                unsigned mark = p->used;
                if (sac_append_record(p, "", item) || p->used - mark > DIHOS_SCRIPT_VAR_VALUE_CAP - b->used)
                    return vs_error(r, "stream batch too large, use a smaller batch");
                memcpy(b->data + b->used, p->strings + mark, p->used - mark);
                b->used += p->used - mark;
                ++b->count;
                return 0;
            }
        }
        else if (stage->action == VS_FIELD)
        {
            if (item.kind != SAC_STRING) return vs_error(r, "text field expects strings");
            uint32_t first, width;
            if (!dihos_stream_get_field(stage, item.text, &first, &width)) return 0;
            if (width >= sizeof(p->strings) - p->used) return vs_error(r, "stream field too large");
            char *dest = p->strings + p->used;
            memcpy(dest, item.text + first, width);
            dest[width] = 0;
            p->used += width + 1;
            item = (sac_value){SAC_STRING, 0, dest};
        }
        else if (stage->action == VS_SKIP)
        {
            if (stage->remaining) { --stage->remaining; return 0; }
        }
        else if (stage->action == VS_TAKE)
        {
            if (!--stage->remaining) { s->stopped = 1; s->cutoff = i + 1; }
        }
        else
        {
            sac_parameter_scope scope = {.name = stage->parameter, .item = item};
            p->source = s->line;
            p->at = s->line + stage->body;
            sac_parameter_scope acc = {.name = s->accumulator_name,
                                       .item = {s->accumulator_kind, s->aggregate, s->output}};
            if (stage->action == VS_FOLD) scope.outer = &acc;
            p->parameter = &scope;
            unsigned mark = p->used;
            sac_value v = sac_parse(p, 1, 1);
            p->parameter = 0;
            if (p->error) return sac_report(p);
            if (stage->action == VS_FOLD)
            {
                if (v.kind == SAC_TABLE || sac_pack(p->display, sizeof(p->display), v))
                    return vs_error(r, "stream reduction result too large");
                size_t bytes = sac_collection(v.kind) ? sac_payload_size(v) : strlen(p->display) + 1;
                memcpy(s->output, p->display, bytes);
                s->aggregate = v.number;
                s->accumulator_kind = v.kind;
                ++s->emitted;
                return 0;
            }
            if (stage->action == VS_MAP) item = v;
            else
            {
                p->used = mark;
                if (!sac_truth(v)) return 0;
            }
        }
    }
    if (feed) { *feed = item; return 1; }
    if (s->sink == VS_PRINT)
    {
        if (sac_pack(p->display, sizeof(p->display), item)) return vs_error(r, "stream item too large");
        if (vs_output(r, p->display)) return -1;
    }
    else if (s->sink == VS_COLLECT)
    {
        // Temporarily use the arena tail for the packed record. The caller
        // discards all per-item scratch immediately after this stage.
        unsigned mark = p->used;
        if (sac_append_record(p, "", item) || p->used - mark > sizeof(s->output) - s->collected)
            return vs_error(r, "stream capture too large, use stream take or a reduction");
        memcpy(s->output + s->collected, p->strings + mark, p->used - mark);
        s->collected += p->used - mark;
    }
    else if (s->sink == VS_INSPECT) ++s->observed[item.kind];
    else if (s->sink != VS_COUNT)
    {
        double x = item.number;
        if (item.kind == SAC_STRING)
        {
            if (script_parse_double(item.text, &x) || !(x >= -1e12 && x <= 1e12))
                return vs_error(r, "non-numeric item in math reduction");
        }
        else if (item.kind != SAC_INT && item.kind != SAC_FLOAT)
            return vs_error(r, "expected numbers in math reduction");
        if (s->sink == VS_MEAN) s->aggregate += (x - s->aggregate) / (s->emitted + 1);
        else if (s->sink == VS_SUM) s->aggregate += x;
        else if (!s->emitted || (s->sink == VS_MIN ? x < s->aggregate : x > s->aggregate))
            s->aggregate = x;
    }
    ++s->emitted;
    return 0;
}

static int vs_finish(sac_parser *p, dihos_value_stream *s)
{
    dihos_script_runner *r = p->runner;
    r->pc = s->start_pc;
    sac_value result = {0};
    if (s->sink == VS_COLLECT)
    {
        memcpy(p->strings, s->output, s->collected);
        p->used = s->collected;
        result = sac_finish_collection(p, 0, s->emitted, 0);
    }
    else if (s->sink == VS_INSPECT) result = vs_inspection(p, s);
    else if (s->sink == VS_REDUCE)
        result = (sac_value){s->accumulator_kind, s->aggregate, s->output};
    else if (s->sink)
    {
        if (!s->emitted && s->sink != VS_COUNT && s->sink != VS_SUM)
            return vs_error(r, "empty stream has no average or extrema");
        result = sac_numeric(p, s->sink == VS_COUNT ? (double)s->emitted : s->aggregate, s->sink == VS_MEAN);
    }
    if (p->error) return vs_error(r, p->error);
    if (s->log)
    {
        int rc = dihos_stream_log_close(r->session, s->log);
        s->log = 0;
        if (rc) return vs_error(r, "could not finish stream error log");
    }
    if (s->substitute)
    {
        if (sac_save_operand(r, SAC_COMMAND_RESULT, result)) return vs_error(r, "expression storage limit");
    }
    else if (s->target[0])
    {
        dihos_script_var *slot = sac_binding(r, s->target, 1);
        if (slot && slot->immutable) return vs_error(r, "cannot change a constant");
        if (sac_store(r, s->target, slot, r->scope_at[r->pc], slot ? slot->declared : 0, 0, result))
            return -1;
    }
    else if (s->sink)
    {
        if (sac_pack(p->display, sizeof(p->display), result)) return vs_error(r, "stream result too large");
        if (vs_output(r, p->display)) return -1;
    }
    if (s->writer)
    {
        int rc = dihos_stream_output_end(s->writer, 0);
        s->writer = 0;
        if (rc) return vs_error(r, "could not finish stream output");
    }
    r->pc = s->resume_pc;
    vs_pop(r);
    script_set_status(r, 0);
    return 0;
}

// 0 = EOF, 1 = delivered item, 2 = resume on the next scheduler step.
static int vs_next(sac_parser *p, dihos_value_stream *s, sac_value *feed)
{
    dihos_script_runner *r = p->runner;
    for (unsigned batch = 0; batch < 16; ++batch)
    {
        p->used = p->transforms = 0;
        unsigned ready = vs_pending(s, s->stopped);
        if (ready)
        {
            sac_value next = vs_pull_pending(p, &s->stage[ready - 1]);
            if (p->error) return vs_error(r, p->error);
            int rc = vs_emit(p, s, next, feed, ready);
            if (rc) return rc;
            continue;
        }
        if (s->stopped) return 0;
        if (s->source == VS_GENERATOR && s->pause) return 2;
        if (s->source == VS_GENERATOR ||
            (s->source == VS_RANGE ? (s->step > 0 ? s->current > s->end : s->current < s->end)
                                    : (s->source == VS_LIST || s->source == VS_TABLE) && s->index == s->length))
        { s->stopped = 1; continue; }
        sac_value item;
        if (s->source == VS_RANGE)
        {
            item = (sac_value){SAC_INT, s->current, 0};
            s->current += s->step;
        }
        else if (s->source == VS_REPLAY)
        {
            int read = vs_replay_next(p, s, &item);
            if (read < 0) return -1;
            if (!read) { s->stopped = 1; continue; }
            if (read == 2) continue;
        }
        else if (s->source == VS_DIRECTORY)
        {
            kdirent entry;
            int read = kdir_next(&s->reader->dir, &entry);
            if (read < 0) return vs_error(r, "could not read stream directory");
            if (!read) { s->stopped = 1; continue; }
            char bytes[24];
            script_u64_to_dec(entry.is_dir ? 0 : entry.size, bytes, sizeof(bytes));
            const char *keys[] = {"Type", "Bytes", "Name"};
            const char *values[] = {entry.is_dir ? "Dir" : "File", bytes, entry.name};
            item = sac_row_value(p, keys, values, 3, 2, 0);
            if (p->error) return vs_error(r, p->error);
        }
        else if (s->source == VS_LINES)
        {
            int read = vs_read_line(r, s->reader);
            if (read < 0) return -1;
            if (!read) { s->stopped = 1; continue; }
            item = (sac_value){SAC_STRING, 0, s->reader->line};
        }
        else if (s->source == VS_LIST)
        {
            const char *cursor = s->input + s->offset, *key;
            item = sac_next_record(&cursor, &key);
            s->offset = (unsigned)(cursor - s->input);
        }
        else
        {
            item = sac_table_item(p, s->input, s->index + 1);
            if (p->error) return vs_error(r, p->error);
        }
        ++s->index;
        int rc = vs_emit(p, s, item, feed, 0);
        if (rc) return rc;
    }
    return 2;
}

static int vs_step(dihos_script_runner *r)
{
    dihos_value_stream *s = vs_current(r);
    sac_parser p = {.runner = r, .source = s->line, .at = s->line};
    r->pc = s->start_pc;
    int rc = vs_next(&p, s, 0);
    if (!rc && vs_drain_paused(r, s)) return vs_error(r, "deferred command failed");
    if (!rc) return vs_finish(&p, s);
    return rc < 0 ? -1 : 0;
}

// The consumer remains at its for header until its producer yields or
// returns. Ordinary calls and nested pipelines can use the free frames.
static int vs_resume(dihos_script_runner *r, dihos_value_stream *s)
{
    dihos_stream_pause *state = s->pause;
    if (r->call_depth >= DIHOS_SCRIPT_MAX_CALL_DEPTH ||
        r->loop_depth + state->loops > DIHOS_SCRIPT_MAX_LOOPS ||
        r->deferred_count + state->deferred > 32)
        return vs_error(r, "cannot resume pipeline within script limits");
    s->owner = r->call_depth;
    dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
    frame->var_count = state->locals;
    memcpy(frame->vars, state->vars, state->locals * sizeof(*state->vars));
    if (!state->started)
    {
        if (sac_enter(r, state->function, "")) return -1;
        state->started = 1;
    }
    else
    {
        frame->function_index = state->function;
        frame->expression_call = 0;
        frame->expression_base = r->expression_used;
        frame->return_target[0] = 0;
        frame->return_pc = r->pc + 1;
        frame->loop_depth_base = r->loop_depth;
        memcpy(r->loop_frames + r->loop_depth, state->loop, state->loops * sizeof(state->loop[0]));
        r->loop_depth += state->loops;
        memcpy(r->deferred + r->deferred_count, state->tasks, state->deferred * sizeof(state->tasks[0]));
        r->deferred_count += state->deferred;
        state->deferred = 0;
        ++r->call_depth;
        r->pc = state->pc;
    }
    state->running = 1;
    return 0;
}

static int vs_deliver(dihos_script_runner *r, dihos_value_stream *s, sac_value item)
{
    dihos_stream_pause *state = s->pause;
    dihos_script_call_frame *frame = script_current_frame(r);
    unsigned base = r->deferred_count;
    while (base && r->deferred[base - 1].depth == r->call_depth) --base;
    if (vs_save_locals(r, state, frame, r->loop_depth - frame->loop_depth_base, r->deferred_count - base))
        return -1;
    state->pc = r->pc + 1;
    r->loop_depth = frame->loop_depth_base;
    memcpy(state->loop, r->loop_frames + r->loop_depth, state->loops * sizeof(state->loop[0]));
    r->deferred_count = base;
    memcpy(state->tasks, r->deferred + r->deferred_count, state->deferred * sizeof(state->tasks[0]));
    state->running = 0;
    --r->call_depth;
    r->pc = frame->return_pc - 1;
    r->expression_used = frame->expression_base;
    dihos_script_loop_frame *top = script_top_loop(r);
    if (!top || top->for_list_mode != 2 || top->start_line != r->pc)
        return vs_error(r, "missing pipeline consumer");
    if (sac_store(r, top->for_var, 0, (uint16_t)(r->pc + 1), 0, 0, item))
        return vs_error(r, "cannot store stdin item");
    ++r->pc;
    return 0;
}

static int vs_for_next(dihos_script_runner *r, dihos_script_loop_frame *top)
{
    dihos_value_stream *input = vs_running(r)->upstream;
    if (input->pause && !input->stopped && !vs_pending(input, 0)) return vs_resume(r, input);
    sac_parser p = {.runner = r, .source = input->line, .at = input->line};
    sac_value item;
    unsigned depth = r->call_depth;
    r->call_depth = vs_current(r)->owner;
    int rc = vs_next(&p, input, &item);
    r->call_depth = depth;
    if (rc < 0) { input->stopped = 1; return -1; }
    if (rc == 2) return 0;
    if (!rc)
    {
        r->pc = top->end_line + 1;
        script_pop_loop(r);
        return 0;
    }
    if (sac_store(r, top->for_var, 0, (uint16_t)(r->pc + 1), 0, 0, item))
        return vs_error(r, "cannot store stdin item");
    ++r->pc;
    return 0;
}

static int vs_yield(dihos_script_runner *r, const char *line)
{
    dihos_value_stream *root = vs_current(r), *s = vs_running(r);
    if (!root->active || s->source != VS_GENERATOR || r->call_depth != s->owner + 1)
        return vs_error(r, "yield requires a piped function or stream generate");
    sac_parser p = {.runner = r, .source = line, .at = line + 5, .calls = 1};
    unsigned ready = vs_pending(s, 0);
    sac_value value = ready ? vs_pull_pending(&p, &s->stage[ready - 1]) : sac_expression(&p);
    if (p.error) return sac_report(&p);
    // A generator supplies the item. A lambda resolves names in its caller.
    p.calls = 0;
    unsigned depth = r->call_depth;
    r->call_depth = root->owner;
    sac_value item;
    int rc = vs_emit(&p, s, value, s->pause ? &item : 0, ready);
    r->call_depth = depth;
    if (rc == 1) return vs_deliver(r, s, item);
    if (rc)
    {
        // A downstream error belongs to the pipeline's caller. Do not let a
        // catch around yield resume a consumer whose state is already invalid.
        unsigned loop_base = r->call_frames[root->owner].loop_depth_base;
        sac_drain_deferred(r, root->owner + 1);
        r->call_depth = root->owner;
        r->loop_depth = loop_base;
        r->pc = s->start_pc;
        return -1;
    }
    if (vs_pending(s, 0)) return 0;
    if (s->stopped) return sac_return(r, line, "");
    ++r->pc;
    return 0;
}
