// Bounded precedence parser shared by SAC statements and shell interpolation.
// Values borrow variable strings or storage in the parser until the statement commits.
typedef struct sac_value
{
    int kind;
    double number;
    const char *text;
} sac_value;

typedef struct sac_parameter_scope
{
    const char *name;
    sac_value item;
    struct sac_parameter_scope *outer;
} sac_parameter_scope;

typedef struct sac_parser
{
    dihos_script_runner *runner;
    dihos_shell_session *session;
    const char *source, *at, *error, *error_at, *base_result;
    sac_parameter_scope *parameter;
    unsigned depth, used, transforms;
    int calls;
    unsigned argument_count;
    sac_value arguments[DIHOS_SCRIPT_FUNC_MAX_ARGS];
    char display[DIHOS_SCRIPT_VAR_VALUE_CAP];
    char strings[DIHOS_SCRIPT_LINE_CAP * 2];
} sac_parser;

static int sac_is_code(const char *s)
{
    return script_keyword(s, "yield") || script_stream_source(s) || script_keyword(s, "switch") || script_keyword(s, "case") ||
           script_keyword(s, "for") || script_keyword(s, "assert") || script_keyword(s, "throw") ||
           script_keyword(s, "return") || script_keyword(s, "let") || script_keyword(s, "const") || script_assignment_op(s) ||
           script_keyword(s, "if") || script_keyword(s, "else if") || script_keyword(s, "while");
}

static void sac_skip(sac_parser *p)
{
    while (script_is_space(*p->at)) ++p->at;
}

static sac_value sac_fail(sac_parser *p, const char *why)
{
    if (!p->error)
    {
        p->error = why;
        p->error_at = p->at;
    }
    return (sac_value){0};
}

static void sac_diagnostic(sac_parser *p, char *out, unsigned cap)
{
    char col[16];
    ksb b;
    uint32_t column = (uint32_t)(p->error_at - p->source) + 1;
    if (p->runner && p->runner->pc < p->runner->line_count)
    {
        const char *raw = p->runner->lines[p->runner->pc], *start = raw;
        while (script_is_space(*start)) ++start;
        if (*p->source && !strncmp(start, p->source, strlen(p->source)))
            column += (uint32_t)(start - raw);
    }
    script_u32_to_dec(column, col, sizeof(col));
    ksb_init(&b, out, cap);
    ksb_puts(&b, "column ");
    ksb_puts(&b, col);
    ksb_puts(&b, ": ");
    ksb_puts(&b, p->error);
}

static int sac_report(sac_parser *p)
{
    if (p->runner->pending_function || p->runner->pending_command[0]) return -1;
    char message[128];
    sac_diagnostic(p, message, sizeof(message));
    script_error(p->runner, message);
    return -1;
}

static int sac_word(sac_parser *p, const char *word)
{
    size_t n = strlen(word);
    if (strncmp(p->at, word, n) || script_is_name_char(p->at[n])) return 0;
    p->at += n;
    return 1;
}

static int sac_name(sac_parser *p, char *name)
{
    unsigned n = 0;
    if (!script_is_name_start(*p->at)) return 0;
    while (script_is_name_char(*p->at))
    {
        if (n + 1 >= DIHOS_SCRIPT_VAR_NAME_CAP) return 0;
        name[n++] = *p->at++;
    }
    name[n] = 0;
    return 1;
}

static dihos_script_var *sac_binding(dihos_script_runner *runner, const char *name, int local_only)
{
    dihos_script_call_frame *f = script_current_frame(runner);
    if (f)
    {
        int i = script_find_var_in_list(f->vars, f->var_count, name);
        if (i >= 0 || local_only) return i < 0 ? 0 : &f->vars[i];
    }
    int i = script_find_var_in_list(runner->vars, runner->var_count, name);
    return i < 0 ? 0 : &runner->vars[i];
}

static dihos_script_var *sac_resolve(sac_parser *p, const char *name)
{
    if (p->runner) return sac_binding(p->runner, name, 0);
    if (!p->session || !p->session->io.variables) return 0;
    uint32_t *count = 0;
    dihos_script_var *vars = p->session->io.variables(&count, p->session->io.user);
    int i = count ? script_find_var_in_list(vars, *count, name) : -1;
    return i < 0 ? 0 : &vars[i];
}

static sac_value sac_read(const dihos_script_var *v)
{
    return (sac_value){v->kind, v->number, v->value};
}

static sac_value sac_operand(sac_parser *p, sac_value value);

static sac_value sac_resolve_value(sac_parser *p, const char *name)
{
    for (sac_parameter_scope *scope = p->parameter; scope; scope = scope->outer)
        if (!strcmp(scope->name, name)) return scope->item;
    dihos_script_var *slot = sac_resolve(p, name);
    return sac_operand(p, slot ? sac_read(slot) : (sac_value){0});
}

static int sac_truth(sac_value v)
{
    return v.kind == SAC_STRING ? v.text[0] != 0 : v.number != 0;
}

static void sac_print(ksb *b, sac_value v)
{
    char text[64];
    if (v.kind == SAC_STRING || v.kind == SAC_LIST || v.kind == SAC_DICT || v.kind == SAC_TABLE) ksb_puts(b, v.text);
    else if (v.kind == SAC_BOOL) ksb_puts(b, v.number ? "true" : "false");
    else if (v.kind == SAC_NULL) ksb_puts(b, "null");
    else
    {
        script_double_to_text(v.number, text, sizeof(text));
        ksb_puts(b, text);
    }
}

static sac_value sac_numeric(sac_parser *p, double n, int floating)
{
    // The current shell decimal formatter has this range. Never silently clamp.
    if (!(n >= -1e12 && n <= 1e12)) return sac_fail(p, "number outside supported range");
    return (sac_value){floating || (double)(int64_t)n != n ? SAC_FLOAT : SAC_INT, n, 0};
}

static sac_value sac_parse(sac_parser *p, int min, int run);

#include "dihos_values.inc"

// A suspended expression is parsed again on return. Replay earlier reads and
// calls in evaluation order, including reads of globals changed by the callee.
// Each frame owns a suffix of the journal. No pointers into parser scratch
// survive a step. Scalars require only a small header.
typedef struct sac_saved_operand
{
    double number;
    uint16_t bytes, tag;
    uint8_t kind;
} sac_saved_operand;

static int sac_save_operand(dihos_script_runner *r, unsigned tag, sac_value v)
{
    unsigned bytes = v.kind == SAC_STRING || v.kind == SAC_TABLE || sac_collection(v.kind)
                     ? sac_payload_size(v) : 0;
    sac_saved_operand record = {v.number, (uint16_t)bytes, (uint16_t)tag, (uint8_t)v.kind};
    if (sizeof(record) + bytes > sizeof(r->expression_data) - r->expression_used) return -1;
    char *dest = r->expression_data + r->expression_used;
    if (bytes) memmove(dest + sizeof(record), v.text, bytes);
    memcpy(dest, &record, sizeof(record));
    r->expression_used += sizeof(record) + bytes;
    r->expression_cursor = r->expression_used;
    return 0;
}

static sac_value sac_restore_operand(sac_parser *p, unsigned tag)
{
    dihos_script_runner *r = p->runner;
    const char *src = r->expression_data + r->expression_cursor;
    sac_saved_operand record;
    memcpy(&record, src, sizeof(record));
    if (record.tag != tag) return sac_fail(p, "expression changed while suspended");
    r->expression_cursor += sizeof(record) + record.bytes;
    return (sac_value){record.kind, record.number, record.bytes ? src + sizeof(record) : 0};
}

static sac_value sac_operand(sac_parser *p, sac_value value)
{
    dihos_script_runner *r = p->runner;
    if (!p->calls || !r) return value;
    if (r->expression_cursor < r->expression_used) return sac_restore_operand(p, 0);
    if (sac_save_operand(r, 0, value)) return sac_fail(p, "expression storage limit");
    return value;
}

static sac_value sac_user_expression(sac_parser *p, const char *name, int run);

static sac_value sac_string(sac_parser *p, int run)
{
    unsigned start = p->used;
    if (start >= sizeof(p->strings)) return sac_fail(p, "string too long");
    ++p->at;
    while (*p->at && *p->at != '"' && !p->error)
    {
        char c = *p->at++;
        if (c == '\\')
        {
            if (!*p->at) return sac_fail(p, "unfinished escape");
            c = *p->at++;
            if (c == 'n') c = '\n';
            if (c == 't') c = '\t';
        }
        else if (c == '$' && *p->at == '$') ++p->at;
        else if (c == '$')
        {
            unsigned mark = p->used;
            if (mark >= sizeof(p->strings)) return sac_fail(p, "string too long");
            sac_value v = {0};
            if (*p->at == '{')
            {
                ++p->at;
                v = sac_parse(p, 1, run);
                sac_skip(p);
                if (*p->at != '}') return sac_fail(p, "expected }");
                ++p->at;
            }
            else
            {
                char name[DIHOS_SCRIPT_VAR_NAME_CAP];
                if (!sac_name(p, name)) return sac_fail(p, "expected variable after $");
                if (run)
                {
                    v = sac_resolve_value(p, name);
                    if (!v.kind) return sac_fail(p, "undefined variable in string");
                    if (sac_collection(v.kind) || v.kind == SAC_TABLE)
                        v = sac_access(p, v, run);
                }
            }
            if (p->error) return v;
            if (!run) { p->used = mark; continue; }
            if (v.kind == SAC_STRING || sac_collection(v.kind))
            {
                unsigned n = (unsigned)strlen(v.text);
                if (mark + n >= sizeof(p->strings)) return sac_fail(p, "string too long");
                // Nested string results can overlap their destination.
                for (unsigned i = 0; i < n; ++i) p->strings[mark + i] = v.text[i];
                p->used = mark + n;
            }
            else
            {
                ksb b;
                ksb_init(&b, p->strings + mark, sizeof(p->strings) - mark);
                sac_print(&b, v);
                if (b.overflow) return sac_fail(p, "string too long");
                p->used = mark + (unsigned)b.len;
            }
            continue;
        }
        if (p->used + 1 >= sizeof(p->strings)) return sac_fail(p, "string too long");
        p->strings[p->used++] = c;
    }
    if (*p->at != '"') return sac_fail(p, "unterminated string");
    ++p->at;
    if (p->used >= sizeof(p->strings)) return sac_fail(p, "string too long");
    p->strings[p->used++] = 0;
    return (sac_value){SAC_STRING, 0, p->strings + start};
}

static int sac_math_arity(const char *name);
static sac_value sac_real_power(sac_parser *p, double x, double y);
static sac_value sac_math_call(sac_parser *, const char *, int);

static int sac_transform_name(const char *name)
{
    return !strcmp(name, "map") || !strcmp(name, "filter");
}

// Evaluate the body once per item. Each iteration retains only its committed
// record. Empty lists and short circuits still parse the body for syntax.
static sac_value sac_transform(sac_parser *p, int filter, int run)
{
    ++p->at;
    sac_value input = sac_parse(p, 1, run);
    if (p->error) return input;
    if (run && input.kind != SAC_LIST) return sac_fail(p, "expected list");
    if (*p->at != ',') return sac_fail(p, "expected lambda argument");
    ++p->at;
    sac_skip(p);
    if (*p->at != '{') return sac_fail(p, "expected {item => expression}");
    ++p->at;
    sac_skip(p);
    char name[DIHOS_SCRIPT_VAR_NAME_CAP];
    if (!sac_name(p, name) || !script_var_declaration_valid(name))
        return sac_fail(p, "invalid lambda parameter");
    sac_skip(p);
    if (strncmp(p->at, "=>", 2)) return sac_fail(p, "expected =>");
    const char *body = p->at + 2;
    unsigned start = p->used, count = 0, length = run ? (unsigned)input.number : 0;
    const char *cursor = run ? sac_records(input) : 0;
    sac_parameter_scope scope = {.name = name, .outer = p->parameter};
    for (unsigned i = 0; i < length || !i; ++i)
    {
        const char *key;
        if (length) scope.item = sac_next_record(&cursor, &key);
        if (++p->transforms > 1024) return sac_fail(p, "list transformation limit");
        p->at = body;
        unsigned mark = p->used;
        p->parameter = &scope;
        sac_value result = sac_parse(p, 1, length != 0);
        p->parameter = scope.outer;
        if (p->error) return result;
        if (*p->at != '}') return sac_fail(p, "expected } after lambda");
        p->used = mark;
        if (!length || (filter && !sac_truth(result))) continue;
        if (sac_append_record(p, "", filter ? scope.item : result))
            return sac_fail(p, "result list too large");
        ++count;
    }
    ++p->at;
    sac_skip(p);
    if (*p->at != ')') return sac_fail(p, "expected ) after lambda");
    ++p->at;
    return run ? sac_finish_collection(p, start, count, 0) : (sac_value){0};
}

enum { SAC_COMMAND_RESULT = 65535 };

// Match the closing parenthesis before expanding any shell data. The step
// loop executes the pipeline after the parser has unwound its native stack.
static sac_value sac_substitution(sac_parser *p, int run)
{
    const char *start = p->at + 2;
    p->at = start;
    unsigned nesting = 1;
    int quoted = 0;
    while (*p->at)
    {
        char c = *p->at++;
        if (c == '\\' && *p->at) { ++p->at; continue; }
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '(') ++nesting;
        if (c == ')' && !--nesting) break;
    }
    if (nesting) return sac_fail(p, "expected ) after pipeline");
    size_t length = (size_t)(p->at - start - 1);
    if (!length || length >= DIHOS_SCRIPT_LINE_CAP) return sac_fail(p, "invalid pipeline length");
    if (!run) return (sac_value){0};
    dihos_script_runner *r = p->runner;
    if (!r || !p->calls) return sac_fail(p, "command substitution requires a script expression");
    if (r->expression_cursor < r->expression_used)
        return sac_restore_operand(p, SAC_COMMAND_RESULT);
    memcpy(r->pending_command, start, length);
    r->pending_command[length] = 0;
    return sac_fail(p, "pipeline suspended");
}

static sac_value sac_atom(sac_parser *p, int run)
{
    sac_skip(p);
    char c = *p->at;
    if (c == '[' || c == '{') return sac_literal(p, run);
    if (c == '$' && p->at[1] == '(') return sac_substitution(p, run);
    if (c == '$') return sac_fail(p, "remove $ before a variable in an expression");
    if (c == '"') return sac_string(p, run);
    if (c == '(')
    {
        ++p->at;
        sac_value v = sac_parse(p, 1, run);
        sac_skip(p);
        if (*p->at != ')') return sac_fail(p, "expected )");
        ++p->at;
        return v;
    }
    if (c == '+' || c == '-')
    {
        ++p->at;
        sac_value v = sac_parse(p, 7, run);
        if (run && v.kind != SAC_INT && v.kind != SAC_FLOAT) return sac_fail(p, "expected number");
        if (c == '-') v.number = -v.number;
        return v;
    }
    if (sac_word(p, "not"))
    {
        sac_value v = sac_parse(p, 3, run);
        return (sac_value){SAC_BOOL, !sac_truth(v), 0};
    }
    if (script_is_digit(c) || c == '.')
    {
        char buf[80];
        const char *first = p->at;
        int dot = 0;
        if (c == '0' && (p->at[1] == 'b' || p->at[1] == 'B')) p->at += 2;
        while (script_is_digit(*p->at) || *p->at == '.')
            if (*p->at++ == '.') dot = 1;
        if (*p->at == 'e' || *p->at == 'E')
        {
            dot = 1;
            ++p->at;
            if (*p->at == '-' || *p->at == '+') ++p->at;
            if (!script_is_digit(*p->at)) return sac_fail(p, "expected exponent digits");
            while (script_is_digit(*p->at)) ++p->at;
        }
        unsigned n = (unsigned)(p->at - first);
        if (n >= sizeof(buf)) return sac_fail(p, "numeric literal too long");
        memcpy(buf, first, n);
        buf[n] = 0;
        double value;
        if (script_parse_double(buf, &value)) return sac_fail(p, "invalid number");
        return sac_numeric(p, value, dot);
    }
    char name[DIHOS_SCRIPT_VAR_NAME_CAP];
    int runtime = c == '%';
    if (runtime) ++p->at;
    if (!sac_name(p, name)) return sac_fail(p, "expected expression");
    if (runtime)
    {
        if (*p->at != '%') return sac_fail(p, "expected closing %");
        ++p->at;
        if (!run) return (sac_value){0};
        char *text = p->strings + p->used;
        if (sizeof(p->strings) - p->used < DIHOS_SCRIPT_VAR_VALUE_CAP ||
            script_runtime_value(p->runner, name, text, DIHOS_SCRIPT_VAR_VALUE_CAP))
            return sac_fail(p, "invalid runtime value");
        p->used += (unsigned)strlen(text) + 1;
        double n;
        if (!script_parse_double(text, &n)) return sac_operand(p, sac_numeric(p, n, 0));
        return sac_operand(p, (sac_value){SAC_STRING, 0, text});
    }
    if (*p->at == '(' && sac_transform_name(name)) return sac_transform(p, !strcmp(name, "filter"), run);
    if (*p->at == '(' && sac_math_arity(name)) return sac_math_call(p, name, run);
    if (*p->at == '(' || *p->at == ':') return sac_user_expression(p, name, run);
    if (!run) return (sac_value){0};
    if (!strcmp(name, "true") || !strcmp(name, "false"))
        return (sac_value){SAC_BOOL, name[0] == 't', 0};
    if (!strcmp(name, "null")) return (sac_value){SAC_NULL, 0, 0};
    sac_value local = sac_resolve_value(p, name);
    if (local.kind) return local;
    if (!strcmp(name, "pi")) return sac_numeric(p, 3.141592653589793, 1);
    if (!strcmp(name, "e")) return sac_numeric(p, 2.718281828459045, 1);
    if (!strcmp(name, "tau")) return sac_numeric(p, 6.283185307179586, 1);
    int rows = dihos_shell_table_row(p->runner ? p->runner->session : p->session, name, 0, 0, 0, 0);
    if (rows >= 0)
    {
        unsigned n = (unsigned)strlen(name) + 1;
        if (n > sizeof(p->strings) - p->used) return sac_fail(p, "expression too large");
        char *key = p->strings + p->used;
        memcpy(key, name, n);
        p->used += n;
        return (sac_value){SAC_TABLE, rows, key};
    }
    p->at -= strlen(name);
    return sac_fail(p, "undefined variable (quote literal strings)");
}

enum sac_op { OP_OR, OP_AND, OP_EQ, OP_NE, OP_LE, OP_GE, OP_LT, OP_GT, OP_IN,
              OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POWER };
static const struct { const char *token; int precedence; } sac_ops[] = {
    {"or",1}, {"and",2}, {"==",3}, {"!=",3}, {"<=",3}, {">=",3}, {"<",3}, {">",3}, {"in",3},
    {"+",5}, {"-",5}, {"*",6}, {"/",6}, {"%",6}, {"^",8}
};

static sac_value sac_apply(sac_parser *p, int op, sac_value a, sac_value b)
{
    double x = a.number, y = b.number;
    int floating = a.kind == SAC_FLOAT || b.kind == SAC_FLOAT;
    if (op == OP_AND || op == OP_OR)
        return (sac_value){SAC_BOOL, op == OP_AND ? sac_truth(a) && sac_truth(b) :
                                                   sac_truth(a) || sac_truth(b), 0};
    if (op <= OP_GT)
    {
        if (sac_collection(a.kind) || sac_collection(b.kind)) return sac_fail(p, "compare collection items explicitly");
        int comparable = a.kind == b.kind || (a.kind <= SAC_FLOAT && b.kind <= SAC_FLOAT);
        if (!comparable && op > OP_NE) return sac_fail(p, "incompatible comparison");
        int cmp = !comparable ? 1 : a.kind == SAC_STRING ? strcmp(a.text, b.text) : (x > y) - (x < y);
        int yes = op == OP_EQ ? cmp == 0 : op == OP_NE ? cmp != 0 : op == OP_LE ? cmp <= 0 :
                  op == OP_GE ? cmp >= 0 : op == OP_LT ? cmp < 0 : cmp > 0;
        return (sac_value){SAC_BOOL, yes, 0};
    }
    if (op == OP_ADD && a.kind == SAC_STRING && b.kind == SAC_STRING)
    {
        char *start = p->strings + p->used;
        ksb out;
        ksb_init(&out, start, sizeof(p->strings) - p->used);
        ksb_puts(&out, a.text);
        ksb_puts(&out, b.text);
        if (out.overflow) return sac_fail(p, "string too long");
        p->used += (unsigned)out.len + 1;
        return (sac_value){SAC_STRING, 0, start};
    }
    if (a.kind > SAC_FLOAT || b.kind > SAC_FLOAT) return sac_fail(p, "expected numeric operands");
    if ((op == OP_DIV || op == OP_MOD) && !y) return sac_fail(p, "division by zero");
    switch (op)
    {
        case OP_ADD: return sac_numeric(p, x + y, floating);
        case OP_SUB: return sac_numeric(p, x - y, floating);
        case OP_MUL: return sac_numeric(p, x * y, floating);
        case OP_DIV: return sac_numeric(p, x / y, 1);
        case OP_MOD:
            if (floating) return sac_fail(p, "remainder needs integers");
            return sac_numeric(p, (int64_t)x % (int64_t)y, 0);
        case OP_POWER:
        {
            double result;
            if ((int64_t)y != y) return sac_real_power(p, x, y);
            if (y < -1000000 || y > 1000000 ||
                script_math_pow_int(x, (int)y, &result))
                return sac_fail(p, "invalid integer power");
            return sac_numeric(p, result, floating);
        }
    }
    return sac_fail(p, "invalid operator");
}

#include "dihos_math.inc"

// Keep large scratch buffers out of recursive parser frames.
static __attribute__((noinline)) sac_value sac_membership(sac_parser *p, sac_value a, int run)
{
    char list[DIHOS_SCRIPT_VAR_NAME_CAP], value[DIHOS_SCRIPT_VAR_VALUE_CAP];
    sac_skip(p);
    if (!sac_name(p, list)) return sac_fail(p, "expected list name");
    if (!run) return a;
    uint32_t count;
    if (!p->runner || script_get_list_count(p->runner, list, &count) || count > DIHOS_SCRIPT_MAX_VARS)
        return sac_fail(p, "invalid list");
    ksb out;
    ksb_init(&out, value, sizeof(value));
    sac_print(&out, a);
    a = (sac_value){SAC_BOOL, 0, 0};
    for (uint32_t i = 1; i <= count; ++i)
    {
        const char *item;
        if (script_get_list_item_value(p->runner, list, i, &item))
            return sac_fail(p, "missing list item");
        if (!strcmp(item, value)) { a.number = 1; break; }
    }
    return a;
}

// Short-circuited operands are parsed for syntax but do not resolve names or run operations.
static sac_value sac_parse(sac_parser *p, int min, int run)
{
    if (++p->depth > 32) return sac_fail(p, "expression nesting limit");
    sac_value a = sac_atom(p, run);
    if (!p->error) a = sac_access(p, a, run);
    while (!p->error)
    {
        sac_skip(p);
        int op;
        for (op = 0; op <= OP_POWER; ++op)
        {
            const char *token = sac_ops[op].token;
            size_t n = strlen(token);
            if (!strncmp(p->at, token, n) &&
                (!script_is_name_start(*token) || !script_is_name_char(p->at[n]))) break;
        }
        if (op > OP_POWER || sac_ops[op].precedence < min) break;
        p->at += strlen(sac_ops[op].token);
        if (op == OP_IN)
        {
            a = sac_membership(p, a, run);
            continue;
        }
        int evaluate = run && !(op == OP_AND && !sac_truth(a)) && !(op == OP_OR && sac_truth(a));
        sac_value b = sac_parse(p, sac_ops[op].precedence + (op != OP_POWER), evaluate);
        if (run && !p->error) a = sac_apply(p, op, a, b);
    }
    --p->depth;
    return a;
}

static sac_value sac_expression(sac_parser *p)
{
    sac_value v = sac_parse(p, 1, 1);
    sac_skip(p);
    if (*p->at) sac_fail(p, "unexpected text after expression");
    return v;
}

// A row binding lives only for the expression. Like the calculator, it cannot
// suspend for a user function or command substitution.
int dihos_compute_cell(dihos_shell_session *session, const char *expression, const char **labels,
                       const char **cells, const dihos_replay_header *row, char *output, uint32_t cap, uint8_t *type)
{
    sac_parameter_scope binding = {.name = "row"};
    sac_parser p = {.runner = session->script_runner, .session = session, .parameter = &binding,
                    .source = expression, .at = expression};
    if (!row)
    {
        // An empty table still requires a syntactically valid expression.
        sac_parse(&p, 1, 0);
        sac_skip(&p);
        if (*p.at) sac_fail(&p, "unexpected text after expression");
    }
    else
    {
        binding.item = sac_row_value(&p, labels, cells, row->columns, row->right, row->types);
        if (!p.error)
        {
            sac_value v = sac_expression(&p);
            if (!p.error)
            {
                if (v.kind == SAC_STRING) *type = DIHOS_CELL_TEXT;
                else if (v.kind == SAC_BOOL) *type = DIHOS_CELL_BOOL;
                else if (v.kind == SAC_NULL) *type = DIHOS_CELL_NULL;
                else if (v.kind == SAC_INT || v.kind == SAC_FLOAT) *type = DIHOS_CELL_NUMBER;
                else sac_fail(&p, "computed cells need scalar values");
                if (!p.error)
                {
                    ksb b;
                    ksb_init(&b, output, cap);
                    sac_print(&b, v);
                    if (b.overflow) sac_fail(&p, "computed value too long");
                }
            }
        }
    }
    if (!p.error) return 0;
    sac_diagnostic(&p, output, cap);
    return -1;
}

// Search evaluates numeric operators only. Never resolve names or run shell commands.
int dihos_search_arithmetic(const char *expression,char *output,uint32_t cap)
{
    if(!expression || !output || !cap)return -1;
    int op=0;
    for(unsigned i=0;expression[i];++i){
        char c=expression[i];
        if(i>=39)return -1;
        if(script_is_digit(c) || c==' ' || c=='.' || c=='(' || c==')')continue;
        if(!strchr("+-*/%^",c))return -1;
        op=1;
    }
    if(!op)return -1;
    sac_parser p={.source=expression,.at=expression};
    sac_value v=sac_expression(&p);
    if(p.error || (v.kind!=SAC_INT && v.kind!=SAC_FLOAT))return -1;
    script_double_to_text(v.number,output,cap);
    return 0;
}

int dihos_script_calculate(dihos_shell_session *session, const char *expression, char *output, uint32_t cap, uint8_t *text_result)
{
    sac_parser p = {.runner = session->script_runner, .session = session, .source = expression, .at = expression};
    sac_value value = sac_expression(&p);
    *text_result = !p.error && value.kind == SAC_STRING && value.text == p.base_result;
    if (!p.error && !*text_result && value.kind != SAC_INT && value.kind != SAC_FLOAT)
        sac_fail(&p, "expected a numeric result");
    if (p.error)
    {
        sac_diagnostic(&p, output, cap);
        return -1;
    }
    if (*text_result)
    {
        if (strlen(value.text) >= cap)
        {
            script_copy(output, cap, "calculator result too long");
            return -1;
        }
        script_copy(output, cap, value.text);
    }
    else script_double_to_text(value.number, output, cap);
    return 0;
}

static int script_eval_condition(dihos_script_runner *runner, const char *source, char *condition, int *truth)
{
    // Retain the shell-style path predicates used by the filesystem test suite.
    if (script_keyword(condition, "exists") || script_keyword(condition, "isfile") ||
        script_keyword(condition, "isdir"))
    {
        int exists = script_keyword(condition, "exists");
        char *path = script_trim(condition + (exists ? 6 : script_keyword(condition, "isfile") ? 6 : 5));
        if (!*path) return -1;
        int kind = script_path_kind(runner, script_strip_quotes(path));
        *truth = exists ? kind != 0 : kind == (script_keyword(condition, "isfile") ? 1 : 2);
        return 0;
    }
    sac_parser p = {.runner = runner, .calls = 1, .source = source, .at = condition};
    sac_value v = sac_expression(&p);
    if (p.error) return sac_report(&p);
    *truth = sac_truth(v);
    return 0;
}

// A block owns bindings until control leaves its range, including break and goto.
static void sac_leave_scopes(dihos_script_runner *r)
{
    dihos_script_call_frame *f = script_current_frame(r);
    dihos_script_var *vars = f ? f->vars : r->vars;
    uint32_t *count = f ? &f->var_count : &r->var_count;
    unsigned keep = 0;
    for (unsigned i = 0; i < *count; ++i)
    {
        unsigned start = vars[i].scope;
        if (start && (r->pc < start || r->pc >= r->scope_end[start - 1])) continue;
        if (keep != i) vars[keep] = vars[i];
        ++keep;
    }
    *count = keep;
}

static int sac_store(dihos_script_runner *runner, const char *name, dihos_script_var *slot,
                     uint16_t scope, int type, int immutable, sac_value v)
{
    if (v.kind == SAC_TABLE) return script_error(runner, "use tables show NAME -> copy"), -1;
    if (!sac_compatible(type, v.kind)) return script_error(runner, "assignment type mismatch"), -1;
    char text[DIHOS_SCRIPT_VAR_VALUE_CAP];
    if (sac_pack(text, sizeof(text), v)) return script_error(runner, "value too long"), -1;
    if (!slot)
    {
        dihos_script_call_frame *f = script_current_frame(runner);
        if (f ? f->var_count >= DIHOS_SCRIPT_MAX_LOCAL_VARS : runner->var_count >= DIHOS_SCRIPT_MAX_VARS)
            return script_error(runner, "cannot create binding"), -1;
        slot = f ? &f->vars[f->var_count++] : &runner->vars[runner->var_count++];
        memset(slot, 0, sizeof(*slot));
        script_copy(slot->name, sizeof(slot->name), name);
        slot->scope = scope;
    }
    memcpy(slot->value, text, sac_collection(v.kind) ? sac_payload_size(v) : strlen(text) + 1);
    slot->kind = type ? type : v.kind;
    slot->declared = type;
    slot->immutable = immutable;
    slot->number = v.number;
    return 0;
}

static int sac_type(sac_parser *p)
{
    sac_skip(p);
    if (sac_word(p, "int")) return SAC_INT;
    if (sac_word(p, "float")) return SAC_FLOAT;
    if (sac_word(p, "bool")) return SAC_BOOL;
    if (sac_word(p, "string")) return SAC_STRING;
    if (sac_word(p, "list")) return SAC_LIST;
    if (sac_word(p, "dict")) return SAC_DICT;
    return SAC_AUTO;
}


static int sac_assign(dihos_script_runner *runner, const char *line)
{
    sac_parser p = {.runner = runner, .calls = 1, .source = line, .at = line};
    int immutable = script_keyword(line, "const");
    int declare = immutable || script_keyword(line, "let");
    if (declare) p.at += immutable ? 5 : 3;
    sac_skip(&p);
    char name[DIHOS_SCRIPT_VAR_NAME_CAP];
    if (!sac_name(&p, name) || !script_var_declaration_valid(name) ||
        !strcmp(name, "true") || !strcmp(name, "false") || !strcmp(name, "null"))
        return script_error(runner, "invalid binding name"), -1;
    sac_skip(&p);
    int type = SAC_AUTO;
    if (declare && *p.at == ':')
    {
        ++p.at;
        sac_skip(&p);
        type = sac_type(&p);
        if (!type) return script_error(runner, "unknown binding type"), -1;
        sac_skip(&p);
    }
    dihos_script_var *slot = sac_binding(runner, name, declare);
    uint16_t scope = runner->scope_at[runner->pc];
    if (declare && slot && slot->scope != scope) slot = 0;
    if (slot && slot->immutable) return script_error(runner, "cannot change a constant"), -1;
    if (!slot && !declare) return script_error(runner, "undefined assignment target"), -1;
    if (slot && slot->declared)
    {
        if (type && type != slot->declared) return script_error(runner, "conflicting binding type"), -1;
        type = slot->declared;
    }
    char op = *p.at;
    if (!declare && op != '=') ++p.at;
    if (*p.at != '=') return script_error(runner, "expected = after binding name"), -1;
    ++p.at;
    sac_value v = sac_expression(&p);
    if (!p.error && op != '=')
    {
        for (int i = OP_ADD; i <= OP_POWER; ++i)
            if (*sac_ops[i].token == op) v = sac_apply(&p, i, sac_read(slot), v);
    }
    if (p.error) return sac_report(&p);
    return sac_store(runner, name, slot, scope, type, immutable, v);
}
