#include "shell/dihos_shell.h"

#include "filesystem/dihos_path.h"
#include "system/dihos_time.h"
#include "kwrappers/kfile.h"
#include "kwrappers/string.h"
#include <stdint.h>

enum
{
    SCRIPT_BLOCK_IF = 1,
    SCRIPT_BLOCK_ELSE_IF = 2,
    SCRIPT_BLOCK_ELSE = 3,
    SCRIPT_BLOCK_END = 4,
    SCRIPT_BLOCK_WHILE = 5,
    SCRIPT_BLOCK_FOR = 6,
    SCRIPT_BLOCK_FN = 7
};

enum
{
    SCRIPT_LOOP_WHILE = 1,
    SCRIPT_LOOP_FOR = 2
};

typedef struct script_block_entry
{
    uint8_t kind;
    uint8_t seen_else;
    uint32_t line_index;
    int function_index;
} script_block_entry;

static int script_is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static int script_is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

static int script_is_name_start(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_';
}

static int script_is_name_char(char ch)
{
    return script_is_name_start(ch) || script_is_digit(ch);
}

static char script_lower_ascii(char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return (char)(ch - 'A' + 'a');
    return ch;
}

static int script_text_equals_ci(const char *a, const char *b)
{
    uint32_t i = 0u;

    if (!a || !b)
        return 0;

    while (a[i] && b[i])
    {
        if (script_lower_ascii(a[i]) != script_lower_ascii(b[i]))
            return 0;
        ++i;
    }

    return a[i] == 0 && b[i] == 0;
}

static int script_parse_bool_literal(const char *text, int *out)
{
    if (!text || !out)
        return -1;

    if (script_text_equals_ci(text, "true"))
    {
        *out = 1;
        return 0;
    }

    if (script_text_equals_ci(text, "false"))
    {
        *out = 0;
        return 0;
    }

    return -1;
}

static int script_parse_binary_i32(const char *text, int *out)
{
    int sign = 1;
    uint32_t i = 0u;
    uint32_t value = 0u;

    if (!text || !out)
        return -1;

    if (text[i] == '-')
    {
        sign = -1;
        ++i;
    }
    else if (text[i] == '+')
    {
        ++i;
    }

    if (text[i] != '0' || (text[i + 1u] != 'b' && text[i + 1u] != 'B'))
        return -1;
    i += 2u;
    if (!text[i])
        return -1;

    for (; text[i]; ++i)
    {
        if (text[i] != '0' && text[i] != '1')
            return -1;
        value = (value << 1u) | (uint32_t)(text[i] - '0');
    }

    if (sign < 0)
        *out = -(int)value;
    else
        *out = (int)value;
    return 0;
}

static void script_copy(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;

    if (!dst || cap == 0u)
        return;

    if (!src)
        src = "";

    while (src[i] && i + 1u < cap)
    {
        dst[i] = src[i];
        ++i;
    }

    dst[i] = 0;
}

static char *script_trim(char *text)
{
    uint32_t len = 0u;

    if (!text)
        return text;

    while (script_is_space(*text))
        ++text;

    len = (uint32_t)strlen(text);
    while (len > 0u && script_is_space(text[len - 1u]))
        text[--len] = 0;

    return text;
}

static int script_module_word(const char *line)
{
    const char *p = line;
    while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
           (*p >= '0' && *p <= '9') || *p == '_') ++p;
    return p > line && *p == ':';
}

static int script_keyword(const char *line, const char *keyword)
{
    uint32_t len = (uint32_t)strlen(keyword);

    if (!line || strncmp(line, keyword, len) != 0)
        return 0;

    return line[len] == 0 || script_is_space(line[len]);
}

int dihos_script_is_statement(const char *line)
{
    static const char *const statements[] = {
        "if", "else", "end", "while", "for", "fn", "continue", "break", "return",
        "include", "let", "unset", "goto", "call", "exit", "input", "wait", "list", "title",
        "add", "sub", "mul", "div", "pow", "mod", "rand", "seed", "pick",
        "and", "nand", "or", "xor", "nor", "not", "band", "bnand", "bor",
        "bxor", "bnor", "bnot", "shl", "shr", "rol", "ror", "cmp", "eq",
        "neq", "lt", "lte", "gt", "gte", "abs"
    };
    while (script_is_space(*line)) ++line;
    if (*line == '#' || *line == ':' || script_module_word(line)) return 1;
    for (uint32_t i = 0; i < sizeof(statements) / sizeof(*statements); ++i)
        if (script_keyword(line, statements[i])) return 1;
    return 0;
}

static void script_u32_to_dec(uint32_t value, char *out, uint32_t cap)
{
    char tmp[16];
    uint32_t len = 0u;
    uint32_t i = 0u;

    if (!out || cap == 0u)
        return;

    if (value == 0u)
    {
        if (cap > 1u)
        {
            out[0] = '0';
            out[1] = 0;
        }
        else
        {
            out[0] = 0;
        }
        return;
    }

    while (value && len < sizeof(tmp))
    {
        tmp[len++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    while (len > 0u && i + 1u < cap)
        out[i++] = tmp[--len];
    out[i] = 0;
}

static void script_u64_to_dec(uint64_t value, char *out, uint32_t cap)
{
    char tmp[32];
    uint32_t len = 0u;
    uint32_t i = 0u;

    if (!out || cap == 0u)
        return;

    if (value == 0u)
    {
        if (cap > 1u)
        {
            out[0] = '0';
            out[1] = 0;
        }
        else
        {
            out[0] = 0;
        }
        return;
    }

    while (value && len < sizeof(tmp))
    {
        tmp[len++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    while (len > 0u && i + 1u < cap)
        out[i++] = tmp[--len];
    out[i] = 0;
}

static void script_i32_to_dec(int value, char *out, uint32_t cap)
{
    uint32_t magnitude = 0u;

    if (!out || cap == 0u)
        return;

    if (value < 0)
    {
        out[0] = '-';
        if (cap <= 1u)
            return;
        magnitude = (uint32_t)(-(value + 1)) + 1u;
        script_u32_to_dec(magnitude, out + 1u, cap - 1u);
        return;
    }

    script_u32_to_dec((uint32_t)value, out, cap);
}

static int script_parse_i32(const char *text, int *out)
{
    int sign = 1;
    int value = 0;
    uint32_t i = 0u;

    if (!text || !text[0] || !out)
        return -1;

    if (script_parse_bool_literal(text, out) == 0)
        return 0;
    if (script_parse_binary_i32(text, out) == 0)
        return 0;

    if (text[0] == '-')
    {
        sign = -1;
        i = 1u;
        if (!text[i])
            return -1;
    }
    else if (text[0] == '+')
    {
        i = 1u;
        if (!text[i])
            return -1;
    }

    for (; text[i]; ++i)
    {
        if (!script_is_digit(text[i]))
            return -1;
        value = (value * 10) + (int)(text[i] - '0');
    }

    *out = value * sign;
    return 0;
}

static int script_parse_double(const char *text, double *out)
{
    uint32_t i = 0u;
    int sign = 1;
    int saw_digit = 0;
    double value = 0.0;
    double place = 0.1;

    if (!text || !text[0] || !out)
        return -1;

    {
        int bool_value = 0;
        if (script_parse_bool_literal(text, &bool_value) == 0)
        {
            *out = (double)bool_value;
            return 0;
        }
    }

    {
        int binary_value = 0;
        if (script_parse_binary_i32(text, &binary_value) == 0)
        {
            *out = (double)binary_value;
            return 0;
        }
    }

    if (text[i] == '-')
    {
        sign = -1;
        ++i;
    }
    else if (text[i] == '+')
    {
        ++i;
    }

    while (script_is_digit(text[i]))
    {
        saw_digit = 1;
        value = (value * 10.0) + (double)(text[i] - '0');
        ++i;
    }

    if (text[i] == '.')
    {
        ++i;
        while (script_is_digit(text[i]))
        {
            saw_digit = 1;
            value += (double)(text[i] - '0') * place;
            place *= 0.1;
            ++i;
        }
    }

    if (!saw_digit || text[i] != 0)
        return -1;

    *out = (double)sign * value;
    return 0;
}

static void script_double_to_text(double value, char *out, uint32_t cap)
{
    char int_buf[32];
    char frac_buf[8];
    uint64_t scaled = 0u;
    uint64_t int_part = 0u;
    uint32_t frac_part = 0u;
    uint32_t frac_len = 6u;
    uint32_t i = 0u;
    int negative = 0;
    ksb b;

    if (!out || cap == 0u)
        return;

    if (value < 0.0)
    {
        negative = 1;
        value = -value;
    }

    if (value > 1000000000000.0)
        value = 1000000000000.0;

    scaled = (uint64_t)(value * 1000000.0 + 0.5);
    int_part = scaled / 1000000u;
    frac_part = (uint32_t)(scaled % 1000000u);
    script_u64_to_dec(int_part, int_buf, sizeof(int_buf));

    ksb_init(&b, out, cap);
    if (negative && (int_part != 0u || frac_part != 0u))
        ksb_putc(&b, '-');
    ksb_puts(&b, int_buf);

    if (frac_part == 0u)
        return;

    frac_buf[6] = 0;
    for (i = 0u; i < 6u; ++i)
    {
        uint32_t place = 1u;
        uint32_t digit = 0u;
        uint32_t idx = 5u - i;

        while (idx > 0u)
        {
            place *= 10u;
            --idx;
        }
        digit = frac_part / place;
        frac_part %= place;
        frac_buf[i] = (char)('0' + digit);
    }

    while (frac_len > 0u && frac_buf[frac_len - 1u] == '0')
        --frac_len;

    ksb_putc(&b, '.');
    for (i = 0u; i < frac_len; ++i)
        ksb_putc(&b, frac_buf[i]);
}

static uint32_t script_seed_mix(uint32_t seed)
{
    uint32_t x = seed;

    if (x == 0u)
        x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (x == 0u)
        x = 0x6D2B79F5u;
    return x;
}

static void script_rng_seed(dihos_script_runner *runner, uint32_t seed)
{
    if (!runner)
        return;

    if (seed == 0u)
        seed = (uint32_t)dihos_time_ticks();
    if (seed == 0u)
        seed = 0xA1C3E5F7u;

    runner->rng_state = script_seed_mix(seed);
    runner->rng_seeded = 1u;
}

static uint32_t script_rng_next(dihos_script_runner *runner)
{
    uint32_t x = 0u;

    if (!runner)
        return 0u;
    if (!runner->rng_seeded || runner->rng_state == 0u)
        script_rng_seed(runner, (uint32_t)dihos_time_ticks());

    x = runner->rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (x == 0u)
        x = 0x6D2B79F5u;

    runner->rng_state = x;
    return x;
}

static uint32_t script_rng_bounded(dihos_script_runner *runner, uint32_t bound)
{
    uint64_t limit = 0u;
    uint32_t value = 0u;

    if (!runner || bound == 0u)
        return 0u;

    limit = (0x100000000ULL / (uint64_t)bound) * (uint64_t)bound;
    do
    {
        value = script_rng_next(runner);
    } while ((uint64_t)value >= limit);

    return (uint32_t)((uint64_t)value % (uint64_t)bound);
}

static int script_name_valid(const char *name)
{
    uint32_t i = 0u;

    if (!name || !script_is_name_start(name[0]))
        return 0;

    for (i = 1u; name[i]; ++i)
        if (!script_is_name_char(name[i]))
            return 0;

    return 1;
}

static int script_is_void_name(const char *name)
{
    return script_text_equals_ci(name, "void");
}

static int script_name_reserved(const char *name)
{
    static const char *reserved[] = {
        "if", "else", "while", "for", "from", "to", "step", "in", "fn", "end",
        "continue", "break", "return", "let", "unset",
        "goto", "call", "exit", "input", "wait", "list", "title", "help",
        "add", "sub", "mul", "div", "pow", "mod",
        "rand", "seed", "pick",
        "and", "nand", "or", "xor", "nor", "not",
        "band", "bnand", "bor", "bxor", "bnor", "bnot", "shl", "shr", "rol", "ror",
        "cmp", "eq", "neq", "lt", "lte", "gt", "gte", "abs",
        "exists", "isfile", "isdir", "true", "false", "void",
        "script", "script_raw", "script_dir", "status", "status_text",
        "stdin", "argc", "cwd", "ticks", "seconds", "fattime", "console"};

    if (!name)
        return 0;

    for (uint32_t i = 0u; i < sizeof(reserved) / sizeof(reserved[0]); ++i)
        if (script_text_equals_ci(name, reserved[i]))
            return 1;

    return 0;
}

static int script_var_target_valid(const char *name)
{
    if (!script_name_valid(name))
        return 0;
    return (!script_name_reserved(name) || script_is_void_name(name)) ? 1 : 0;
}

static int script_var_declaration_valid(const char *name)
{
    return (script_name_valid(name) && !script_name_reserved(name)) ? 1 : 0;
}

static int script_user_var_lookup(dihos_script_runner *runner, const char *name, const char **out_value);
static int script_compare_values(const char *lhs, const char *rhs, int *out_cmp);

static int script_build_list_suffix_name(const char *base, const char *suffix,
                                         char *out, uint32_t out_cap)
{
    ksb b;

    if (!base || !suffix || !out || out_cap == 0u)
        return -1;

    ksb_init(&b, out, out_cap);
    ksb_puts(&b, base);
    ksb_putc(&b, '_');
    ksb_puts(&b, suffix);
    if (b.overflow || !script_name_valid(out))
        return -1;
    return 0;
}

static int script_build_list_index_name(const char *base, uint32_t index,
                                        char *out, uint32_t out_cap)
{
    char idx_text[16];
    script_u32_to_dec(index, idx_text, sizeof(idx_text));
    return script_build_list_suffix_name(base, idx_text, out, out_cap);
}

static int script_get_list_count(dihos_script_runner *runner, const char *list_name, uint32_t *out_count)
{
    char count_name[DIHOS_SCRIPT_VAR_NAME_CAP];
    const char *count_value = 0;
    int parsed = 0;

    if (!runner || !list_name || !out_count)
        return -1;

    if (script_build_list_suffix_name(list_name, "count", count_name, sizeof(count_name)) != 0)
        return -1;
    if (script_user_var_lookup(runner, count_name, &count_value) != 0)
        return -1;
    if (script_parse_i32(count_value, &parsed) != 0 || parsed < 0)
        return -1;

    *out_count = (uint32_t)parsed;
    return 0;
}

static int script_get_list_item_value(dihos_script_runner *runner, const char *list_name,
                                      uint32_t index, const char **out_value)
{
    char item_name[DIHOS_SCRIPT_VAR_NAME_CAP];

    if (!runner || !list_name || !out_value)
        return -1;
    if (script_build_list_index_name(list_name, index, item_name, sizeof(item_name)) != 0)
        return -1;
    if (script_user_var_lookup(runner, item_name, out_value) != 0)
        return -1;
    return 0;
}

static dihos_script_call_frame *script_current_frame(dihos_script_runner *runner)
{
    if (!runner || runner->call_depth == 0u)
        return 0;
    return &runner->call_frames[runner->call_depth - 1u];
}

static int script_find_var_in_list(const dihos_script_var *vars, uint32_t count, const char *name)
{
    uint32_t i = 0u;

    if (!vars || !name)
        return -1;

    for (i = 0u; i < count; ++i)
    {
        if (strcmp(vars[i].name, name) == 0)
            return (int)i;
    }

    return -1;
}

static int script_set_var_in_list(dihos_script_var *vars, uint32_t *count, uint32_t cap,
                                  const char *name, const char *value)
{
    int idx = -1;

    if (!vars || !count || !script_name_valid(name))
        return -1;

    idx = script_find_var_in_list(vars, *count, name);
    if (idx < 0)
    {
        if (*count >= cap)
            return -1;
        idx = (int)(*count);
        (*count)++;
        script_copy(vars[idx].name, sizeof(vars[idx].name), name);
    }

    script_copy(vars[idx].value, sizeof(vars[idx].value), value ? value : "");
    return 0;
}

static void script_unset_var_in_list(dihos_script_var *vars, uint32_t *count, const char *name)
{
    int idx = -1;

    if (!vars || !count || !name)
        return;

    idx = script_find_var_in_list(vars, *count, name);
    if (idx < 0)
        return;

    for (uint32_t i = (uint32_t)idx + 1u; i < *count; ++i)
        vars[i - 1u] = vars[i];
    (*count)--;
}

static int script_user_var_lookup(dihos_script_runner *runner, const char *name, const char **out_value)
{
    dihos_script_call_frame *frame = 0;
    int idx = -1;

    if (out_value)
        *out_value = "";
    if (!runner || !name || !out_value)
        return -1;

    frame = script_current_frame(runner);
    if (frame)
    {
        idx = script_find_var_in_list(frame->vars, frame->var_count, name);
        if (idx >= 0)
        {
            *out_value = frame->vars[idx].value;
            return 0;
        }
    }

    idx = script_find_var_in_list(runner->vars, runner->var_count, name);
    if (idx >= 0)
    {
        *out_value = runner->vars[idx].value;
        return 0;
    }

    return -1;
}

static uint32_t script_list_line_length(const char *text, uint32_t length)
{
    uint32_t bytes = 0;
    while (bytes < length && text[bytes] != '\n') ++bytes;
    return bytes;
}

int dihos_script_list_command(dihos_shell_session *session, const char *name,
                              const char *text, uint32_t length, int drop)
{
    char count_name[DIHOS_SCRIPT_VAR_NAME_CAP], item_name[DIHOS_SCRIPT_VAR_NAME_CAP];
    if (!script_var_declaration_valid(name) ||
        script_build_list_suffix_name(name, "count", count_name, sizeof(count_name)))
    {
        dihos_shell_session_error(session, "invalid list name");
        return -1;
    }

    dihos_script_runner *runner = session->script_runner;
    dihos_script_call_frame *frame = script_current_frame(runner);
    uint32_t capacity = DIHOS_SCRIPT_MAX_VARS - 6u;
    uint32_t *count = 0;
    dihos_script_var *vars = 0;
    if (frame)
    {
        capacity = DIHOS_SCRIPT_MAX_LOCAL_VARS;
        count = &frame->var_count;
        vars = frame->vars;
        if (!drop && !text && script_find_var_in_list(vars, *count, count_name) < 0)
        {
            count = &runner->var_count;
            vars = runner->vars;
        }
    }
    else if (runner)
    {
        capacity = DIHOS_SCRIPT_MAX_VARS;
        count = &runner->var_count;
        vars = runner->vars;
    }
    else if (session->io.variables)
        vars = session->io.variables(&count, session->io.user);

    if (!vars || !count)
    {
        dihos_shell_session_error(session, "lists require a SAC environment");
        return -1;
    }
    int old_count = 0;
    const int old_slot = script_find_var_in_list(vars, *count, count_name);
    const int valid_old = old_slot >= 0 &&
        !script_parse_i32(vars[old_slot].value, &old_count) &&
        old_count >= 0 && old_count <= (int)DIHOS_SCRIPT_MAX_VARS;
    if (!text)
    {
        if (!valid_old)
        {
            dihos_shell_session_error(session, "list does not exist");
            return -1;
        }
        for (uint32_t i = 1; i <= (uint32_t)old_count; ++i)
        {
            if (script_build_list_index_name(name, i, item_name, sizeof(item_name))) return -1;
            if (drop)
                script_unset_var_in_list(vars, count, item_name);
            else
            {
                const int slot = script_find_var_in_list(vars, *count, item_name);
                dihos_shell_session_print(session, slot < 0 ? "" : vars[slot].value);
            }
        }
        if (drop) script_unset_var_in_list(vars, count, count_name);
        return 0;
    }

    uint32_t items = 0, slots = *count + (old_slot < 0);
    for (uint32_t offset = 0; offset < length;)
    {
        const uint32_t bytes = script_list_line_length(text + offset, length - offset);
        const uint32_t value_bytes = bytes - (bytes && text[offset + bytes - 1u] == '\r');
        if (value_bytes >= DIHOS_SCRIPT_VAR_VALUE_CAP || memchr(text + offset, 0, value_bytes))
        {
            dihos_shell_session_error(session, "list item is too long or contains a NUL byte");
            return -1;
        }
        if (++items >= capacity) goto limit;
        if (script_build_list_index_name(name, items, item_name, sizeof(item_name))) goto limit;
        if (script_find_var_in_list(vars, *count, item_name) < 0) ++slots;
        offset += bytes + (offset + bytes < length);
    }
    if (valid_old)
    {
        for (uint32_t i = items + 1u; i <= (uint32_t)old_count; ++i)
        {
            if (script_build_list_index_name(name, i, item_name, sizeof(item_name))) goto limit;
            if (script_find_var_in_list(vars, *count, item_name) >= 0) --slots;
        }
    }
    if (slots > capacity) goto limit;

    if (valid_old)
    {
        for (uint32_t i = items + 1u; i <= (uint32_t)old_count; ++i)
        {
            script_build_list_index_name(name, i, item_name, sizeof(item_name));
            script_unset_var_in_list(vars, count, item_name);
        }
    }
    uint32_t offset = 0;
    for (uint32_t i = 1; i <= items; ++i)
    {
        char value[DIHOS_SCRIPT_VAR_VALUE_CAP];
        const uint32_t bytes = script_list_line_length(text + offset, length - offset);
        const uint32_t value_bytes = bytes - (bytes && text[offset + bytes - 1u] == '\r');
        memcpy(value, text + offset, value_bytes);
        value[value_bytes] = 0;
        script_build_list_index_name(name, i, item_name, sizeof(item_name));
        script_set_var_in_list(vars, count, capacity, item_name, value);
        offset += bytes + (offset + bytes < length);
    }
    char value[16];
    script_u32_to_dec(items, value, sizeof(value));
    return script_set_var_in_list(vars, count, capacity, count_name, value);
limit:
    dihos_shell_session_error(session, "list exceeds the available SAC variable space");
    return -1;
}

static const char *script_user_var_value(dihos_script_runner *runner, const char *name)
{
    const char *value = "";

    if (script_user_var_lookup(runner, name, &value) == 0)
        return value;
    return "";
}

static int script_set_global_var(dihos_script_runner *runner, const char *name, const char *value)
{
    if (!runner)
        return -1;

    return script_set_var_in_list(runner->vars, &runner->var_count, DIHOS_SCRIPT_MAX_VARS, name, value);
}

static int script_set_user_var(dihos_script_runner *runner, const char *name, const char *value)
{
    dihos_script_call_frame *frame = script_current_frame(runner);

    if (!runner)
        return -1;
    if (script_is_void_name(name))
        return 0;
    if (script_name_reserved(name))
        return -1;

    if (frame)
    {
        return script_set_var_in_list(frame->vars, &frame->var_count,
                                      DIHOS_SCRIPT_MAX_LOCAL_VARS, name, value);
    }

    return script_set_global_var(runner, name, value);
}

static void script_unset_user_var(dihos_script_runner *runner, const char *name)
{
    dihos_script_call_frame *frame = script_current_frame(runner);

    if (!runner || !script_name_valid(name))
        return;
    if (script_is_void_name(name))
        return;
    if (script_name_reserved(name))
        return;

    if (frame)
    {
        script_unset_var_in_list(frame->vars, &frame->var_count, name);
        return;
    }

    script_unset_var_in_list(runner->vars, &runner->var_count, name);
}

static void script_set_status(dihos_script_runner *runner, int status)
{
    char buf[16];

    if (!runner)
        return;

    runner->last_status = status;
    script_i32_to_dec(status, buf, sizeof(buf));
    (void)script_set_global_var(runner, "status", buf);
}

static void script_error(dihos_script_runner *runner, const char *message)
{
    char buf[128];
    char line_no[16];
    ksb b;

    if (!runner)
        return;

    runner->finished = 1u;
    runner->waiting_input = 0u;
    runner->waiting_sleep = 0u;
    runner->sleep_until_tick = 0u;
    runner->input_var[0] = 0;
    runner->input_prompt[0] = 0;
    runner->exit_status = -1;
    runner->exit_text[0] = 0;
    script_set_status(runner, -1);

    ksb_init(&b, buf, sizeof(buf));
    ksb_puts(&b, "script error");
    if (runner->pc < runner->line_count)
    {
        script_u32_to_dec(runner->pc + 1u, line_no, sizeof(line_no));
        ksb_puts(&b, " line ");
        ksb_puts(&b, line_no);
    }
    ksb_puts(&b, ": ");
    ksb_puts(&b, message ? message : "unknown error");
    dihos_shell_session_error(runner->session, buf);
}

static char *script_next_token(char **cursor)
{
    char *start = 0;
    char *read = 0;
    char *write = 0;

    if (!cursor || !*cursor)
        return 0;

    while (script_is_space(**cursor))
        ++(*cursor);
    if (!**cursor)
        return 0;

    if (**cursor == '"')
    {
        ++(*cursor);
        start = *cursor;
        read = *cursor;
        write = *cursor;

        while (*read)
        {
            if (*read == '"')
            {
                *write = 0;
                ++read;
                while (script_is_space(*read))
                    ++read;
                *cursor = read;
                return start;
            }

            if (*read == '\\' && read[1])
            {
                ++read;
                if (*read == 'n')
                {
                    *write++ = '\n';
                    ++read;
                    continue;
                }
            }

            *write++ = *read++;
        }

        *write = 0;
        *cursor = read;
        return start;
    }

    start = *cursor;
    while (**cursor && !script_is_space(**cursor))
        ++(*cursor);
    if (**cursor)
    {
        **cursor = 0;
        ++(*cursor);
    }

    return start;
}

static uint8_t script_module_at(const dihos_script_runner *runner, uint32_t line)
{
    for (uint8_t i = 1; i < runner->module_count; ++i)
        if (line >= runner->modules[i].start && line < runner->modules[i].end) return i;
    return 0;
}

static int script_find_label(const dihos_script_runner *runner, const char *name, uint32_t *line_index, uint8_t module)
{
    for (uint32_t i = 0u; i < runner->label_count; ++i)
    {
        if (script_module_at(runner, runner->labels[i].line_index) == module &&
            strcmp(runner->labels[i].name, name) == 0)
        {
            *line_index = runner->labels[i].line_index;
            return 0;
        }
    }

    return -1;
}

static int script_register_label(dihos_script_runner *runner, uint32_t line_index, const char *name)
{
    if (!script_name_valid(name) || runner->label_count >= DIHOS_SCRIPT_MAX_LABELS)
        return -1;
    uint32_t previous;
    if (script_find_label(runner, name, &previous, script_module_at(runner, line_index)) == 0)
        return -1;

    script_copy(runner->labels[runner->label_count].name,
                sizeof(runner->labels[runner->label_count].name), name);
    runner->labels[runner->label_count].line_index = line_index;
    ++runner->label_count;
    return 0;
}

static int script_find_function_by_name(const dihos_script_runner *runner, const char *name, uint8_t module)
{
    uint32_t i = 0u;

    if (!runner || !name)
        return -1;

    for (i = 0u; i < runner->function_count; ++i)
    {
        if (script_module_at(runner, runner->functions[i].entry_line) == module &&
            strcmp(runner->functions[i].name, name) == 0)
            return (int)i;
    }

    return -1;
}

static int script_find_function_by_line(const dihos_script_runner *runner, uint32_t line_index)
{
    uint32_t i = 0u;

    if (!runner)
        return -1;

    for (i = 0u; i < runner->function_count; ++i)
    {
        if (runner->functions[i].entry_line > 0u &&
            runner->functions[i].entry_line - 1u == line_index)
            return (int)i;
    }

    return -1;
}

static int script_runtime_value(dihos_script_runner *runner, const char *name, char *out, uint32_t out_cap)
{
    if (!runner || !name || !out || out_cap == 0u)
        return -1;

    if (strcmp(name, "script") == 0)
        script_copy(out, out_cap, runner->friendly_path);
    else if (strcmp(name, "script_raw") == 0)
        script_copy(out, out_cap, runner->raw_path);
    else if (strcmp(name, "script_dir") == 0)
        script_copy(out, out_cap, runner->script_dir);
    else if (strcmp(name, "status") == 0)
        script_i32_to_dec(runner->last_status, out, out_cap);
    else if (strcmp(name, "status_text") == 0)
        script_copy(out, out_cap, runner->session ? runner->session->run_status_text : "");
    else if (strcmp(name, "stdin") == 0)
        script_copy(out, out_cap, runner->stdin_text);
    else if (strcmp(name, "argc") == 0)
        script_u32_to_dec(runner->arg_count, out, out_cap);
    else if (strcmp(name, "cwd") == 0)
        script_copy(out, out_cap, (runner->session ? runner->session->cwd : "/"));
    else if (strcmp(name, "ticks") == 0)
        script_u64_to_dec((uint64_t)dihos_time_ticks(), out, out_cap);
    else if (strcmp(name, "seconds") == 0)
        script_u64_to_dec((uint64_t)dihos_time_seconds(), out, out_cap);
    else if (strcmp(name, "fattime") == 0)
        script_u32_to_dec((uint32_t)dihos_time_fattime(), out, out_cap);
    else if (strcmp(name, "console") == 0)
        return dihos_shell_session_console_text(runner->session, out, out_cap);
    else
        return -1;

    return 0;
}

static void script_set_expand_error(char *err, uint32_t err_cap, const char *message, const char *name)
{
    ksb b;

    if (!err || err_cap == 0u)
        return;

    ksb_init(&b, err, err_cap);
    ksb_puts(&b, message ? message : "variable expansion failed");
    if (name && name[0])
    {
        ksb_puts(&b, " $");
        ksb_puts(&b, name);
    }
}

static int script_expand_vars(dihos_script_runner *runner, const char *input, char *out, uint32_t cap,
                              char *err, uint32_t err_cap, int prompt)
{
    ksb b;
    uint32_t i = 0u;
    char runtime_buf[DIHOS_SCRIPT_VAR_VALUE_CAP];

    if (!runner || !input || !out || cap == 0u)
        return -1;

    if (err && err_cap)
        err[0] = 0;

    ksb_init(&b, out, cap);
    while (input[i])
    {
        if (input[i] == '$')
        {
            ++i;
            if (input[i] == '$')
            {
                ksb_putc(&b, '$');
                ++i;
                continue;
            }

            if (input[i] == '{')
            {
                char name[DIHOS_SCRIPT_VAR_NAME_CAP];
                uint32_t n = 0u;

                ++i;
                while (input[i] && input[i] != '}' && n + 1u < sizeof(name))
                    name[n++] = input[i++];
                if (input[i] != '}')
                {
                    script_set_expand_error(err, err_cap, "bad variable expansion", "");
                    return -1;
                }
                name[n] = 0;
                ++i;
                {
                    const char *value = 0;
                    if (script_user_var_lookup(runner, name, &value) != 0)
                    {
                        script_set_expand_error(err, err_cap, "undefined variable", name);
                        return -1;
                    }
                    ksb_puts(&b, value);
                }
                continue;
            }

            if (script_is_name_start(input[i]))
            {
                char name[DIHOS_SCRIPT_VAR_NAME_CAP];
                uint32_t n = 0u;

                while (script_is_name_char(input[i]) && n + 1u < sizeof(name))
                    name[n++] = input[i++];
                name[n] = 0;

                if (n > 1u && name[n - 1u] == '_' &&
                    input[i] == '$' && script_is_name_start(input[i + 1u]))
                {
                    char index_name[DIHOS_SCRIPT_VAR_NAME_CAP];
                    const char *index_text = 0;
                    int index_value = 0;
                    char item_name[DIHOS_SCRIPT_VAR_NAME_CAP];
                    const char *item_value = 0;
                    uint32_t j = i + 1u;
                    uint32_t m = 0u;

                    while (script_is_name_char(input[j]) && m + 1u < sizeof(index_name))
                        index_name[m++] = input[j++];
                    index_name[m] = 0;

                    if (script_user_var_lookup(runner, index_name, &index_text) != 0)
                    {
                        script_set_expand_error(err, err_cap, "undefined variable", index_name);
                        return -1;
                    }
                    if (script_parse_i32(index_text, &index_value) != 0 || index_value <= 0)
                    {
                        script_set_expand_error(err, err_cap, "invalid list index variable", index_name);
                        return -1;
                    }

                    name[n - 1u] = 0;
                    if (script_build_list_index_name(name, (uint32_t)index_value,
                                                     item_name, sizeof(item_name)) != 0)
                    {
                        script_set_expand_error(err, err_cap, "bad list expansion", name);
                        return -1;
                    }
                    if (script_user_var_lookup(runner, item_name, &item_value) != 0)
                    {
                        script_set_expand_error(err, err_cap, "undefined variable", item_name);
                        return -1;
                    }

                    ksb_puts(&b, item_value);
                    i = j;
                    continue;
                }

                {
                    const char *value = 0;
                    if (script_user_var_lookup(runner, name, &value) != 0)
                    {
                        uint32_t list_count = 0u;
                        if (script_get_list_count(runner, name, &list_count) == 0)
                        {
                            for (uint32_t idx = 1u; idx <= list_count; ++idx)
                            {
                                const char *item_value = 0;
                                if (script_get_list_item_value(runner, name, idx, &item_value) != 0)
                                {
                                    script_set_expand_error(err, err_cap, "bad list expansion", name);
                                    return -1;
                                }
                                if (idx > 1u)
                                    ksb_putc(&b, ' ');
                                ksb_puts(&b, item_value ? item_value : "");
                            }
                            continue;
                        }

                        script_set_expand_error(err, err_cap, "undefined variable", name);
                        return -1;
                    }
                    ksb_puts(&b, value);
                }
                continue;
            }

            ksb_putc(&b, '$');
            continue;
        }

        if (input[i] == '%')
        {
            if (prompt && input[i + 1u] != '%')
            {
                uint32_t end = i + 1u;
                while (script_is_name_char(input[end])) ++end;
                if (end == i + 1u || !script_is_name_start(input[i + 1u]) || input[end] != '%')
                {
                    ksb_putc(&b, input[i++]);
                    continue;
                }
            }
            ++i;
            if (input[i] == '%')
            {
                ksb_putc(&b, '%');
                ++i;
                continue;
            }

            if (script_is_digit(input[i]))
            {
                uint32_t arg_index = 0u;
                while (script_is_digit(input[i]))
                {
                    arg_index = (arg_index * 10u) + (uint32_t)(input[i] - '0');
                    ++i;
                }

                if (arg_index == 0u)
                {
                    ksb_puts(&b, runner->friendly_path);
                }
                else if (arg_index <= runner->arg_count)
                {
                    ksb_puts(&b, runner->args[arg_index - 1u]);
                }

                continue;
            }

            if (script_is_name_start(input[i]))
            {
                char name[DIHOS_SCRIPT_VAR_NAME_CAP];
                uint32_t n = 0u;

                while (input[i] && input[i] != '%' && n + 1u < sizeof(name))
                    name[n++] = input[i++];
                if (input[i] != '%')
                {
                    script_set_expand_error(err, err_cap, "bad runtime expansion", "");
                    return -1;
                }
                ++i;
                name[n] = 0;

                if (strcmp(name, "console") == 0)
                {
                    ksb_puts(&b, "%console%");
                    continue;
                }

                if (script_runtime_value(runner, name, runtime_buf, sizeof(runtime_buf)) != 0)
                {
                    script_set_expand_error(err, err_cap, "unknown runtime value", name);
                    return -1;
                }
                ksb_puts(&b, runtime_buf);
                continue;
            }

            script_set_expand_error(err, err_cap, "bad runtime expansion", "");
            return -1;
        }

        ksb_putc(&b, input[i++]);
    }

    if (b.overflow)
    {
        script_set_expand_error(err, err_cap, "expanded line is too long", "");
        return -1;
    }

    return 0;
}

static int script_path_kind(dihos_script_runner *runner, const char *path)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KDir dir;
    KFile file;

    if (!runner || !runner->session || !path)
        return 0;

    if (dihos_path_resolve_raw(runner->session->cwd, path, friendly, sizeof(friendly), raw, sizeof(raw)) != 0)
        return 0;

    if (kdir_open(&dir, raw) == 0)
    {
        kdir_close(&dir);
        return 2;
    }

    if (kfile_open(&file, raw, KFILE_READ) == 0)
    {
        kfile_close(&file);
        return 1;
    }

    return 0;
}

static char *script_strip_quotes(char *text)
{
    uint32_t len = 0u;

    if (!text)
        return text;

    text = script_trim(text);
    len = (uint32_t)strlen(text);
    if (len >= 2u && text[0] == '"' && text[len - 1u] == '"')
    {
        text[len - 1u] = 0;
        return text + 1u;
    }

    return text;
}

static char *script_parse_text_tail(char *text)
{
    char *read = text;
    char *start = 0;
    char *write = 0;

    if (!read)
        return read;

    while (script_is_space(*read))
        ++read;

    if (*read != '"')
        return script_trim(read);

    ++read;
    start = read;
    write = read;
    while (*read)
    {
        if (*read == '"')
        {
            *write = 0;
            return start;
        }

        if (*read == '\\' && read[1])
        {
            ++read;
            if (*read == 'n')
            {
                *write++ = '\n';
                ++read;
                continue;
            }
        }

        *write++ = *read++;
    }

    *write = 0;
    return start;
}

static int script_eval_condition(dihos_script_runner *runner, char *condition, int *out_true)
{
    static const char *ops[] = {"==", "!=", "<=", ">=", "<", ">"};
    char *expr = script_trim(condition);
    char *op_pos = 0;
    const char *op_text = 0;
    char lhs_buf[DIHOS_SCRIPT_LINE_CAP];
    char rhs_buf[DIHOS_SCRIPT_LINE_CAP];
    char *lhs = 0;
    char *rhs = 0;
    uint32_t i = 0u;
    double lhs_num = 0.0;
    double rhs_num = 0.0;

    if (!expr || !out_true || !expr[0])
        return -1;

    if (script_keyword(expr, "exists") || script_keyword(expr, "isfile") || script_keyword(expr, "isdir"))
    {
        int kind = 0;
        const char *keyword = script_keyword(expr, "exists") ? "exists" :
                              (script_keyword(expr, "isfile") ? "isfile" : "isdir");

        rhs = script_strip_quotes(script_trim(expr + strlen(keyword)));
        if (!rhs || !rhs[0])
            return -1;

        kind = script_path_kind(runner, rhs);
        if (strcmp(keyword, "exists") == 0)
            *out_true = kind != 0;
        else if (strcmp(keyword, "isfile") == 0)
            *out_true = kind == 1;
        else
            *out_true = kind == 2;
        return 0;
    }

    {
        char in_expr[DIHOS_SCRIPT_LINE_CAP];
        char *in_cursor = 0;
        char *lhs_token = 0;
        char *in_kw = 0;
        char *list_name = 0;
        char *extra = 0;

        script_copy(in_expr, sizeof(in_expr), expr);
        in_cursor = in_expr;
        lhs_token = script_next_token(&in_cursor);
        in_kw = script_next_token(&in_cursor);
        list_name = script_next_token(&in_cursor);
        extra = script_next_token(&in_cursor);

        if (lhs_token && in_kw && list_name && !extra && strcmp(in_kw, "in") == 0)
        {
            uint32_t list_count = 0u;
            int matched = 0;
            char *lhs_value = script_strip_quotes(lhs_token);

            if (!script_var_declaration_valid(list_name))
                return -1;
            if (script_get_list_count(runner, list_name, &list_count) != 0)
                return -1;

            for (uint32_t idx = 1u; idx <= list_count; ++idx)
            {
                const char *item_value = 0;
                int cmp = 0;

                if (script_get_list_item_value(runner, list_name, idx, &item_value) != 0)
                    return -1;
                if (script_compare_values(lhs_value, item_value ? item_value : "", &cmp) != 0)
                    return -1;
                if (cmp == 0)
                {
                    matched = 1;
                    break;
                }
            }

            *out_true = matched ? 1 : 0;
            return 0;
        }
    }

    for (i = 0u; i < (uint32_t)(sizeof(ops) / sizeof(ops[0])); ++i)
    {
        op_pos = strstr(expr, ops[i]);
        if (op_pos)
        {
            op_text = ops[i];
            break;
        }
    }

    if (!op_pos || !op_text)
    {
        int truth_value = 0;
        char *bare = script_strip_quotes(expr);

        if (script_parse_i32(bare, &truth_value) != 0)
            return -1;

        *out_true = truth_value != 0;
        return 0;
    }

    memset(lhs_buf, 0, sizeof(lhs_buf));
    memset(rhs_buf, 0, sizeof(rhs_buf));
    if (op_pos > expr)
    {
        uint32_t lhs_len = (uint32_t)(op_pos - expr);
        if (lhs_len >= sizeof(lhs_buf))
            lhs_len = sizeof(lhs_buf) - 1u;
        memcpy(lhs_buf, expr, lhs_len);
        lhs_buf[lhs_len] = 0;
    }
    script_copy(rhs_buf, sizeof(rhs_buf), op_pos + strlen(op_text));

    lhs = script_strip_quotes(lhs_buf);
    rhs = script_strip_quotes(rhs_buf);

    if (strcmp(op_text, "==") == 0)
    {
        if (script_parse_double(lhs, &lhs_num) == 0 && script_parse_double(rhs, &rhs_num) == 0)
            *out_true = lhs_num == rhs_num;
        else
            *out_true = strcmp(lhs, rhs) == 0;
        return 0;
    }
    if (strcmp(op_text, "!=") == 0)
    {
        if (script_parse_double(lhs, &lhs_num) == 0 && script_parse_double(rhs, &rhs_num) == 0)
            *out_true = lhs_num != rhs_num;
        else
            *out_true = strcmp(lhs, rhs) != 0;
        return 0;
    }

    if (script_parse_double(lhs, &lhs_num) != 0 || script_parse_double(rhs, &rhs_num) != 0)
        return -1;

    if (strcmp(op_text, "<") == 0)
        *out_true = lhs_num < rhs_num;
    else if (strcmp(op_text, "<=") == 0)
        *out_true = lhs_num <= rhs_num;
    else if (strcmp(op_text, ">") == 0)
        *out_true = lhs_num > rhs_num;
    else if (strcmp(op_text, ">=") == 0)
        *out_true = lhs_num >= rhs_num;
    else
        return -1;

    return 0;
}

static int script_line_kind(const char *source)
{
    char work[DIHOS_SCRIPT_LINE_CAP];
    char *line = 0;

    script_copy(work, sizeof(work), source);
    line = script_trim(work);

    if (!line[0] || line[0] == '#')
        return 0;
    if (script_keyword(line, "else if"))
        return SCRIPT_BLOCK_ELSE_IF;
    if (script_keyword(line, "if"))
        return SCRIPT_BLOCK_IF;
    if (strcmp(line, "else") == 0)
        return SCRIPT_BLOCK_ELSE;
    if (strcmp(line, "end") == 0)
        return SCRIPT_BLOCK_END;
    if (script_keyword(line, "while"))
        return SCRIPT_BLOCK_WHILE;
    if (script_keyword(line, "for"))
        return SCRIPT_BLOCK_FOR;
    if (script_keyword(line, "fn"))
        return SCRIPT_BLOCK_FN;
    return 0;
}

static int script_is_block_start(int kind)
{
    return kind == SCRIPT_BLOCK_IF ||
           kind == SCRIPT_BLOCK_WHILE ||
           kind == SCRIPT_BLOCK_FOR ||
           kind == SCRIPT_BLOCK_FN;
}

static int script_find_matching_end(dihos_script_runner *runner, uint32_t start, uint32_t *target)
{
    uint32_t depth = 0u;

    for (uint32_t i = start; i < runner->line_count; ++i)
    {
        int kind = script_line_kind(runner->lines[i]);

        if (script_is_block_start(kind))
            ++depth;
        else if (kind == SCRIPT_BLOCK_END)
        {
            if (depth == 0u)
            {
                *target = i;
                return 0;
            }
            --depth;
        }
    }

    return -1;
}

static int script_find_if_branch_or_end(dihos_script_runner *runner, uint32_t start,
                                        uint32_t *target, uint8_t *target_kind)
{
    uint32_t depth = 0u;

    for (uint32_t i = start; i < runner->line_count; ++i)
    {
        int kind = script_line_kind(runner->lines[i]);

        if (script_is_block_start(kind))
        {
            ++depth;
            continue;
        }

        if (kind == SCRIPT_BLOCK_END)
        {
            if (depth == 0u)
            {
                *target = i;
                *target_kind = (uint8_t)SCRIPT_BLOCK_END;
                return 0;
            }
            --depth;
            continue;
        }

        if (depth == 0u && (kind == SCRIPT_BLOCK_ELSE_IF || kind == SCRIPT_BLOCK_ELSE))
        {
            *target = i;
            *target_kind = (uint8_t)kind;
            return 0;
        }
    }

    return -1;
}

static int script_parse_fn_header(char *line, dihos_script_function *out_fn)
{
    char *cursor = line + 2u;
    char *name = 0;
    char *arg = 0;

    if (!out_fn)
        return -1;

    memset(out_fn, 0, sizeof(*out_fn));

    name = script_next_token(&cursor);
    if (!script_var_declaration_valid(name) || strlen(name) >= sizeof(out_fn->name))
        return -1;
    script_copy(out_fn->name, sizeof(out_fn->name), name);

    while ((arg = script_next_token(&cursor)) != 0)
    {
        if (!script_var_declaration_valid(arg) || out_fn->arg_count >= DIHOS_SCRIPT_FUNC_MAX_ARGS)
            return -1;
        script_copy(out_fn->arg_names[out_fn->arg_count],
                    sizeof(out_fn->arg_names[out_fn->arg_count]), arg);
        ++out_fn->arg_count;
    }

    return 0;
}

static void script_source_error(dihos_script_runner *runner, uint8_t module, uint32_t line,
                                const char *message);

static int script_validate_and_index(dihos_script_runner *runner, uint8_t module)
{
    script_block_entry stack[DIHOS_SCRIPT_MAX_LINES];
    uint32_t depth = 0u;

    for (uint32_t i = runner->modules[module].start; i < runner->modules[module].end; ++i)
    {
        runner->pc = i;
        char work[DIHOS_SCRIPT_LINE_CAP];
        char *line = 0;
        int kind = 0;

        script_copy(work, sizeof(work), runner->lines[i]);
        line = script_trim(work);
        kind = script_line_kind(line);

        if (!line[0] || line[0] == '#')
            continue;

        if (script_keyword(line, "include"))
        {
            if (depth) return -1;
            continue;
        }
        if (module && !depth && kind != SCRIPT_BLOCK_FN) return -1;

        if (kind == SCRIPT_BLOCK_IF)
        {
            if (depth >= DIHOS_SCRIPT_MAX_LINES)
                return -1;
            stack[depth].kind = (uint8_t)kind;
            stack[depth].line_index = i;
            stack[depth].seen_else = 0u;
            stack[depth].function_index = -1;
            ++depth;
            continue;
        }

        if (kind == SCRIPT_BLOCK_ELSE_IF)
        {
            if (depth == 0u || stack[depth - 1u].kind != SCRIPT_BLOCK_IF ||
                stack[depth - 1u].seen_else)
                return -1;
            continue;
        }

        if (kind == SCRIPT_BLOCK_ELSE)
        {
            if (depth == 0u || stack[depth - 1u].kind != SCRIPT_BLOCK_IF ||
                stack[depth - 1u].seen_else)
                return -1;
            stack[depth - 1u].seen_else = 1u;
            continue;
        }

        if (kind == SCRIPT_BLOCK_WHILE || kind == SCRIPT_BLOCK_FOR)
        {
            if (depth >= DIHOS_SCRIPT_MAX_LINES)
                return -1;
            stack[depth].kind = (uint8_t)kind;
            stack[depth].line_index = i;
            stack[depth].seen_else = 0u;
            stack[depth].function_index = -1;
            ++depth;
            continue;
        }

        if (kind == SCRIPT_BLOCK_FN)
        {
            dihos_script_function fn;
            int existing = -1;

            if (depth != 0u)
                return -1;
            if (runner->function_count >= DIHOS_SCRIPT_MAX_FUNCS)
                return -1;
            if (script_parse_fn_header(line, &fn) != 0)
                return -1;

            existing = script_find_function_by_name(runner, fn.name, module);
            if (existing >= 0)
                return -1;

            runner->functions[runner->function_count] = fn;
            runner->functions[runner->function_count].entry_line = i + 1u;
            runner->functions[runner->function_count].end_line = 0u;

            stack[depth].kind = SCRIPT_BLOCK_FN;
            stack[depth].line_index = i;
            stack[depth].seen_else = 0u;
            stack[depth].function_index = (int)runner->function_count;
            ++depth;
            ++runner->function_count;
            continue;
        }

        if (kind == SCRIPT_BLOCK_END)
        {
            if (depth == 0u)
                return -1;

            --depth;
            if (stack[depth].kind == SCRIPT_BLOCK_FN)
            {
                int fn_index = stack[depth].function_index;
                if (fn_index < 0 || (uint32_t)fn_index >= runner->function_count)
                    return -1;
                runner->functions[fn_index].end_line = i;
            }
            continue;
        }

        if (script_keyword(line, "return"))
        {
            if (depth == 0u || stack[0].kind != SCRIPT_BLOCK_FN)
                return -1;
            continue;
        }

        if (strcmp(line, "break") == 0 || strcmp(line, "continue") == 0)
        {
            uint32_t j = depth;
            uint8_t in_loop = 0u;

            while (j > 0u)
            {
                --j;
                if (stack[j].kind == SCRIPT_BLOCK_WHILE || stack[j].kind == SCRIPT_BLOCK_FOR)
                {
                    in_loop = 1u;
                    break;
                }
            }
            if (!in_loop)
                return -1;
        }
    }

    return depth == 0u ? 0 : -1;
}

static void script_set_builtin_vars(dihos_script_runner *runner)
{
    char dir[DIHOS_SHELL_PATH_CAP];
    uint32_t slash = 0u;
    char argc_buf[16];

    (void)script_set_global_var(runner, "script", runner->friendly_path);
    (void)script_set_global_var(runner, "script_raw", runner->raw_path);

    script_copy(dir, sizeof(dir), runner->friendly_path);
    for (uint32_t i = 0u; dir[i]; ++i)
        if (dir[i] == '/')
            slash = i;

    if (slash == 0u)
        script_copy(dir, sizeof(dir), "/");
    else
        dir[slash] = 0;

    script_copy(runner->script_dir, sizeof(runner->script_dir), dir);
    (void)script_set_global_var(runner, "script_dir", runner->script_dir);
    (void)script_set_global_var(runner, "stdin", runner->stdin_text);
    script_u32_to_dec(runner->arg_count, argc_buf, sizeof(argc_buf));
    (void)script_set_global_var(runner, "argc", argc_buf);

    runner->input_var[0] = 0;
    runner->input_prompt[0] = 0;
    runner->status_text[0] = 0;
    runner->exit_text[0] = 0;
    script_set_status(runner, 0);
}

static int script_finalize_line(dihos_script_runner *runner, char *line_buf, uint32_t *line_len)
{
    if (runner->line_count >= DIHOS_SCRIPT_MAX_LINES)
        return -1;

    line_buf[*line_len] = 0;
    script_copy(runner->lines[runner->line_count], sizeof(runner->lines[runner->line_count]), line_buf);
    ++runner->line_count;
    *line_len = 0u;
    line_buf[0] = 0;
    return 0;
}

#include "dihos_script_libraries.inc"

int dihos_script_load_file(dihos_script_runner *runner, dihos_shell_session *session,
                           const char *raw_path, const char *friendly_path)
{
    return dihos_script_load_file_with_args(runner, session, raw_path, friendly_path, 0, 0, 0u);
}

int dihos_script_load_file_with_stdin(dihos_script_runner *runner, dihos_shell_session *session,
                                      const char *raw_path, const char *friendly_path,
                                      const char *stdin_text)
{
    return dihos_script_load_file_with_args(runner, session, raw_path, friendly_path, stdin_text, 0, 0u);
}

int dihos_script_load_file_with_args(dihos_script_runner *runner, dihos_shell_session *session,
                                     const char *raw_path, const char *friendly_path,
                                     const char *stdin_text,
                                     const char *const *args, uint32_t arg_count)
{

    if (!runner || !session || !raw_path || !raw_path[0])
        return -1;

    memset(runner, 0, sizeof(*runner));
    runner->session = session;
    script_copy(runner->raw_path, sizeof(runner->raw_path), raw_path);
    script_copy(runner->friendly_path, sizeof(runner->friendly_path), friendly_path && friendly_path[0] ? friendly_path : raw_path);
    script_copy(runner->stdin_text, sizeof(runner->stdin_text), stdin_text ? stdin_text : "");

    if (arg_count > DIHOS_SCRIPT_MAX_ARGS)
        arg_count = DIHOS_SCRIPT_MAX_ARGS;
    runner->arg_count = arg_count;
    for (uint32_t i = 0u; i < arg_count; ++i)
        script_copy(runner->args[i], sizeof(runner->args[i]), (args && args[i]) ? args[i] : "");

    script_copy(runner->modules[0].path, sizeof(runner->modules[0].path), runner->friendly_path);
    if (script_read_module(runner, raw_path, 0)) return -1;
    return script_prepare(runner);
}

uint32_t dihos_script_export_vars(const dihos_script_runner *runner, dihos_script_var *out)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < runner->var_count; ++i)
        if (!script_name_reserved(runner->vars[i].name))
            out[count++] = runner->vars[i];
    return count;
}

int dihos_script_expand_prompt(dihos_script_runner *runner, dihos_shell_session *session,
                               const dihos_script_var *vars, uint32_t count, int status,
                               const char *line, char *out, uint32_t cap)
{
    runner->session = session;
    runner->call_depth = runner->arg_count = runner->var_count = 0u;
    runner->stdin_text[0] = runner->raw_path[0] = 0;
    script_copy(runner->friendly_path, sizeof(runner->friendly_path), session->cwd);
    script_copy(runner->script_dir, sizeof(runner->script_dir), session->cwd);
    if (count) memcpy(runner->vars, vars, count * sizeof(*vars));
    runner->var_count = count;
    script_set_status(runner, status);
    char error[256];
    if (!script_expand_vars(runner, line, out, cap, error, sizeof(error), 1)) return 0;
    dihos_shell_session_error(session, error);
    return -1;
}

int dihos_script_load_text(dihos_script_runner *runner, dihos_shell_session *session,
                           const char *text, const dihos_script_var *vars, uint32_t count)
{
    if (!runner || !session || !text || count > DIHOS_SCRIPT_MAX_VARS)
        return -1;
    memset(runner, 0, sizeof(*runner));
    runner->session = session;
    script_copy(runner->friendly_path, sizeof(runner->friendly_path), session->cwd);
    if (count)
        memcpy(runner->vars, vars, count * sizeof(*vars));
    runner->var_count = count;
    while (*text)
    {
        uint32_t len = 0u;
        char line[DIHOS_SCRIPT_LINE_CAP];
        while (*text && *text != '\n')
        {
            if (len + 1u >= sizeof(line))
                return -1;
            line[len++] = *text++;
        }
        line[len] = 0;
        if (*text == '\n')
            ++text;
        if (script_finalize_line(runner, line, &len) != 0)
            return -1;
    }
    int result = script_prepare(runner);
    if (result == 0)
    {
        script_copy(runner->script_dir, sizeof(runner->script_dir), session->cwd);
        (void)script_set_global_var(runner, "script_dir", runner->script_dir);
    }
    return result;
}

static int script_parse_for_header(char *line, char *name_out, uint32_t name_cap,
                                   double *from_out, double *to_out, double *step_out)
{
    char *cursor = line + 3u;
    char *name = 0;
    char *from_kw = 0;
    char *from_text = 0;
    char *to_kw = 0;
    char *to_text = 0;
    char *step_kw = 0;
    char *step_text = 0;

    if (!line || !name_out || !from_out || !to_out || !step_out)
        return -1;

    name = script_next_token(&cursor);
    from_kw = script_next_token(&cursor);
    from_text = script_next_token(&cursor);
    to_kw = script_next_token(&cursor);
    to_text = script_next_token(&cursor);
    step_kw = script_next_token(&cursor);
    step_text = script_next_token(&cursor);

    if (!name || !from_kw || !from_text || !to_kw || !to_text)
        return -1;
    if (!script_var_declaration_valid(name))
        return -1;
    if (strcmp(from_kw, "from") != 0 || strcmp(to_kw, "to") != 0)
        return -1;
    if (script_parse_double(from_text, from_out) != 0 || script_parse_double(to_text, to_out) != 0)
        return -1;

    *step_out = 1.0;
    if (step_kw)
    {
        if (strcmp(step_kw, "step") != 0 || !step_text || script_next_token(&cursor))
            return -1;
        if (script_parse_double(step_text, step_out) != 0)
            return -1;
    }

    script_copy(name_out, name_cap, name);
    return 0;
}

static int script_parse_for_list_header(char *line,
                                        char *item_name_out, uint32_t item_name_cap,
                                        char *list_name_out, uint32_t list_name_cap)
{
    char *cursor = line + 3u;
    char *item_name = 0;
    char *in_kw = 0;
    char *list_name = 0;

    if (!line || !item_name_out || item_name_cap == 0u || !list_name_out || list_name_cap == 0u)
        return -1;

    item_name = script_next_token(&cursor);
    in_kw = script_next_token(&cursor);
    list_name = script_next_token(&cursor);

    if (!item_name || !in_kw || !list_name || script_next_token(&cursor) != 0)
        return -1;
    if (!script_var_declaration_valid(item_name) || !script_var_declaration_valid(list_name))
        return -1;
    if (strcmp(in_kw, "in") != 0)
        return -1;

    script_copy(item_name_out, item_name_cap, item_name);
    script_copy(list_name_out, list_name_cap, list_name);
    return 0;
}

static void script_print_help(dihos_script_runner *runner)
{
    static const char *lines[] = {
        "SAC language reference",
        "----------------------",
        "General:",
        "  - One statement per line.",
        "  - `#` starts a comment.",
        "  - Names: letters/underscore start; letters/digits/underscore after.",
        "  - Reserved words cannot be assigned (except `void` as sink target).",
        "",
        "Literals and values:",
        "  - Numbers: `12`, `-4`, `3.5`.",
        "  - Binary prefix: `0b1011` (also supports signs like `-0b10`).",
        "  - Booleans: `true` -> 1, `false` -> 0.",
        "  - Strings in quotes support `\\n` newline escape.",
        "",
        "Variable expansion:",
        "  - `$name` or `${name}` -> variable value.",
        "  - `%0`, `%1`, ... -> script path / args.",
        "  - `%name%` runtime values. Built-ins:",
        "      script, script_raw, script_dir, status, status_text, stdin, argc,",
        "      cwd, ticks, seconds, fattime, console",
        "  - Undefined `$name` is an error.",
        "",
        "Lists:",
        "  - `list mylist a b c` creates a fixed list.",
        "  - Internals: `mylist_count`, `mylist_1`, `mylist_2`, ...",
        "  - `$mylist` expands to all items space-separated.",
        "  - Dynamic index: `$mylist_$idx`.",
        "  - Edit element with normal assignment: `let mylist_2 = hello`.",
        "",
        "Flow control:",
        "  - `if <cond>` / `else if <cond>` / `else` / `end`.",
        "  - `while <cond>` ... `end`.",
        "  - Numeric for: `for i from 1 to 10 step 1` ... `end`.",
        "  - List for: `for item in mylist` ... `end`.",
        "  - `break`, `continue` inside loops.",
        "",
        "Conditions:",
        "  - Comparisons: `== != < <= > >=`.",
        "  - Path checks: `exists <path>`, `isfile <path>`, `isdir <path>`.",
        "  - Membership: `<value> in <list>`.",
        "  - Bare value truthiness: non-zero true, zero false.",
        "",
        "Assignments:",
        "  - `let name = value`",
        "  - `unset name`",
        "  - `input name [prompt]`  (quoted prompt keeps spaces, supports `\\n`)",
        "  - `input void [prompt]`  (discard input)",
        "  - `pick name option1 option2 ...`",
        "  - `rand name [max]` or `rand name min max`",
        "",
        "Math / compare (2 forms):",
        "  - update form: `add x 5` (uses current `x` as lhs)",
        "  - explicit form: `add x 5 7` (x = 5 + 7)",
        "  - Same 2-form rule for:",
        "      add sub mul div pow mod",
        "      cmp eq neq lt lte gt gte abs",
        "",
        "Logical / bitwise:",
        "  - Logical: and nand or xor nor not",
        "  - Bitwise: band bnand bor bxor bnor bnot shl shr rol ror",
        "",
        "Functions and jumps:",
        "  - Label: `:start`",
        "  - `goto label`",
        "  - `fn name arg1 arg2` ... `end`",
        "  - `include gui` or `include \"./helpers.sac\" as helpers`",
        "  - `helpers:double 7 -> result` calls an imported function.",
        "  - `gui:window win top left width height \"Title\"`",
        "  - `gui:label [label] $win top left \"Text\"`",
        "  - `gui:button ok $win top left width height \"Text\"`",
        "  - `gui:entry field $win top left width height [\"Initial text\"]`",
        "  - `gui:radio option $win group top left width height \"Text\"`",
        "  - `gui:check flag $win top left width height \"Text\"`",
        "  - `gui:set $control \"New text\"` or `gui:value $control -> value`",
        "  - `gui:enable $control 0|1` and `gui:select $option 0|1`",
        "  - `gui:rect shape $win top left width height RRGGBB`",
        "  - `gui:circle shape $win top left radius RRGGBB`",
        "  - `gui:image picture $win top left width height \"path.png\"`",
        "  - `gui:paint $shape RRGGBB` and `gui:remove $control`",
        "  - `gui:style $handle bg|fg|border|hover|pressed|titlebar|focus RRGGBB`",
        "  - `gui:define-style palette bg=171E2A fg=E1E9F2`, then `gui:set-style $handle $palette`",
        "  - `gui:default-style $palette` for new windows, or `gui:default-style $win $palette` for one window.",
        "  - `gui:screen page $win $widget1 $widget2` then `gui:show $page`",
        "  - `gui:fullscreen $win 0|1` restores or enters fullscreen.",
        "  - `gui:wait $win -> event` yields close, fullscreen, restore, click:ID, submit:ID, select:ID or change:ID.",
        "  - `gui:title $win \"New title\"` and `gui:close $win`",
        "  - `call name a b -> result`",
        "  - `return [value]` (inside fn only)",
        "",
        "Runtime / process control:",
        "  - `wait seconds` (async pause)",
        "  - `title text...` (sets current console title)",
        "  - `exit [status] [message...]`",
        "  - `help` prints this reference",
        "",
        "Shell passthrough:",
        "  - Unknown lines run as DIHOS shell commands (sys:/fs:/hw:/wifi:/net:...).",
        "  - Example: `sys:echo \"hello\\nworld\"`",
    };
    uint32_t i = 0u;

    if (!runner || !runner->session)
        return;

    for (i = 0u; i < (uint32_t)(sizeof(lines) / sizeof(lines[0])); ++i)
        dihos_shell_session_print(runner->session, lines[i]);
}

static int script_math_pow_int(double base, int exponent, double *out)
{
    double result = 1.0;
    uint32_t power = 0u;
    double factor = base;
    int neg = 0;

    if (!out)
        return -1;

    if (exponent < 0)
    {
        neg = 1;
        exponent = -exponent;
    }

    power = (uint32_t)exponent;
    while (power > 0u)
    {
        if (power & 1u)
            result *= factor;
        factor *= factor;
        power >>= 1u;
    }

    if (neg)
    {
        if (result == 0.0)
            return -1;
        result = 1.0 / result;
    }

    *out = result;
    return 0;
}

static int script_handle_math_op(dihos_script_runner *runner, char *line, const char *keyword, int op)
{
    char *cursor = line + strlen(keyword);
    char *name = 0;
    char *lhs_arg = 0;
    char *rhs_arg = 0;
    const char *rhs_text = 0;
    const char *lhs_text = 0;
    double lhs = 0.0;
    double rhs = 0.0;
    double result = 0.0;
    char out_text[DIHOS_SCRIPT_VAR_VALUE_CAP];
    int exp_value = 0;

    name = script_next_token(&cursor);
    lhs_arg = script_next_token(&cursor);
    rhs_arg = script_next_token(&cursor);

    if (!name || !lhs_arg || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    if (rhs_arg)
    {
        lhs_text = lhs_arg;
        rhs_text = rhs_arg;
    }
    else
    {
        lhs_text = script_user_var_value(runner, name);
        rhs_text = lhs_arg;
    }

    if (script_parse_double(lhs_text && lhs_text[0] ? lhs_text : "0", &lhs) != 0 ||
        script_parse_double(rhs_text, &rhs) != 0)
        return -1;

    if (op == 1)
        result = lhs + rhs;
    else if (op == 2)
        result = lhs - rhs;
    else if (op == 3)
        result = lhs * rhs;
    else if (op == 4)
    {
        if (rhs == 0.0)
            return -1;
        result = lhs / rhs;
    }
    else if (op == 5)
    {
        double rounded = rhs >= 0.0 ? rhs + 0.5 : rhs - 0.5;
        exp_value = (int)rounded;
        if ((double)exp_value != rhs)
            return -1;
        if (script_math_pow_int(lhs, exp_value, &result) != 0)
            return -1;
    }
    else
    {
        return -1;
    }

    script_double_to_text(result, out_text, sizeof(out_text));
    if (script_set_user_var(runner, name, out_text) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_set_user_var_i32(dihos_script_runner *runner, const char *name, int value)
{
    char out_text[DIHOS_SCRIPT_VAR_VALUE_CAP];

    script_i32_to_dec(value, out_text, sizeof(out_text));
    return script_set_user_var(runner, name, out_text);
}

static uint32_t script_rol32(uint32_t value, uint32_t count)
{
    count &= 31u;
    if (!count)
        return value;
    return (value << count) | (value >> (32u - count));
}

static uint32_t script_ror32(uint32_t value, uint32_t count)
{
    count &= 31u;
    if (!count)
        return value;
    return (value >> count) | (value << (32u - count));
}

static int script_resolve_i32_operand(dihos_script_runner *runner, const char *text, int *out)
{
    const char *lookup = 0;

    if (!text || !out)
        return -1;

    if (script_parse_i32(text[0] ? text : "0", out) == 0)
        return 0;

    if (script_user_var_lookup(runner, text, &lookup) != 0)
        return -1;

    return script_parse_i32(lookup && lookup[0] ? lookup : "0", out);
}

static int script_handle_int_binary_op(dihos_script_runner *runner, char *line, const char *keyword, int op)
{
    char *cursor = line + strlen(keyword);
    char *name = script_next_token(&cursor);
    char *lhs_arg = script_next_token(&cursor);
    char *rhs_arg = script_next_token(&cursor);
    const char *lhs_text = 0;
    const char *rhs_text = 0;
    int lhs = 0;
    int rhs = 0;
    int result = 0;
    uint32_t lhs_u = 0u;
    uint32_t rhs_u = 0u;

    if (!name || !lhs_arg || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    if (rhs_arg)
    {
        lhs_text = lhs_arg;
        rhs_text = rhs_arg;
    }
    else
    {
        lhs_text = script_user_var_value(runner, name);
        rhs_text = lhs_arg;
    }

    if (script_resolve_i32_operand(runner, lhs_text, &lhs) != 0 ||
        script_resolve_i32_operand(runner, rhs_text, &rhs) != 0)
        return -1;

    lhs_u = (uint32_t)lhs;
    rhs_u = (uint32_t)rhs;

    if (op == 1)
    {
        if (rhs == 0)
            return -1;
        result = lhs % rhs;
    }
    else if (op == 2)
        result = (int)(lhs_u & rhs_u);
    else if (op == 3)
        result = (int)(lhs_u | rhs_u);
    else if (op == 4)
        result = (int)(lhs_u ^ rhs_u);
    else if (op == 9)
        result = (int)(~(lhs_u & rhs_u));
    else if (op == 10)
        result = (int)(~(lhs_u | rhs_u));
    else if (op == 5)
    {
        if (rhs < 0)
            return -1;
        result = (int)(lhs_u << (rhs_u & 31u));
    }
    else if (op == 6)
    {
        if (rhs < 0)
            return -1;
        result = (int)(lhs_u >> (rhs_u & 31u));
    }
    else if (op == 7)
    {
        if (rhs < 0)
            return -1;
        result = (int)script_rol32(lhs_u, rhs_u);
    }
    else if (op == 8)
    {
        if (rhs < 0)
            return -1;
        result = (int)script_ror32(lhs_u, rhs_u);
    }
    else
    {
        return -1;
    }

    if (script_set_user_var_i32(runner, name, result) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_handle_bool_binary_op(dihos_script_runner *runner, char *line, const char *keyword, int op)
{
    char *cursor = line + strlen(keyword);
    char *name = script_next_token(&cursor);
    char *lhs_arg = script_next_token(&cursor);
    char *rhs_arg = script_next_token(&cursor);
    const char *lhs_text = 0;
    const char *rhs_text = 0;
    int lhs = 0;
    int rhs = 0;
    int lhs_true = 0;
    int rhs_true = 0;
    int result = 0;

    if (!name || !lhs_arg || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    if (rhs_arg)
    {
        lhs_text = lhs_arg;
        rhs_text = rhs_arg;
    }
    else
    {
        lhs_text = script_user_var_value(runner, name);
        rhs_text = lhs_arg;
    }

    if (script_resolve_i32_operand(runner, lhs_text, &lhs) != 0 ||
        script_resolve_i32_operand(runner, rhs_text, &rhs) != 0)
        return -1;

    lhs_true = lhs != 0;
    rhs_true = rhs != 0;

    if (op == 1)
        result = (lhs_true && rhs_true) ? 1 : 0;
    else if (op == 2)
        result = (lhs_true && rhs_true) ? 0 : 1;
    else if (op == 3)
        result = (lhs_true || rhs_true) ? 1 : 0;
    else if (op == 4)
        result = (lhs_true != rhs_true) ? 1 : 0;
    else if (op == 5)
        result = (lhs_true || rhs_true) ? 0 : 1;
    else
        return -1;

    if (script_set_user_var_i32(runner, name, result) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_handle_int_not_op(dihos_script_runner *runner, char *line)
{
    char *cursor = line + 3u;
    char *name = script_next_token(&cursor);
    char *value_arg = script_next_token(&cursor);
    const char *value_text = 0;
    int value = 0;

    if (!name || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    value_text = value_arg ? value_arg : script_user_var_value(runner, name);
    if (script_resolve_i32_operand(runner, value_text, &value) != 0)
        return -1;

    if (script_set_user_var_i32(runner, name, value == 0 ? 1 : 0) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_handle_int_bnot_op(dihos_script_runner *runner, char *line)
{
    char *cursor = line + 4u;
    char *name = script_next_token(&cursor);
    char *value_arg = script_next_token(&cursor);
    const char *value_text = 0;
    int value = 0;

    if (!name || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    value_text = value_arg ? value_arg : script_user_var_value(runner, name);
    if (script_resolve_i32_operand(runner, value_text, &value) != 0)
        return -1;

    if (script_set_user_var_i32(runner, name, (int)(~((uint32_t)value))) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_handle_abs_op(dihos_script_runner *runner, char *line)
{
    char *cursor = line + 3u;
    char *name = script_next_token(&cursor);
    char *value_arg = script_next_token(&cursor);
    const char *value_text = 0;
    double value = 0.0;
    char out_text[DIHOS_SCRIPT_VAR_VALUE_CAP];

    if (!name || script_next_token(&cursor) || !script_var_target_valid(name))
        return -1;

    value_text = value_arg ? value_arg : script_user_var_value(runner, name);
    if (script_parse_double(value_text && value_text[0] ? value_text : "0", &value) != 0)
        return -1;

    if (value < 0.0)
        value = -value;

    script_double_to_text(value, out_text, sizeof(out_text));
    if (script_set_user_var(runner, name, out_text) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_compare_values(const char *lhs, const char *rhs, int *out_cmp)
{
    double lhs_num = 0.0;
    double rhs_num = 0.0;

    if (!lhs)
        lhs = "";
    if (!rhs)
        rhs = "";
    if (!out_cmp)
        return -1;

    if (script_parse_double(lhs, &lhs_num) == 0 && script_parse_double(rhs, &rhs_num) == 0)
    {
        *out_cmp = (lhs_num < rhs_num) ? -1 : (lhs_num > rhs_num) ? 1
                                                                  : 0;
        return 0;
    }

    *out_cmp = strcmp(lhs, rhs);
    if (*out_cmp < 0)
        *out_cmp = -1;
    else if (*out_cmp > 0)
        *out_cmp = 1;
    return 0;
}

static int script_handle_compare_op(dihos_script_runner *runner, char *line, const char *keyword, int op)
{
    char *cursor = line + strlen(keyword);
    char *out_name = script_next_token(&cursor);
    char *lhs = script_next_token(&cursor);
    char *rhs = script_next_token(&cursor);
    int cmp = 0;
    int result = 0;

    if (!out_name || !lhs || script_next_token(&cursor) || !script_var_target_valid(out_name))
        return -1;

    if (!rhs)
    {
        rhs = lhs;
        lhs = (char *)script_user_var_value(runner, out_name);
    }

    if (script_compare_values(lhs, rhs, &cmp) != 0)
        return -1;

    if (op == 1)
        result = cmp;
    else if (op == 2)
        result = (cmp == 0) ? 1 : 0;
    else if (op == 3)
        result = (cmp != 0) ? 1 : 0;
    else if (op == 4)
        result = (cmp < 0) ? 1 : 0;
    else if (op == 5)
        result = (cmp <= 0) ? 1 : 0;
    else if (op == 6)
        result = (cmp > 0) ? 1 : 0;
    else if (op == 7)
        result = (cmp >= 0) ? 1 : 0;
    else
        return -1;

    if (script_set_user_var_i32(runner, out_name, result) != 0)
        return -1;

    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
}

static int script_extract_run_out_target(char *line, char *out_name, uint32_t out_cap)
{
    char *cursor = line;
    char *token = 0;
    uint8_t saw_out = 0u;
    uint8_t saw_out_eq = 0u;

    if (!line || !out_name || out_cap == 0u)
        return 0;

    out_name[0] = 0;
    token = script_next_token(&cursor);
    if (!token || strcmp(token, "system") != 0)
        return 0;
    token = script_next_token(&cursor);
    if (!token || strcmp(token, "run") != 0)
        return 0;

    while ((token = script_next_token(&cursor)) != 0)
    {
        char *eq = strchr(token, '=');

        if (strcmp(token, "|") == 0 || strcmp(token, "&&") == 0 ||
            strcmp(token, "||") == 0 || strcmp(token, ";") == 0)
            break;

        if (saw_out_eq)
        {
            if (script_var_target_valid(token))
            {
                script_copy(out_name, out_cap, token);
                return 1;
            }
            saw_out_eq = 0u;
            saw_out = 0u;
        }

        if (saw_out)
        {
            if (strcmp(token, "=") == 0)
            {
                saw_out_eq = 1u;
                continue;
            }

            if (token[0] == '=' && script_var_target_valid(token + 1u))
            {
                script_copy(out_name, out_cap, token + 1u);
                return 1;
            }

            saw_out = 0u;
        }

        if (strcmp(token, "out") == 0)
        {
            saw_out = 1u;
            continue;
        }

        if (eq && eq != token)
        {
            *eq = 0;
            if (strcmp(token, "out") == 0)
            {
                if (eq[1] == 0)
                {
                    saw_out_eq = 1u;
                    saw_out = 1u;
                    continue;
                }

                if (script_var_target_valid(eq + 1u))
                {
                    script_copy(out_name, out_cap, eq + 1u);
                    return 1;
                }
            }
            continue;
        }
    }

    return 0;
}

static int script_return_from_function(dihos_script_runner *runner, const char *value)
{
    const char *ret_value = value ? value : "";

    if (!runner || runner->call_depth == 0u)
        return -1;

    const dihos_script_call_frame *frame = &runner->call_frames[--runner->call_depth];
    runner->loop_depth = frame->loop_depth_base;

    if (frame->return_target[0])
    {
        if (script_set_user_var(runner, frame->return_target, ret_value) != 0)
            return -1;
    }

    script_set_status(runner, 0);
    runner->pc = frame->return_pc;
    return 0;
}

static int script_push_loop(dihos_script_runner *runner, uint8_t type,
                            uint32_t start_line, uint32_t end_line)
{
    if (!runner || runner->loop_depth >= DIHOS_SCRIPT_MAX_LOOPS)
        return -1;

    memset(&runner->loop_frames[runner->loop_depth], 0, sizeof(runner->loop_frames[runner->loop_depth]));
    runner->loop_frames[runner->loop_depth].type = type;
    runner->loop_frames[runner->loop_depth].start_line = start_line;
    runner->loop_frames[runner->loop_depth].end_line = end_line;
    ++runner->loop_depth;
    return 0;
}

static dihos_script_loop_frame *script_top_loop(dihos_script_runner *runner)
{
    if (!runner || runner->loop_depth == 0u)
        return 0;
    return &runner->loop_frames[runner->loop_depth - 1u];
}

static void script_pop_loop(dihos_script_runner *runner)
{
    if (runner && runner->loop_depth > 0u)
        runner->loop_depth--;
}

#include "dihos_script_gui.inc"
#include "dihos_script_completion.inc"

static int script_step_one(dihos_script_runner *runner)
{
    char expanded[DIHOS_SCRIPT_LINE_CAP];
    char work[DIHOS_SCRIPT_LINE_CAP];
    char expand_error[128];
    char cmd_scan[DIHOS_SCRIPT_LINE_CAP];
    char out_scan[DIHOS_SCRIPT_LINE_CAP];
    char out_name[DIHOS_SCRIPT_VAR_NAME_CAP];
    char *line = 0;
    int kind = 0;

    if (!runner->call_depth && runner->pc >= runner->modules[0].end)
    {
        runner->finished = 1u;
        runner->waiting_input = 0u;
        runner->waiting_sleep = 0u;
        runner->sleep_until_tick = 0u;
        runner->input_var[0] = 0;
        runner->input_prompt[0] = 0;
        runner->exit_status = runner->last_status;
        runner->exit_text[0] = 0;
        return 1;
    }

    const char *source = runner->lines[runner->pc];
    while (script_is_space(*source)) ++source;
    if (script_keyword(source, "include"))
    {
        ++runner->pc;
        return 0;
    }

    if (script_expand_vars(runner, runner->lines[runner->pc], expanded, sizeof(expanded),
                           expand_error, sizeof(expand_error), 0) != 0)
    {
        script_error(runner, expand_error[0] ? expand_error : "variable expansion failed");
        return -1;
    }

    script_copy(work, sizeof(work), expanded);
    line = script_trim(work);

    if (!line[0] || line[0] == '#')
    {
        ++runner->pc;
        return 0;
    }

    ++runner->instruction_count;
    if (runner->instruction_count > DIHOS_SCRIPT_INSTRUCTION_LIMIT)
    {
        script_error(runner, "instruction limit reached");
        return -1;
    }

    if (line[0] == ':')
    {
        ++runner->pc;
        return 0;
    }

    kind = script_line_kind(line);

    if (kind == SCRIPT_BLOCK_FN)
    {
        int fn_index = script_find_function_by_line(runner, runner->pc);
        if (fn_index < 0)
        {
            script_error(runner, "unknown function declaration");
            return -1;
        }
        runner->pc = runner->functions[fn_index].end_line + 1u;
        return 0;
    }

    if (kind == SCRIPT_BLOCK_IF)
    {
        uint32_t scan_from = runner->pc + 1u;
        int truthy = 0;

        if (script_eval_condition(runner, script_trim(line + 2u), &truthy) != 0)
        {
            script_error(runner, "invalid if condition");
            return -1;
        }

        if (truthy)
        {
            ++runner->pc;
            return 0;
        }

        for (;;)
        {
            uint32_t target = 0u;
            uint8_t target_kind = 0u;
            char branch_expanded[DIHOS_SCRIPT_LINE_CAP];
            char branch_work[DIHOS_SCRIPT_LINE_CAP];
            char *branch_line = 0;
            int branch_truthy = 0;

            if (script_find_if_branch_or_end(runner, scan_from, &target, &target_kind) != 0)
            {
                script_error(runner, "if is missing end");
                return -1;
            }

            if (target_kind == SCRIPT_BLOCK_END)
            {
                runner->pc = target + 1u;
                return 0;
            }

            if (target_kind == SCRIPT_BLOCK_ELSE)
            {
                runner->pc = target + 1u;
                return 0;
            }

            if (script_expand_vars(runner, runner->lines[target], branch_expanded, sizeof(branch_expanded),
                                   expand_error, sizeof(expand_error), 0) != 0)
            {
                script_error(runner, expand_error[0] ? expand_error : "invalid else if condition");
                return -1;
            }

            script_copy(branch_work, sizeof(branch_work), branch_expanded);
            branch_line = script_trim(branch_work);
            if (script_eval_condition(runner, script_trim(branch_line + 7u), &branch_truthy) != 0)
            {
                script_error(runner, "invalid else if condition");
                return -1;
            }

            if (branch_truthy)
            {
                runner->pc = target + 1u;
                return 0;
            }

            scan_from = target + 1u;
        }
    }

    if (kind == SCRIPT_BLOCK_ELSE_IF || kind == SCRIPT_BLOCK_ELSE)
    {
        uint32_t target = 0u;

        if (script_find_matching_end(runner, runner->pc + 1u, &target) != 0)
        {
            script_error(runner, "else block is missing end");
            return -1;
        }

        runner->pc = target + 1u;
        return 0;
    }

    if (kind == SCRIPT_BLOCK_WHILE)
    {
        dihos_script_loop_frame *top = script_top_loop(runner);
        uint8_t has_top = top && top->type == SCRIPT_LOOP_WHILE &&
                          top->start_line == runner->pc;
        int truthy = 0;
        uint32_t end_line = 0u;

        if (script_eval_condition(runner, script_trim(line + 5u), &truthy) != 0)
        {
            script_error(runner, "invalid while condition");
            return -1;
        }

        if (truthy)
        {
            if (!has_top)
            {
                if (script_find_matching_end(runner, runner->pc + 1u, &end_line) != 0 ||
                    script_push_loop(runner, SCRIPT_LOOP_WHILE, runner->pc, end_line) != 0)
                {
                    script_error(runner, "while is missing end");
                    return -1;
                }
            }
            ++runner->pc;
            return 0;
        }

        if (has_top)
        {
            end_line = top->end_line;
            script_pop_loop(runner);
        }
        else if (script_find_matching_end(runner, runner->pc + 1u, &end_line) != 0)
        {
            script_error(runner, "while is missing end");
            return -1;
        }

        runner->pc = end_line + 1u;
        return 0;
    }

    if (kind == SCRIPT_BLOCK_FOR)
    {
        dihos_script_loop_frame *top = script_top_loop(runner);
        uint8_t has_top = top && top->type == SCRIPT_LOOP_FOR &&
                          top->start_line == runner->pc;

        if (has_top && top->for_initialized)
        {
            if (top->for_list_mode)
            {
                uint32_t next_index = top->for_list_index + 1u;
                const char *item_value = 0;

                if (next_index == 0u || next_index > top->for_list_count)
                {
                    uint32_t after = top->end_line + 1u;
                    script_pop_loop(runner);
                    runner->pc = after;
                    return 0;
                }

                if (script_get_list_item_value(runner, top->for_list_name, next_index, &item_value) != 0 ||
                    script_set_user_var(runner, top->for_var, item_value ? item_value : "") != 0)
                {
                    script_error(runner, "for list iteration failed");
                    return -1;
                }

                top->for_list_index = next_index;
                ++runner->pc;
                return 0;
            }

            {
                double next = top->for_current + top->for_step;
                int keep_running = (top->for_step > 0.0) ? (next <= top->for_end) : (next >= top->for_end);
                char value_text[DIHOS_SCRIPT_VAR_VALUE_CAP];

                if (!keep_running)
                {
                    uint32_t after = top->end_line + 1u;
                    script_pop_loop(runner);
                    runner->pc = after;
                    return 0;
                }

                top->for_current = next;
                script_double_to_text(next, value_text, sizeof(value_text));
                if (script_set_user_var(runner, top->for_var, value_text) != 0)
                {
                    script_error(runner, "for loop variable update failed");
                    return -1;
                }
                ++runner->pc;
                return 0;
            }
        }
        else
        {
            uint32_t end_line = 0u;
            char var_name[DIHOS_SCRIPT_VAR_NAME_CAP];
            char list_name[DIHOS_SCRIPT_VAR_NAME_CAP];

            if (script_parse_for_list_header(line, var_name, sizeof(var_name),
                                             list_name, sizeof(list_name)) == 0)
            {
                uint32_t list_count = 0u;
                const char *item_value = 0;

                if (script_get_list_count(runner, list_name, &list_count) != 0)
                {
                    script_error(runner, "for list is undefined");
                    return -1;
                }
                if (script_find_matching_end(runner, runner->pc + 1u, &end_line) != 0)
                {
                    script_error(runner, "for is missing end");
                    return -1;
                }
                if (list_count == 0u)
                {
                    runner->pc = end_line + 1u;
                    return 0;
                }
                if (script_push_loop(runner, SCRIPT_LOOP_FOR, runner->pc, end_line) != 0)
                {
                    script_error(runner, "too many nested loops");
                    return -1;
                }

                top = script_top_loop(runner);
                script_copy(top->for_var, sizeof(top->for_var), var_name);
                script_copy(top->for_list_name, sizeof(top->for_list_name), list_name);
                top->for_list_mode = 1u;
                top->for_list_index = 1u;
                top->for_list_count = list_count;
                top->for_initialized = 1u;

                if (script_get_list_item_value(runner, list_name, 1u, &item_value) != 0 ||
                    script_set_user_var(runner, var_name, item_value ? item_value : "") != 0)
                {
                    script_error(runner, "for loop variable set failed");
                    return -1;
                }

                ++runner->pc;
                return 0;
            }

            {
                double from_value = 0.0;
                double to_value = 0.0;
                double step_value = 1.0;
                int keep_running = 0;
                char value_text[DIHOS_SCRIPT_VAR_VALUE_CAP];

                if (script_parse_for_header(line, var_name, sizeof(var_name),
                                            &from_value, &to_value, &step_value) != 0)
                {
                    script_error(runner, "invalid for syntax");
                    return -1;
                }
                if (step_value == 0.0)
                {
                    script_error(runner, "for step cannot be zero");
                    return -1;
                }

                keep_running = (step_value > 0.0) ? (from_value <= to_value) : (from_value >= to_value);
                if (script_find_matching_end(runner, runner->pc + 1u, &end_line) != 0)
                {
                    script_error(runner, "for is missing end");
                    return -1;
                }

                if (!keep_running)
                {
                    runner->pc = end_line + 1u;
                    return 0;
                }

                if (script_push_loop(runner, SCRIPT_LOOP_FOR, runner->pc, end_line) != 0)
                {
                    script_error(runner, "too many nested loops");
                    return -1;
                }

                top = script_top_loop(runner);
                script_copy(top->for_var, sizeof(top->for_var), var_name);
                top->for_list_mode = 0u;
                top->for_current = from_value;
                top->for_end = to_value;
                top->for_step = step_value;
                top->for_initialized = 1u;

                script_double_to_text(from_value, value_text, sizeof(value_text));
                if (script_set_user_var(runner, var_name, value_text) != 0)
                {
                    script_error(runner, "for loop variable set failed");
                    return -1;
                }
            }

            ++runner->pc;
            return 0;
        }
    }

    if (kind == SCRIPT_BLOCK_END)
    {
        dihos_script_loop_frame *top_loop = script_top_loop(runner);
        dihos_script_call_frame *frame = script_current_frame(runner);

        if (top_loop && top_loop->end_line == runner->pc)
        {
            runner->pc = top_loop->start_line;
            return 0;
        }

        if (frame)
        {
            int fn_index = (int)frame->function_index;
            if (fn_index >= 0 &&
                (uint32_t)fn_index < runner->function_count &&
                runner->functions[fn_index].end_line == runner->pc)
            {
                if (script_return_from_function(runner, "") != 0)
                {
                    script_error(runner, "function return failed");
                    return -1;
                }
                return 0;
            }
        }

        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "let"))
    {
        char *assignment = script_trim(line + 3u);
        char *eq = strchr(assignment, '=');

        if (!eq)
        {
            script_error(runner, "let needs name=value");
            return -1;
        }
        *eq = 0;
        if (script_set_user_var(runner, script_trim(assignment), script_trim(eq + 1u)) != 0)
        {
            script_error(runner, "invalid variable name or too many variables");
            return -1;
        }
        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "list"))
    {
        char *cursor = line + 4u;
        char *name = script_next_token(&cursor);
        char *item = 0;
        const char *items[DIHOS_SCRIPT_MAX_VARS];
        uint32_t item_count = 0u;
        uint32_t previous_count = 0u;
        char count_name[DIHOS_SCRIPT_VAR_NAME_CAP];
        char count_text[16];

        if (!name || !script_var_declaration_valid(name))
        {
            script_error(runner, "list needs a variable name");
            return -1;
        }

        while ((item = script_next_token(&cursor)) != 0)
        {
            if (item_count >= (uint32_t)(sizeof(items) / sizeof(items[0])))
            {
                script_error(runner, "list has too many items");
                return -1;
            }
            items[item_count++] = item;
        }

        if (script_get_list_count(runner, name, &previous_count) != 0)
            previous_count = 0u;

        if (script_build_list_suffix_name(name, "count", count_name, sizeof(count_name)) != 0)
        {
            script_error(runner, "list name is too long");
            return -1;
        }
        script_u32_to_dec(item_count, count_text, sizeof(count_text));
        if (script_set_user_var(runner, count_name, count_text) != 0)
        {
            script_error(runner, "unable to store list");
            return -1;
        }

        for (uint32_t idx = 1u; idx <= item_count; ++idx)
        {
            char item_name[DIHOS_SCRIPT_VAR_NAME_CAP];
            if (script_build_list_index_name(name, idx, item_name, sizeof(item_name)) != 0 ||
                script_set_user_var(runner, item_name, items[idx - 1u]) != 0)
            {
                script_error(runner, "unable to store list item");
                return -1;
            }
        }

        for (uint32_t idx = item_count + 1u; idx <= previous_count; ++idx)
        {
            char item_name[DIHOS_SCRIPT_VAR_NAME_CAP];
            if (script_build_list_index_name(name, idx, item_name, sizeof(item_name)) == 0)
                script_unset_user_var(runner, item_name);
        }

        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "add"))
    {
        if (script_handle_math_op(runner, line, "add", 1) != 0)
        {
            script_error(runner, "add needs output plus one or two numeric operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "sub"))
    {
        if (script_handle_math_op(runner, line, "sub", 2) != 0)
        {
            script_error(runner, "sub needs output plus one or two numeric operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "mul"))
    {
        if (script_handle_math_op(runner, line, "mul", 3) != 0)
        {
            script_error(runner, "mul needs output plus one or two numeric operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "div"))
    {
        if (script_handle_math_op(runner, line, "div", 4) != 0)
        {
            script_error(runner, "div needs output plus operands and non-zero divisor");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "pow"))
    {
        if (script_handle_math_op(runner, line, "pow", 5) != 0)
        {
            script_error(runner, "pow needs output plus operands and integer exponent");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "mod"))
    {
        if (script_handle_int_binary_op(runner, line, "mod", 1) != 0)
        {
            script_error(runner, "mod needs output plus operands and non-zero divisor");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "and"))
    {
        if (script_handle_bool_binary_op(runner, line, "and", 1) != 0)
        {
            script_error(runner, "and needs output plus one or two boolean operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "nand"))
    {
        if (script_handle_bool_binary_op(runner, line, "nand", 2) != 0)
        {
            script_error(runner, "nand needs output plus one or two boolean operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "or"))
    {
        if (script_handle_bool_binary_op(runner, line, "or", 3) != 0)
        {
            script_error(runner, "or needs output plus one or two boolean operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "xor"))
    {
        if (script_handle_bool_binary_op(runner, line, "xor", 4) != 0)
        {
            script_error(runner, "xor needs output plus one or two boolean operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "nor"))
    {
        if (script_handle_bool_binary_op(runner, line, "nor", 5) != 0)
        {
            script_error(runner, "nor needs output plus one or two boolean operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "not"))
    {
        if (script_handle_int_not_op(runner, line) != 0)
        {
            script_error(runner, "not needs output and optional boolean value");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "band"))
    {
        if (script_handle_int_binary_op(runner, line, "band", 2) != 0)
        {
            script_error(runner, "band needs output plus one or two integer operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "bnand"))
    {
        if (script_handle_int_binary_op(runner, line, "bnand", 9) != 0)
        {
            script_error(runner, "bnand needs output plus one or two integer operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "bor"))
    {
        if (script_handle_int_binary_op(runner, line, "bor", 3) != 0)
        {
            script_error(runner, "bor needs output plus one or two integer operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "bxor"))
    {
        if (script_handle_int_binary_op(runner, line, "bxor", 4) != 0)
        {
            script_error(runner, "bxor needs output plus one or two integer operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "bnor"))
    {
        if (script_handle_int_binary_op(runner, line, "bnor", 10) != 0)
        {
            script_error(runner, "bnor needs output plus one or two integer operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "bnot"))
    {
        if (script_handle_int_bnot_op(runner, line) != 0)
        {
            script_error(runner, "bnot needs output and optional integer value");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "shl"))
    {
        if (script_handle_int_binary_op(runner, line, "shl", 5) != 0)
        {
            script_error(runner, "shl needs output plus operands and non-negative count");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "shr"))
    {
        if (script_handle_int_binary_op(runner, line, "shr", 6) != 0)
        {
            script_error(runner, "shr needs output plus operands and non-negative count");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "rol"))
    {
        if (script_handle_int_binary_op(runner, line, "rol", 7) != 0)
        {
            script_error(runner, "rol needs output plus operands and non-negative count");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "ror"))
    {
        if (script_handle_int_binary_op(runner, line, "ror", 8) != 0)
        {
            script_error(runner, "ror needs output plus operands and non-negative count");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "abs"))
    {
        if (script_handle_abs_op(runner, line) != 0)
        {
            script_error(runner, "abs needs output and optional numeric value");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "cmp"))
    {
        if (script_handle_compare_op(runner, line, "cmp", 1) != 0)
        {
            script_error(runner, "cmp needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "eq"))
    {
        if (script_handle_compare_op(runner, line, "eq", 2) != 0)
        {
            script_error(runner, "eq needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "neq"))
    {
        if (script_handle_compare_op(runner, line, "neq", 3) != 0)
        {
            script_error(runner, "neq needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "lt"))
    {
        if (script_handle_compare_op(runner, line, "lt", 4) != 0)
        {
            script_error(runner, "lt needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "lte"))
    {
        if (script_handle_compare_op(runner, line, "lte", 5) != 0)
        {
            script_error(runner, "lte needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "gt"))
    {
        if (script_handle_compare_op(runner, line, "gt", 6) != 0)
        {
            script_error(runner, "gt needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "gte"))
    {
        if (script_handle_compare_op(runner, line, "gte", 7) != 0)
        {
            script_error(runner, "gte needs output plus one or two operands");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "unset"))
    {
        char *name = script_trim(line + 5u);

        if (!script_name_valid(name))
        {
            script_error(runner, "unset needs a variable name");
            return -1;
        }
        script_unset_user_var(runner, name);
        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "seed"))
    {
        char *seed_text = script_trim(line + 4u);
        int seed_value = 0;

        if (seed_text && seed_text[0])
        {
            if (script_parse_i32(seed_text, &seed_value) != 0)
            {
                script_error(runner, "seed needs a numeric value");
                return -1;
            }
            script_rng_seed(runner, (uint32_t)seed_value);
        }
        else
        {
            script_rng_seed(runner, (uint32_t)dihos_time_ticks());
        }

        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "rand"))
    {
        char *cursor = line + 4u;
        char *name = script_next_token(&cursor);
        char *a_text = script_next_token(&cursor);
        char *b_text = script_next_token(&cursor);
        char value_text[16];
        int value = 0;

        if (!name || !script_var_target_valid(name))
        {
            script_error(runner, "rand needs a variable name");
            return -1;
        }

        if (!a_text)
        {
            value = (int)(script_rng_next(runner) & 0x7FFFFFFFu);
        }
        else if (!b_text)
        {
            int max_value = 0;
            uint32_t span = 0u;

            if (script_parse_i32(a_text, &max_value) != 0 || max_value < 0)
            {
                script_error(runner, "rand max must be a non-negative integer");
                return -1;
            }

            span = (uint32_t)max_value + 1u;
            value = (int)script_rng_bounded(runner, span);
        }
        else
        {
            int min_value = 0;
            int max_value = 0;
            int64_t span64 = 0;
            uint32_t offset = 0u;

            if (script_parse_i32(a_text, &min_value) != 0 || script_parse_i32(b_text, &max_value) != 0)
            {
                script_error(runner, "rand range needs numeric min and max");
                return -1;
            }
            if (min_value > max_value)
            {
                script_error(runner, "rand range requires min <= max");
                return -1;
            }

            span64 = (int64_t)max_value - (int64_t)min_value + 1;
            if (span64 <= 0 || span64 > 0x100000000LL)
            {
                script_error(runner, "rand range is too large");
                return -1;
            }

            offset = script_rng_bounded(runner, (uint32_t)span64);
            value = min_value + (int)offset;
        }

        script_i32_to_dec(value, value_text, sizeof(value_text));
        if (script_set_user_var(runner, name, value_text) != 0)
        {
            script_error(runner, "invalid variable name or too many variables");
            return -1;
        }

        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "pick"))
    {
        char *cursor = line + 4u;
        char *name = script_next_token(&cursor);
        char *option = 0;
        const char *choices[16];
        uint32_t choice_count = 0u;
        uint32_t picked = 0u;

        if (!name || !script_var_target_valid(name))
        {
            script_error(runner, "pick needs a variable name");
            return -1;
        }

        while ((option = script_next_token(&cursor)) != 0)
        {
            if (choice_count >= (uint32_t)(sizeof(choices) / sizeof(choices[0])))
            {
                script_error(runner, "pick supports up to 16 options");
                return -1;
            }
            choices[choice_count++] = option;
        }

        if (choice_count == 0u)
        {
            script_error(runner, "pick needs at least one option");
            return -1;
        }

        picked = script_rng_bounded(runner, choice_count);
        if (script_set_user_var(runner, name, choices[picked]) != 0)
        {
            script_error(runner, "invalid variable name or too many variables");
            return -1;
        }

        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "goto"))
    {
        char *label = script_trim(line + 4u);
        uint32_t target = 0u;

        if (!script_name_valid(label) || script_find_label(runner, label, &target, script_module_at(runner, runner->pc)) != 0)
        {
            script_error(runner, "unknown goto label");
            return -1;
        }

        if (script_module_at(runner, runner->pc))
        {
            const dihos_script_call_frame *frame = script_current_frame(runner);
            const dihos_script_function *fn = &runner->functions[frame->function_index];
            if (target < fn->entry_line || target >= fn->end_line)
            {
                script_error(runner, "library goto must stay inside the function");
                return -1;
            }
        }
        runner->loop_depth = runner->call_depth ? script_current_frame(runner)->loop_depth_base : 0u;
        runner->pc = target + 1u;
        script_set_status(runner, 0);
        return 0;
    }

    if (strcmp(line, "break") == 0)
    {
        dihos_script_loop_frame *top = script_top_loop(runner);
        uint32_t after = 0u;

        if (!top)
        {
            script_error(runner, "break is only valid inside loops");
            return -1;
        }

        after = top->end_line + 1u;
        script_pop_loop(runner);
        runner->pc = after;
        script_set_status(runner, 0);
        return 0;
    }

    if (strcmp(line, "continue") == 0)
    {
        dihos_script_loop_frame *top = script_top_loop(runner);

        if (!top)
        {
            script_error(runner, "continue is only valid inside loops");
            return -1;
        }

        runner->pc = top->end_line;
        script_set_status(runner, 0);
        return 0;
    }

    if (script_keyword(line, "input"))
    {
        char *cursor = line + 5u;
        char *name = script_next_token(&cursor);
        char *prompt = script_parse_text_tail(cursor);

        if (!name || !script_var_target_valid(name))
        {
            script_error(runner, "input needs a variable name");
            return -1;
        }

        script_copy(runner->input_var, sizeof(runner->input_var), name);
        script_copy(runner->input_prompt, sizeof(runner->input_prompt),
                    (prompt && prompt[0]) ? prompt : "input> ");
        runner->waiting_input = 1u;
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "help"))
    {
        script_print_help(runner);
        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "title"))
    {
        char *value = script_parse_text_tail(line + 5u);
        if (!value || !value[0])
        {
            script_error(runner, "title needs text");
            return -1;
        }

        dihos_shell_session_set_title(runner->session, value);
        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "wait"))
    {
        char *seconds_text = script_trim(line + 4u);
        double seconds = 0.0;
        uint64_t delay_ticks = 0u;
        double ticks_f = 0.0;

        if (!seconds_text || !seconds_text[0])
        {
            script_error(runner, "wait needs a seconds value");
            return -1;
        }
        if (script_parse_double(seconds_text, &seconds) != 0 || seconds < 0.0)
        {
            script_error(runner, "wait needs a non-negative numeric value");
            return -1;
        }

        ticks_f = seconds * (double)DIHOS_TIME_TICKS_PER_SECOND;
        delay_ticks = (uint64_t)(ticks_f + 0.5);
        runner->waiting_sleep = 1u;
        runner->sleep_until_tick = dihos_time_ticks() + delay_ticks;
        script_set_status(runner, 0);
        ++runner->pc;
        return 0;
    }

    if (script_keyword(line, "call") || script_module_word(line))
    {
        char *cursor = script_keyword(line, "call") ? line + 4u : line;
        char *fn_name = script_next_token(&cursor);
        char *token = 0;
        char *call_args[DIHOS_SCRIPT_FUNC_MAX_ARGS];
        uint32_t call_arg_count = 0u;
        char return_target[DIHOS_SCRIPT_VAR_NAME_CAP];
        int fn_index = -1;
        dihos_script_call_frame *frame = 0;
        uint32_t i = 0u;

        return_target[0] = 0;
        uint8_t module = script_module_at(runner, runner->pc);
        char *member = fn_name ? strchr(fn_name, ':') : 0;
        if (member)
        {
            *member++ = 0;
            const int import = script_import_index(runner, module, fn_name);
            if (import < 0)
            {
                script_error(runner, "library namespace is not included");
                return -1;
            }
            module = runner->imports[import].target;
            fn_name = member;
            if (module == SCRIPT_BUILTIN_GUI) return script_gui_call(runner, member, cursor);
        }
        if (!fn_name || !script_name_valid(fn_name))
        {
            script_error(runner, "call needs a function name");
            return -1;
        }

        while ((token = script_next_token(&cursor)) != 0)
        {
            if (strcmp(token, "->") == 0)
            {
                char *target = script_next_token(&cursor);
                if (!target || script_next_token(&cursor) != 0 || !script_var_target_valid(target))
                {
                    script_error(runner, "call return target is invalid");
                    return -1;
                }
                script_copy(return_target, sizeof(return_target), target);
                break;
            }

            if (strncmp(token, "->", 2u) == 0 && token[2] != 0)
            {
                if (!script_var_target_valid(token + 2u))
                {
                    script_error(runner, "call return target is invalid");
                    return -1;
                }
                script_copy(return_target, sizeof(return_target), token + 2u);
                if (script_next_token(&cursor) != 0)
                {
                    script_error(runner, "call has extra tokens");
                    return -1;
                }
                break;
            }

            if (call_arg_count < DIHOS_SCRIPT_FUNC_MAX_ARGS)
                call_args[call_arg_count++] = token;
        }

        fn_index = script_find_function_by_name(runner, fn_name, module);
        if (fn_index < 0)
        {
            script_error(runner, "unknown function");
            return -1;
        }
        if (runner->call_depth >= DIHOS_SCRIPT_MAX_CALL_DEPTH)
        {
            script_error(runner, "function call depth limit reached");
            return -1;
        }

        frame = &runner->call_frames[runner->call_depth];
        memset(frame, 0, sizeof(*frame));
        frame->return_pc = runner->pc + 1u;
        frame->function_index = (uint32_t)fn_index;
        frame->loop_depth_base = runner->loop_depth;
        script_copy(frame->return_target, sizeof(frame->return_target), return_target);

        for (i = 0u; i < runner->functions[fn_index].arg_count; ++i)
        {
            const char *value = i < call_arg_count ? call_args[i] : "";
            if (script_set_var_in_list(frame->vars, &frame->var_count, DIHOS_SCRIPT_MAX_LOCAL_VARS,
                                       runner->functions[fn_index].arg_names[i], value) != 0)
            {
                script_error(runner, "unable to set function argument");
                return -1;
            }
        }

        ++runner->call_depth;
        runner->pc = runner->functions[fn_index].entry_line;
        script_set_status(runner, 0);
        return 0;
    }

    if (script_keyword(line, "return"))
    {
        char *value = script_trim(line + 6u);

        if (runner->call_depth == 0u)
        {
            script_error(runner, "return is only valid inside functions");
            return -1;
        }

        if (script_return_from_function(runner, value) != 0)
        {
            script_error(runner, "function return failed");
            return -1;
        }
        return 0;
    }

    if (script_keyword(line, "exit"))
    {
        char *status_text = script_trim(line + 4u);
        char *cursor = status_text;
        char *first = script_next_token(&cursor);
        int status = runner->last_status;
        char *message = 0;

        if (first && script_parse_i32(first, &status) == 0)
            message = script_trim(cursor);
        else
            message = status_text;

        runner->exit_status = status;
        script_copy(runner->exit_text, sizeof(runner->exit_text), message && message[0] ? message : "");
        runner->finished = 1u;
        runner->waiting_input = 0u;
        runner->waiting_sleep = 0u;
        runner->sleep_until_tick = 0u;
        runner->input_var[0] = 0;
        runner->input_prompt[0] = 0;
        script_set_status(runner, status);
        return 1;
    }

    {
        dihos_script_runner *previous = runner->session ? runner->session->script_runner : 0;
        if (runner->session) runner->session->script_runner = runner;
        int rc = dihos_shell_execute_script_line(runner->session, line);
        if (runner->session) runner->session->script_runner = previous;
        script_copy(cmd_scan, sizeof(cmd_scan), line);

        // Keep previous status across pure logging lines so `%status%` can still
        // refer to the prior command after a logging line.
        if (rc != 0 || !dihos_shell_is_echo_line(cmd_scan))
            script_set_status(runner, rc);

        script_copy(out_scan, sizeof(out_scan), line);
        if (script_extract_run_out_target(out_scan, out_name, sizeof(out_name)))
        {
            (void)script_set_user_var(runner, out_name,
                                      (runner->session ? runner->session->run_status_text : ""));
        }

        ++runner->pc;
        return 0;
    }
}

int dihos_script_step(dihos_script_runner *runner, uint32_t budget)
{
    uint32_t steps = 0u;

    if (!runner || !runner->loaded)
        return -1;
    if (runner->finished)
        return 1;
    if (runner->gui_wait_handle)
    {
        const int rc = script_gui_poll(runner);
        if (rc <= 0)
        {
            if (rc < 0) dihos_script_release_gui(runner);
            return rc;
        }
    }
    if (runner->waiting_input)
        return 0;
    if (runner->waiting_sleep)
    {
        if (dihos_time_ticks() < runner->sleep_until_tick)
            return 0;
        runner->waiting_sleep = 0u;
        runner->sleep_until_tick = 0u;
    }

    if (budget == 0u)
        budget = DIHOS_SCRIPT_STEP_BUDGET;

    while (!runner->finished && steps < budget)
    {
        int rc = script_step_one(runner);
        if (rc < 0)
        {
            dihos_script_release_gui(runner);
            return -1;
        }
        ++steps;
        if (runner->waiting_input || runner->waiting_sleep || runner->gui_wait_handle)
            break;
    }

    if (!runner->call_depth && runner->pc >= runner->modules[0].end && !runner->finished &&
        !runner->waiting_input && !runner->waiting_sleep && !runner->gui_wait_handle)
    {
        runner->finished = 1u;
        runner->waiting_input = 0u;
        runner->waiting_sleep = 0u;
        runner->sleep_until_tick = 0u;
        runner->input_var[0] = 0;
        runner->input_prompt[0] = 0;
        runner->exit_status = runner->last_status;
        runner->exit_text[0] = 0;
    }

    if (runner->finished) dihos_script_release_gui(runner);
    return runner->finished ? 1 : 0;
}

int dihos_script_finished(const dihos_script_runner *runner)
{
    return runner && runner->finished;
}

int dihos_script_exit_status(const dihos_script_runner *runner)
{
    return runner ? runner->exit_status : -1;
}

const char *dihos_script_exit_text(const dihos_script_runner *runner)
{
    return runner ? runner->exit_text : "";
}

int dihos_script_waiting_input(const dihos_script_runner *runner)
{
    return runner && runner->waiting_input;
}

const char *dihos_script_input_prompt(const dihos_script_runner *runner)
{
    if (!runner || !runner->waiting_input)
        return "";
    return runner->input_prompt[0] ? runner->input_prompt : "input> ";
}

int dihos_script_submit_input(dihos_script_runner *runner, const char *text)
{
    const char *submitted = text ? text : "";

    if (!runner || !runner->loaded || !runner->waiting_input || !script_name_valid(runner->input_var))
        return -1;

    if (script_set_user_var(runner, runner->input_var, submitted) != 0)
        return -1;

    script_copy(runner->stdin_text, sizeof(runner->stdin_text), submitted);
    (void)script_set_global_var(runner, "stdin", runner->stdin_text);
    runner->input_var[0] = 0;
    runner->input_prompt[0] = 0;
    runner->waiting_input = 0u;
    script_set_status(runner, 0);
    return 0;
}
