static int dihos_cmd_calculate(dihos_shell_stage *stage)
{
    const char *action = stage->name + sizeof("math ") - 1;
    int eval = !strcmp(action, "eval");
    int trig = !strcmp(action, "sin") || !strcmp(action, "cos") || !strcmp(action, "tan");
    int inverse = !strcmp(action, "asin") || !strcmp(action, "acos") ||
                  !strcmp(action, "atan") || !strcmp(action, "atan2");
    int convert = !strcmp(action, "convert");
    const char *unit = 0, *from = 0, *to = 0;
    const char *args[sizeof(stage->positional) / sizeof(stage->positional[0]) + 1];
    unsigned count = 0;
    if (stage->has_stdin) args[count++] = stage->stdin_text;
    for (unsigned i = 0; i < stage->positional_count; ++i)
    {
        const char *word = stage->positional[i];
        if ((trig || inverse) && !strncmp(word, "unit=", 5))
        {
            if (unit || (strcmp(word + 5, "degrees") && strcmp(word + 5, "radians")))
            {
                terminal_error("Specify unit=degrees or unit=radians once.");
                return -1;
            }
            unit = word + 5;
        }
        else if (convert && !strncmp(word, "from=", 5) && !from) from = word + 5;
        else if (convert && !strncmp(word, "to=", 3) && !to) to = word + 3;
        else args[count++] = word;
    }
    if (convert && (count != 1 || !from || !to || !*from || !*to ||
                    strchr(from, '"') || strchr(to, '"') || strchr(from, '\\') || strchr(to, '\\')))
    {
        terminal_error("Use math convert VALUE from=UNIT to=UNIT.");
        return -1;
    }
    if (eval && stage->has_stdin && count != 1)
    {
        terminal_error("math eval accepts an expression or piped input.");
        return -1;
    }
    unsigned radix = convert ? dihos_math_radix(from) : 0;
    int degrees = unit && !strcmp(unit, "degrees");
    char expression[DIHOS_SHELL_LINE_CAP], result[128];
    ksb b;
    ksb_init(&b, expression, sizeof(expression));
    if (inverse && degrees) ksb_puts(&b, "degrees(");
    if (!eval) { ksb_puts(&b, action); ksb_putc(&b, '('); }
    if (trig && degrees) ksb_puts(&b, "radians(");
    for (unsigned i = 0; i < count; ++i)
    {
        if (i) ksb_putc(&b, eval ? ' ' : ',');
        if (!eval) ksb_putc(&b, '(');
        if (radix && radix != 10)
        {
            // These are literal digits. In particular FF is not a SAC name.
            const char *at = args[i];
            while (dihos_is_space(*at)) ++at;
            ksb_putc(&b, '"');
            while (*at && !dihos_is_space(*at))
            {
                if (!strchr("0123456789abcdefABCDEFxXoO+-", *at))
                {
                    terminal_error("Invalid digit for the source base.");
                    return -1;
                }
                ksb_putc(&b, *at++);
            }
            while (dihos_is_space(*at)) ++at;
            if (*at) { terminal_error("Supply one integer for base conversion."); return -1; }
            ksb_putc(&b, '"');
        }
        else ksb_puts(&b, args[i]);
        if (!eval) ksb_putc(&b, ')');
    }
    if (convert)
    {
        ksb_puts(&b, ",\""); ksb_puts(&b, from);
        ksb_puts(&b, "\",\""); ksb_puts(&b, to); ksb_putc(&b, '"');
    }
    if (!eval) ksb_putc(&b, ')');
    if (degrees) ksb_putc(&b, ')');
    if (b.overflow) { terminal_error("Expression too long."); return -1; }
    if (dihos_script_calculate(stage->session, expression, result, sizeof(result), &stage->text_result))
    {
        terminal_error(result);
        return -1;
    }
    terminal_print(result);
    return 0;
}

static void dihos_print_i64(int64_t number)
{
    if (number < 0) terminal_print_inline("-");
    dihos_print_dec_value(number < 0 ? 0u - (uint64_t)number : (uint64_t)number);
}

static int dihos_text_integer(const char *value, uint32_t size, int64_t *out)
{
    const int negative = size && *value == '-';
    if (size && (*value == '-' || *value == '+')) { ++value; --size; }
    if (!size) return -1;
    const uint64_t limit = (uint64_t)INT64_MAX + negative;
    uint64_t number = 0;
    for (uint32_t i = 0; i < size; ++i)
    {
        if (value[i] < '0' || value[i] > '9') return -1;
        const uint32_t digit = (uint32_t)(value[i] - '0');
        if (number > (limit - digit) / 10u) return -1;
        number = number * 10u + digit;
    }
    *out = !negative ? (int64_t)number : number > INT64_MAX ? INT64_MIN : -(int64_t)number;
    return 0;
}

static void dihos_print_fraction(uint32_t fraction)
{
    if (!fraction) return;
    char decimal[] = {'.', (char)('0' + fraction / 100u),
                      (char)('0' + fraction / 10u % 10u),
                      (char)('0' + fraction % 10u), 0};
    for (int i = 3; decimal[i] == '0'; --i) decimal[i] = 0;
    terminal_print_inline(decimal);
}

static void dihos_print_mean(int64_t sum, uint32_t count)
{
    const uint64_t magnitude = sum < 0 ? 0u - (uint64_t)sum : (uint64_t)sum;
    const uint32_t fraction = (uint32_t)(((magnitude % count) * 1000u + count / 2u) / count);
    if (sum < 0 && (magnitude >= count || fraction)) terminal_print_inline("-");
    dihos_print_dec_value(magnitude / count + fraction / 1000u);
    dihos_print_fraction(fraction % 1000u);
}

static void dihos_print_stat(double value)
{
    unsigned exponent = 0;
    if (value < 0)
    {
        if (value <= -0.0005) terminal_print_inline("-");
        value = -value;
    }
    if (value >= 1e15)
        while (value >= 10.0) { value /= 10.0; ++exponent; }
    const uint64_t whole = (uint64_t)value;
    const uint32_t fraction = (uint32_t)((value - (double)whole) * 1000.0 + 0.5);
    if (exponent && whole == 9u && fraction == 1000u)
    {
        dihos_print_dec_value(1u);
        ++exponent;
    }
    else
    {
        dihos_print_dec_value(whole + fraction / 1000u);
        dihos_print_fraction(fraction % 1000u);
    }
    if (exponent)
    {
        terminal_print_inline("e+");
        dihos_print_dec_value(exponent);
    }
}

static double dihos_stat_sqrt(double value)
{
    if (value <= 0.0) return 0.0;
    double scale = 1.0;
    while (value >= 4.0) { value *= 0.25; scale *= 2.0; }
    while (value < 1.0) { value *= 4.0; scale *= 0.5; }
    double root = 1.0;
    for (unsigned i = 0; i < 8u; ++i)
        root = 0.5 * (root + value / root);
    return root * scale;
}

static void dihos_number_sift(int64_t *values, uint32_t root, uint32_t count)
{
    while (root < count / 2u)
    {
        uint32_t child = root * 2u + 1u;
        if (child + 1u < count && values[child] < values[child + 1u]) ++child;
        if (values[root] >= values[child]) break;
        const int64_t swap = values[root];
        values[root] = values[child];
        values[child] = swap;
        root = child;
    }
}

// Use one power-of-ten scale for the entire batch. Integer-only streams keep
// the full int64 range, including the exact even-median path below.
static unsigned dihos_decimal_places(const char *text)
{
    unsigned most = 0;
    for (; *text; ++text)
    {
        if (*text != '.') continue;
        unsigned digits = 0;
        while (text[1] >= '0' && text[1] <= '9')
        {
            ++text;
            if (++digits > 6) return 7;
        }
        if (digits > most) most = digits;
    }
    return most;
}

static int dihos_scaled_integer(const char *text, unsigned size, unsigned places, int64_t *out)
{
    if (!places) return dihos_text_integer(text, size, out);
    char digits[32];
    unsigned n = 0, fraction = 0, dot = 0, seen = 0;
    for (unsigned i = 0; i < size; ++i)
    {
        char c = text[i];
        if (c == '.' && !dot) { dot = 1; continue; }
        if (c >= '0' && c <= '9') { ++seen; fraction += dot; }
        else if (i || (c != '-' && c != '+')) return -1;
        if (n >= sizeof(digits) - 6) return -1;
        digits[n++] = c;
    }
    if (!seen || fraction > places) return -1;
    while (fraction++ < places) digits[n++] = '0';
    return dihos_text_integer(digits, n, out);
}

static void dihos_print_scaled(uint64_t magnitude, unsigned scale)
{
    dihos_print_dec_value(magnitude / scale);
    magnitude %= scale;
    if (!magnitude) return;
    char digits[9] = ".";
    unsigned i = 1;
    while (magnitude && scale > 1)
    {
        scale /= 10;
        digits[i++] = (char)('0' + magnitude / scale);
        magnitude %= scale;
    }
    terminal_print_inline(digits);
}

static void dihos_print_scaled_signed(int64_t n, unsigned scale)
{
    if (n < 0) terminal_print_inline("-");
    dihos_print_scaled(n < 0 ? 0u - (uint64_t)n : (uint64_t)n, scale);
}

static void dihos_number_median(int64_t *values, uint32_t count, unsigned scale)
{
    for (uint32_t i = count / 2u; i; --i) dihos_number_sift(values, i - 1u, count);
    for (uint32_t i = count - 1u; i; --i)
    {
        const int64_t largest = values[0];
        values[0] = values[i];
        values[i] = largest;
        dihos_number_sift(values, 0u, i);
    }
    const int64_t upper = values[count / 2u];
    if (count % 2u)
        dihos_print_scaled_signed(upper, scale);
    else
    {
        const int64_t lower = values[count / 2u - 1u];
        if (scale > 1)
        {
            int64_t whole = lower / 2 + upper / 2;
            int half = (int)(lower % 2 + upper % 2);
            whole += half / 2;
            half %= 2;
            if (whole < 0 || (!whole && half < 0)) terminal_print_inline("-");
            uint64_t mag = whole < 0 ? 0u - (uint64_t)whole : (uint64_t)whole;
            if (half && ((whole < 0 && half > 0) || (whole > 0 && half < 0))) --mag;
            if (!half) dihos_print_scaled(mag, scale);
            else
            {
                dihos_print_dec_value(mag / scale);
                char decimal[10] = ".";
                unsigned i = 1;
                while (scale > 1) { scale /= 10; decimal[i++] = (char)('0' + mag / scale % 10); }
                decimal[i] = '5';
                terminal_print_inline(decimal);
            }
            return;
        }
        int64_t mid = lower / 2 + upper / 2;
        const int64_t halves = lower % 2 + upper % 2;
        mid += halves / 2;
        if (halves % 2)
        {
            const int negative = mid < 0 || (!mid && halves < 0);
            if (mid < 0 && halves > 0) ++mid;
            else if (mid > 0 && halves < 0) --mid;
            if (!mid && negative) terminal_print_inline("-");
            dihos_print_i64(mid);
            terminal_print_inline(".5");
        }
        else dihos_print_i64(mid);
    }
}

static int dihos_cmd_numbers(dihos_shell_stage *stage)
{
    const char *action = stage->name + sizeof("math ") - 1u;
    const int average = !strcmp(action, "average") || !strcmp(action, "mean");
    const int total = !strcmp(action, "sum");
    const int count_only = !strcmp(action, "count");
    const int median = !strcmp(action, "median");
    const int summary = !strcmp(action, "summary");
    const int variance = !strcmp(action, "variance");
    const int deviation = !strcmp(action, "stddev");
    const int spread = summary || variance || deviation;
    if ((!stage->has_stdin && !stage->positional_count) ||
        (stage->has_stdin && stage->positional_count))
    {
        terminal_error("Give numbers as arguments or pipe one number per line.");
        return -1;
    }

    unsigned places = stage->has_stdin ? dihos_decimal_places(stage->stdin_text) : 0;
    for (unsigned i = 0; i < stage->positional_count; ++i)
    {
        unsigned digits = dihos_decimal_places(stage->positional[i]);
        if (digits > places) places = digits;
    }
    if (places > 6) { terminal_error("Use at most six decimal places."); return -1; }
    unsigned scale = 1;
    for (unsigned i = 0; i < places; ++i) scale *= 10;
    enum { MEDIAN_LIMIT = 65536 };
    unsigned capacity = stage->has_stdin ? stage->stdin_len / 2u + 1u : stage->positional_count;
    if (capacity > MEDIAN_LIMIT) capacity = MEDIAN_LIMIT;
    const unsigned pages = median ? (unsigned)((capacity * sizeof(int64_t) + 4095u) / 4096u) : 0u;
    int64_t *values = pages ? (int64_t *)pmem_alloc_pages(pages) : 0;
    if (pages && !values)
    {
        terminal_error("Could not allocate storage for the median.");
        return -1;
    }

    int result = -1;
    int64_t sum = 0, low = 0, high = 0, anchor = 0;
    double mean = 0.0, squares = 0.0;
    uint32_t count = 0, offset = 0;
    for (uint32_t index = 0; stage->has_stdin ? offset < stage->stdin_len : index < stage->positional_count; ++index)
    {
        const char *value;
        uint32_t size;
        if (stage->has_stdin)
        {
            value = stage->stdin_text + offset;
            size = 0;
            while (offset + size < stage->stdin_len && value[size] != '\n') ++size;
            offset += size + 1u;
        }
        else
        {
            value = stage->positional[index];
            size = (uint32_t)strlen(value);
        }
        while (size && dihos_is_space(*value)) { ++value; --size; }
        while (size && dihos_is_space(value[size - 1u])) --size;
        if (stage->has_stdin && !size) continue;

        int64_t number;
        if (dihos_scaled_integer(value, size, places, &number))
        {
            char at[16];
            dihos_u64_to_dec(index + 1u, at, sizeof(at));
            dihos_error3(stage->has_stdin ? "Expected a number on line " :
                                           "Expected a number in argument ", at, ".");
            goto done;
        }
        if (!count) anchor = number;
        if (!count || number < low) low = number;
        if (!count || number > high) high = number;
        if (median)
        {
            if (count == capacity)
            {
                terminal_error("math median accepts up to 65536 values.");
                goto done;
            }
            values[count] = number;
        }
        if (total || average)
        {
            if ((number > 0 && sum > INT64_MAX - number) ||
                (number < 0 && sum < INT64_MIN - number))
            {
                terminal_error("The total exceeds the signed 64-bit range.");
                goto done;
            }
            sum += number;
        }
        ++count;
        if (spread)
        {
            /* Shift by the first value before converting to preserve small differences. */
            const double shifted = number >= anchor ? (double)((uint64_t)number - (uint64_t)anchor) :
                                                       -(double)((uint64_t)anchor - (uint64_t)number);
            const double delta = shifted - mean;
            mean += delta / count;
            squares += delta * (shifted - mean);
        }
    }

    if (!count && !total && !count_only)
    {
        terminal_error("This operation needs at least one number.");
        goto done;
    }
    if (total) dihos_print_scaled_signed(sum, scale);
    else if (average && places) dihos_print_stat((double)sum / count / scale);
    else if (average) dihos_print_mean(sum, count);
    else if (count_only) dihos_print_dec_value(count);
    else if (!strcmp(action, "min")) dihos_print_scaled_signed(low, scale);
    else if (!strcmp(action, "max")) dihos_print_scaled_signed(high, scale);
    else if (!strcmp(action, "range")) dihos_print_scaled((uint64_t)high - (uint64_t)low, scale);
    else if (median) dihos_number_median(values, count, scale);
    else
    {
        const double population_variance = squares > 0.0 ? squares / count / scale / scale : 0.0;
        if (summary)
        {
            terminal_print_inline("Count: "); dihos_print_dec_value(count);
            terminal_print_inline("\nMin: "); dihos_print_scaled_signed(low, scale);
            terminal_print_inline("\nMax: "); dihos_print_scaled_signed(high, scale);
            terminal_print_inline("\nRange: "); dihos_print_scaled((uint64_t)high - (uint64_t)low, scale);
            terminal_print_inline("\nAverage: "); dihos_print_stat(((double)anchor + mean) / scale);
            terminal_print_inline("\nVariance: "); dihos_print_stat(population_variance);
            terminal_print_inline("\nStddev: ");
        }
        dihos_print_stat(variance ? population_variance : dihos_stat_sqrt(population_variance));
    }
    terminal_print_inline("\n");
    result = 0;
done:
    if (values) pmem_free_pages(values, pages);
    return result;
}

enum { DIHOS_FREQUENCY_SLOTS = 2048, DIHOS_FREQUENCY_LIMIT = DIHOS_FREQUENCY_SLOTS / 2 };
typedef struct dihos_frequency_entry
{
    uint32_t start, length, count;
} dihos_frequency_entry;

static int dihos_cmd_text_frequency(dihos_shell_stage *stage)
{
    if (stage->named_count || stage->positional_count ||
        dihos_require_stdin(stage, "text frequency needs piped input")) return -1;
    const uint32_t bytes = sizeof(dihos_frequency_entry) * DIHOS_FREQUENCY_SLOTS +
                           sizeof(uint16_t) * DIHOS_FREQUENCY_LIMIT;
    const uint32_t pages = (bytes + 4095u) / 4096u;
    dihos_frequency_entry *entries = (dihos_frequency_entry *)pmem_alloc_pages(pages);
    if (!entries) { terminal_error("Could not allocate the frequency table."); return -1; }
    memset(entries, 0, bytes);
    uint16_t *order = (uint16_t *)(entries + DIHOS_FREQUENCY_SLOTS);
    uint32_t used = 0;
    int result = 0;
    const char *text = stage->stdin_text;
    for (uint32_t start = 0; start < stage->stdin_len;)
    {
        uint32_t end = start;
        uint32_t hash = 2166136261u;
        while (end < stage->stdin_len && text[end] != '\n') ++end;
        const uint32_t next = end + 1u;
        if (end > start && text[end - 1u] == '\r') --end;
        const uint32_t length = end - start;
        if (length)
        {
            for (uint32_t i = start; i < end; ++i) hash = (hash ^ (uint8_t)text[i]) * 16777619u;
            uint32_t slot = hash % DIHOS_FREQUENCY_SLOTS;
            while (entries[slot].count &&
                   (entries[slot].length != length || memcmp(text + entries[slot].start, text + start, length)))
                slot = (slot + 1u) % DIHOS_FREQUENCY_SLOTS;
            if (!entries[slot].count)
            {
                if (used == DIHOS_FREQUENCY_LIMIT)
                {
                    terminal_error("text frequency supports up to 1024 distinct lines.");
                    result = -1;
                    break;
                }
                entries[slot].start = start;
                entries[slot].length = length;
                order[used++] = (uint16_t)slot;
            }
            ++entries[slot].count;
        }
        start = next;
    }
    if (!result)
        for (uint32_t i = 0; i < used; ++i)
        {
            const dihos_frequency_entry *entry = &entries[order[i]];
            dihos_emit_text_span(text + entry->start, entry->length, 0u);
            terminal_print_inline(" ");
            dihos_print_dec_value(entry->count);
            terminal_print_inline("\n");
        }
    pmem_free_pages(entries, pages);
    return result;
}
