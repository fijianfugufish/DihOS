// Bounded real-valued functions for the freestanding kernel and host harness.
// Angles use radians after conversion. Every loop has an explicit bound or
// reduces a finite input already range-checked by sac_numeric.
static const struct { const char *name; int arity; } sac_math_functions[] = {
#define SAC_MATH(name, arity, description) {#name, arity},
#include "dihos_math_commands.inc"
#undef SAC_MATH
    {"sum", 1}, {"mean", 1}, {"average", 1}, {"min", 1}, {"max", 1},
    {"variance", 1}, {"stddev", 1}, {"count", 1}, {"range", 1}
};

static int sac_math_arity(const char *name)
{
    for (unsigned i = 0; i < sizeof(sac_math_functions) / sizeof(*sac_math_functions); ++i)
        if (!strcmp(name, sac_math_functions[i].name)) return sac_math_functions[i].arity;
    return 0;
}

static double sac_root(double x)
{
    if (x <= 0) return 0;
    double scale = 1;
    while (x >= 4) { x *= .25; scale *= 2; }
    while (x < 1) { x *= 4; scale *= .5; }
    double guess = 1;
    for (int i = 0; i < 8; ++i) guess = .5 * (guess + x / guess);
    return scale * guess;
}

static double sac_log_real(double x)
{
    int exponent = 0;
    while (x >= 2) { x *= .5; ++exponent; }
    while (x < 1) { x *= 2; --exponent; }
    // ln(x) = 2 atanh((x-1)/(x+1)), with |z| <= 1/3.
    double z = (x - 1) / (x + 1), term = z, sum = z;
    for (int i = 3; i <= 35; i += 2) { term *= z*z; sum += term / i; }
    return 2*sum + exponent * 0.69314718055994530942;
}

static double sac_exp_real(double x)
{
    int n = (int)(x / 0.69314718055994530942);
    x -= n * 0.69314718055994530942;
    double term = 1, sum = 1;
    for (int i = 1; i <= 18; ++i) { term *= x / i; sum += term; }
    while (n < 0) { sum *= .5; ++n; }
    while (n > 0) { sum *= 2; --n; }
    return sum;
}

static sac_value sac_real_power(sac_parser *p, double x, double y)
{
    if (x < 0) return sac_fail(p, "use root for an odd root of a negative value");
    if (!x) return y > 0 ? sac_numeric(p, 0, 1) : sac_fail(p, "zero cannot have a negative power");
    double exponent = y * sac_log_real(x);
    if (exponent > 28 || exponent < -700) return sac_fail(p, "power outside supported range");
    return sac_numeric(p, sac_exp_real(exponent), 1);
}

static const double sac_pi = 3.14159265358979323846;

// Reduce to |t| <= tan(pi/8) before evaluating the alternating series.
static double sac_atan_real(double x)
{
    double t = x < 0 ? -x : x;
    int reciprocal = t > 1;
    if (reciprocal) t = 1 / t;
    int shift = t > 0.414213562373095;
    if (shift) t = (t - 1) / (t + 1);
    double term = t, sum = t;
    for (int i = 3; i <= 41; i += 2) { term *= -t*t; sum += term / i; }
    if (shift) sum += sac_pi / 4;
    if (reciprocal) sum = sac_pi / 2 - sum;
    return x < 0 ? -sum : sum;
}

static double sac_atan2_real(double y, double x)
{
    if (!x) return y < 0 ? -sac_pi / 2 : sac_pi / 2;
    double angle = sac_atan_real(y / x);
    if (x < 0) angle += y < 0 ? -sac_pi : sac_pi;
    return angle;
}

static sac_value sac_hyperbolic(sac_parser *p, const char *name, double x)
{
    double t = x < 0 ? -x : x;
    int tangent = !strcmp(name, "tanh");
    if (tangent && t > 20) return sac_numeric(p, x < 0 ? -1 : 1, 1);
    if (t > 29) return sac_fail(p, "hyperbolic result outside supported range");
    double pos = sac_exp_real(t), neg = 1 / pos;
    if (!strcmp(name, "cosh")) return sac_numeric(p, (pos + neg) / 2, 1);
    if (t < 1e-8) return sac_numeric(p, x, 1);
    double result = (pos - neg) / (tangent ? pos + neg : 2);
    return sac_numeric(p, x < 0 ? -result : result, 1);
}

static sac_value sac_trig(sac_parser *p, const char *name, double x)
{
    if (x > 1e6 || x < -1e6) return sac_fail(p, "angle exceeds supported range");
    int quadrant = (int)(x * 0.63661977236758134 + (x < 0 ? -.5 : .5));
    x = x == quadrant * (sac_pi / 2) ? 0 : (x - quadrant * 1.57079632673412561417) - quadrant * 6.077100506506192e-11;
    double s = x, c = 1, st = x, ct = 1;
    for (int i = 2; i <= 18; i += 2)
    {
        st *= -x*x / (i * (i + 1));
        ct *= -x*x / ((i - 1) * i);
        s += st;
        c += ct;
    }
    if (quadrant & 1) { double old = s; s = c; c = -old; }
    if (quadrant & 2) { s = -s; c = -c; }
    if (!strcmp(name, "sin")) return sac_numeric(p, s, 1);
    if (!strcmp(name, "cos")) return sac_numeric(p, c, 1);
    if (c > -1e-14 && c < 1e-14) return sac_fail(p, "tangent undefined at this angle");
    return sac_numeric(p, s / c, 1);
}

static sac_value sac_list_stat(sac_parser *p, const char *name, sac_value list)
{
    if (list.kind != SAC_LIST) return sac_fail(p, "expected a list");
    if (!strcmp(name, "count")) return sac_numeric(p, list.number, 0);
    if (!list.number && strcmp(name, "sum")) return sac_fail(p, "empty list");
    double sum = 0, mean = 0, m2 = 0, low = 0, high = 0;
    const char *cursor = sac_records(list);
    for (unsigned i = 0; i < (unsigned)list.number; ++i)
    {
        const char *key;
        sac_value item = sac_next_record(&cursor, &key);
        double x = item.number;
        if (item.kind == SAC_STRING)
        {
            if (script_parse_double(item.text, &x) || !(x >= -1e12 && x <= 1e12))
                return sac_fail(p, "non-numeric list item");
        }
        else if (item.kind > SAC_FLOAT) return sac_fail(p, "non-numeric list item");
        if (!i || x < low) low = x;
        if (!i || x > high) high = x;
        sum += x;
        double delta = x - mean;
        mean += delta / (i + 1);
        m2 += delta * (x - mean);
    }
    if (!strcmp(name, "sum")) return sac_numeric(p, sum, 0);
    if (!strcmp(name, "min")) return sac_numeric(p, low, 0);
    if (!strcmp(name, "max")) return sac_numeric(p, high, 0);
    if (!strcmp(name, "range")) return sac_numeric(p, high - low, 0);
    if (!strcmp(name, "variance")) return sac_numeric(p, m2/list.number, 1);
    if (!strcmp(name, "stddev")) return sac_numeric(p, sac_root(m2/list.number), 1);
    return sac_numeric(p, mean, 1);
}

static sac_value sac_math_apply(sac_parser *p, const char *name, sac_value a, sac_value b)
{
    if (!strcmp(name, "add")) return sac_apply(p, OP_ADD, a, b);
    if (!strcmp(name, "sub")) return sac_apply(p, OP_SUB, a, b);
    if (!strcmp(name, "mul")) return sac_apply(p, OP_MUL, a, b);
    if (!strcmp(name, "div")) return sac_apply(p, OP_DIV, a, b);
    if (!strcmp(name, "pow")) return sac_apply(p, OP_POWER, a, b);
    if (!strcmp(name, "mod")) return sac_apply(p, OP_MOD, a, b);
    if (!strcmp(name, "sum") || !strcmp(name, "mean") || !strcmp(name, "average") ||
        !strcmp(name, "min") || !strcmp(name, "max") || !strcmp(name, "count") ||
        !strcmp(name, "variance") || !strcmp(name, "stddev") || !strcmp(name, "range"))
        return sac_list_stat(p, name, a);
    if (a.kind > SAC_FLOAT) return sac_fail(p, "expected a real number");
    double x = a.number;
    if (sac_math_arity(name) == 2 && b.kind > SAC_FLOAT) return sac_fail(p, "expected two real numbers");
    if (!strcmp(name, "degrees")) return sac_numeric(p, x * (180 / sac_pi), 1);
    if (!strcmp(name, "radians")) return sac_numeric(p, x * (sac_pi / 180), 1);
    if (!strcmp(name, "atan")) return sac_numeric(p, sac_atan_real(x), 1);
    if (!strcmp(name, "atan2"))
    {
        if (!x && !b.number) return sac_fail(p, "angle undefined at the origin");
        return sac_numeric(p, sac_atan2_real(x, b.number), 1);
    }
    if (!strcmp(name, "asin") || !strcmp(name, "acos"))
    {
        if (x < -1 || x > 1) return sac_fail(p, "inverse sine and cosine require -1 to 1");
        double other = sac_root((1 - x) * (1 + x));
        return sac_numeric(p, name[1] == 's' ? sac_atan2_real(x, other) : sac_atan2_real(other, x), 1);
    }
    if (!strcmp(name, "sinh") || !strcmp(name, "cosh") || !strcmp(name, "tanh"))
        return sac_hyperbolic(p, name, x);
    if (!strcmp(name, "hypot")) return sac_numeric(p, sac_root(x*x + b.number*b.number), 1);
    if (!strcmp(name, "root"))
    {
        if (b.number < 1 || (int64_t)b.number != b.number) return sac_fail(p, "root degree must be a positive integer");
        if (x < 0 && !((int64_t)b.number & 1)) return sac_fail(p, "even root of a negative value");
        if (b.number == 1 || !x) return a;
        double result = sac_exp_real(sac_log_real(x < 0 ? -x : x) / b.number);
        return sac_numeric(p, x < 0 ? -result : result, 1);
    }
    if (!strcmp(name, "logbase") || !strcmp(name, "log2"))
    {
        double base = !strcmp(name, "log2") ? 2 : b.number;
        if (x <= 0) return sac_fail(p, "logarithm requires a positive value");
        if (base <= 0 || base == 1) return sac_fail(p, "logarithm base must be positive and different from 1");
        return sac_numeric(p, sac_log_real(x) / sac_log_real(base), 1);
    }
    if (!strcmp(name, "abs")) return sac_numeric(p, x < 0 ? -x : x, a.kind == SAC_FLOAT);
    if (!strcmp(name, "sqrt"))
        return x < 0 ? sac_fail(p, "square root requires a nonnegative value") : sac_numeric(p, sac_root(x), 1);
    if (!strcmp(name, "ln") || !strcmp(name, "log"))
    {
        if (x <= 0) return sac_fail(p, "logarithm requires a positive value");
        return sac_numeric(p, sac_log_real(x) / (name[1] == 'n' ? 1 : 2.302585092994046), 1);
    }
    if (!strcmp(name, "exp"))
        return x < -700 || x > 28 ? sac_fail(p, "exponential out of range") : sac_numeric(p, sac_exp_real(x), 1);
    if (!strcmp(name, "sin") || !strcmp(name, "cos") || !strcmp(name, "tan")) return sac_trig(p, name, x);
    if (!strcmp(name, "factorial"))
    {
        if (x < 0 || x > 14 || (int)x != x) return sac_fail(p, "factorial needs an integer from 0 to 14");
        double product = 1;
        for (int i = 2; i <= (int)x; ++i) product *= i;
        return sac_numeric(p, product, 0);
    }
    if (!strcmp(name, "gcd") || !strcmp(name, "lcm"))
    {
        if (a.kind != SAC_INT || b.kind != SAC_INT) return sac_fail(p, "expected two integers");
        int64_t u = (int64_t)(x < 0 ? -x : x);
        int64_t v = (int64_t)(b.number < 0 ? -b.number : b.number);
        double product = (double)u * v;
        while (v) { int64_t rem = u % v; u = v; v = rem; }
        return sac_numeric(p, name[0] == 'l' && u ? product / u : (double)u, 0);
    }
    int64_t truncated = (int64_t)x;
    if (!strcmp(name, "floor") && x < truncated) --truncated;
    if (!strcmp(name, "ceil") && x > truncated) ++truncated;
    if (!strcmp(name, "round")) truncated = (int64_t)(x + (x < 0 ? -.5 : .5));
    return sac_numeric(p, (double)truncated, 0);
}

// Convert via one reference unit per dimension. Temperature has an offset.
typedef struct { const char *name; unsigned dimension; double scale, offset; } sac_unit;
enum { LENGTH, MASS, TIME_SPAN, SPEED, ANGLE, TEMPERATURE, VOLUME, DATA_SIZE };
static const sac_unit sac_units[] = {
    {"mm", LENGTH, .001, 0}, {"cm", LENGTH, .01, 0}, {"m", LENGTH, 1, 0}, {"km", LENGTH, 1000, 0},
    {"in", LENGTH, .0254, 0}, {"ft", LENGTH, .3048, 0}, {"yd", LENGTH, .9144, 0}, {"mi", LENGTH, 1609.344, 0},
    {"mg", MASS, .000001, 0}, {"g", MASS, .001, 0}, {"kg", MASS, 1, 0},
    {"oz", MASS, .028349523125, 0}, {"lb", MASS, .45359237, 0},
    {"ms", TIME_SPAN, .001, 0}, {"s", TIME_SPAN, 1, 0}, {"min", TIME_SPAN, 60, 0},
    {"h", TIME_SPAN, 3600, 0}, {"day", TIME_SPAN, 86400, 0},
    {"m/s", SPEED, 1, 0}, {"km/h", SPEED, 1/3.6, 0}, {"mph", SPEED, .44704, 0},
    {"rad", ANGLE, 1, 0}, {"deg", ANGLE, .017453292519943295, 0}, {"turn", ANGLE, 6.283185307179586, 0},
    {"C", TEMPERATURE, 1, 273.15}, {"F", TEMPERATURE, 5.0/9, 459.67}, {"K", TEMPERATURE, 1, 0},
    {"ml", VOLUME, .001, 0}, {"l", VOLUME, 1, 0}, {"m3", VOLUME, 1000, 0},
    {"B", DATA_SIZE, 1, 0}, {"kB", DATA_SIZE, 1000, 0}, {"MB", DATA_SIZE, 1e6, 0}, {"GB", DATA_SIZE, 1e9, 0},
    {"KiB", DATA_SIZE, 1024, 0}, {"MiB", DATA_SIZE, 1048576, 0}, {"GiB", DATA_SIZE, 1073741824, 0}
};

unsigned dihos_math_radix(const char *unit)
{
    if (!strcmp(unit, "binary") || !strcmp(unit, "2")) return 2;
    if (!strcmp(unit, "octal") || !strcmp(unit, "8")) return 8;
    if (!strcmp(unit, "decimal") || !strcmp(unit, "10")) return 10;
    if (!strcmp(unit, "hex") || !strcmp(unit, "16")) return 16;
    return 0;
}

static sac_value sac_convert_base(sac_parser *p, sac_value value, unsigned from, unsigned to)
{
    if (!from || !to) return sac_fail(p, "choose two bases from binary, octal, decimal and hex");
    uint64_t magnitude = 0;
    int negative = 0;
    if (value.kind == SAC_STRING)
    {
        const char *digit = value.text;
        negative = *digit == '-';
        if (negative || *digit == '+') ++digit;
        if (*digit == '0' && ((from == 16 && (digit[1] == 'x' || digit[1] == 'X')) ||
                              (from == 8 && (digit[1] == 'o' || digit[1] == 'O')) ||
                              (from == 2 && (digit[1] == 'b' || digit[1] == 'B')))) digit += 2;
        if (!*digit) return sac_fail(p, "expected digits after the sign or base prefix");
        for (; *digit; ++digit)
        {
            unsigned d = *digit >= '0' && *digit <= '9' ? *digit - '0' :
                         *digit >= 'A' && *digit <= 'F' ? *digit - 'A' + 10 :
                         *digit >= 'a' && *digit <= 'f' ? *digit - 'a' + 10 : 16;
            if (d >= from) return sac_fail(p, "invalid digit for the source base");
            magnitude = magnitude * from + d;
            if (magnitude > 1000000000000ULL) return sac_fail(p, "base conversion exceeds the SAC limit of 10^12");
        }
    }
    else
    {
        if (from != 10 || value.kind > SAC_FLOAT)
            return sac_fail(p, "quote nondecimal digits in convert()");
        if ((int64_t)value.number != value.number) return sac_fail(p, "base conversion needs an integer");
        negative = value.number < 0;
        magnitude = (uint64_t)(negative ? -value.number : value.number);
    }
    negative = negative && magnitude;
    if (to == 10) return sac_numeric(p, negative ? -(double)magnitude : (double)magnitude, 0);
    char digits[48];
    unsigned n = 0;
    do
    {
        digits[n++] = "0123456789ABCDEF"[magnitude % to];
        magnitude /= to;
    } while (magnitude);
    if (negative) digits[n++] = '-';
    if (p->used + n + 1 > sizeof(p->strings)) return sac_fail(p, "base result too long");
    char *out = p->strings + p->used;
    p->used += n + 1;
    for (unsigned i = 0; i < n; ++i) out[i] = digits[n - i - 1];
    out[n] = 0;
    p->base_result = out;
    return (sac_value){SAC_STRING, 0, out};
}

static sac_value sac_convert(sac_parser *p, sac_value value, sac_value from, sac_value to)
{
    if (from.kind != SAC_STRING || to.kind != SAC_STRING)
        return sac_fail(p, "convert expects two unit strings");
    unsigned source = dihos_math_radix(from.text), dest = dihos_math_radix(to.text);
    if (source || dest) return sac_convert_base(p, value, source, dest);
    if (value.kind > SAC_FLOAT)
        return sac_fail(p, "convert expects a number and two unit strings");
    const sac_unit *a = 0, *b = 0;
    for (unsigned i = 0; i < sizeof(sac_units) / sizeof(*sac_units); ++i)
    {
        if (!strcmp(from.text, sac_units[i].name)) a = &sac_units[i];
        if (!strcmp(to.text, sac_units[i].name)) b = &sac_units[i];
    }
    if (!a || !b) return sac_fail(p, "unknown unit; check spelling and case with system help math convert");
    if (a->dimension != b->dimension) return sac_fail(p, "units measure different quantities");
    double reference = (value.number + a->offset) * a->scale;
    if (a->dimension == TEMPERATURE && reference < -1e-10)
        return sac_fail(p, "temperature below absolute zero");
    if (a->dimension == TEMPERATURE && reference < 0) reference = 0;
    double result = reference / b->scale - b->offset;
    if (a->dimension == TEMPERATURE && result > -1e-12 && result < 1e-12) result = 0;
    return sac_numeric(p, result, 1);
}

static sac_value sac_math_call(sac_parser *p, const char *name, int run)
{
    int arity = sac_math_arity(name);
    if (!arity) return sac_fail(p, "unknown expression function");
    ++p->at;
    sac_value a = sac_parse(p, 1, run), b = {0};
    if (arity >= 2)
    {
        if (*p->at != ',') return sac_fail(p, "expected second argument");
        ++p->at;
        b = sac_parse(p, 1, run);
    }
    sac_value third = {0};
    if (arity == 3)
    {
        if (*p->at != ',') return sac_fail(p, "expected destination unit");
        ++p->at;
        third = sac_parse(p, 1, run);
    }
    if (*p->at != ')') return sac_fail(p, "expected ) after arguments");
    ++p->at;
    if (p->error || !run) return (sac_value){0};
    if (arity == 3) return sac_convert(p, a, b, third);
    return sac_math_apply(p, name, a, b);
}
