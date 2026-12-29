// Fixed-code DEFLATE blocks. Match within each input chunk so a large
// source file needs only one chunk, one output buffer and a small hash table.
static int tar_byte(dihos_tar *a, unsigned byte)
{
    a->encoded[a->used++] = (char)byte;
    if (a->used != sizeof(a->encoded)) return 0;
    a->used = 0;
    return dihos_output_write(&a->output, a->encoded, sizeof(a->encoded));
}

static int tar_bits(dihos_tar *a, unsigned value, unsigned n)
{
    a->bits |= value << a->held;
    a->held += n;
    while (a->held >= 8)
    {
        if (tar_byte(a, a->bits & 255)) return -1;
        a->bits >>= 8;
        a->held -= 8;
    }
    return 0;
}

static int tar_code(dihos_tar *a, unsigned value, unsigned n)
{
    unsigned reversed = 0;
    for (unsigned i = 0; i < n; ++i) reversed = (reversed << 1) | ((value >> i) & 1);
    return tar_bits(a, reversed, n);
}

static int tar_symbol(dihos_tar *a, unsigned symbol)
{
    if (symbol < 144) return tar_code(a, 48 + symbol, 8);
    if (symbol < 256) return tar_code(a, 400 + symbol - 144, 9);
    if (symbol < 280) return tar_code(a, symbol - 256, 7);
    return tar_code(a, 192 + symbol - 280, 8);
}

static int tar_match(dihos_tar *a, unsigned length, unsigned distance)
{
    static const uint16_t lengths[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint16_t distances[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289};
    unsigned i = 28, j = 27;
    while (lengths[i] > length) --i;
    while (distances[j] > distance) --j;
    if (tar_symbol(a, 257 + i) ||
        tar_bits(a, length - lengths[i], i < 8 || i == 28 ? 0 : i / 4 - 1) ||
        tar_code(a, j, 5) || tar_bits(a, distance - distances[j], j < 4 ? 0 : j / 2 - 1)) return -1;
    return 0;
}

static int tar_write(dihos_tar *a, const char *bytes, unsigned size)
{
    if (!a->gzip) return dihos_output_write(&a->output, bytes, size);
    if (!size) return 0;
    if (size > sizeof(a->chunk) || size > TAR_GZIP_LIMIT - a->written) return -1;
    if (!a->written)
    {
        static const char header[] = {31, (char)139, 8, 0, 0, 0, 0, 0, 0, (char)255};
        memcpy(a->encoded, header, sizeof(header));
        a->used = sizeof(header);
    }
    a->written += size;
    a->crc = tar_crc(a->crc, bytes, size);
    const unsigned char *data = (const unsigned char *)bytes;
    memset(a->history, 0, sizeof(a->history));
    if (tar_bits(a, 2, 3)) return -1;
    for (unsigned i = 0; i < size;)
    {
        if (i + 2 < size)
        {
            unsigned hash = (data[i] * 251u + data[i + 1] * 31u + data[i + 2]) & 4095;
            unsigned last = a->history[hash];
            a->history[hash] = (uint16_t)(i + 1);
            if (last)
            {
                unsigned start = last - 1, n = 0;
                while (n < 258 && i + n < size && data[start + n] == data[i + n]) ++n;
                if (n >= 3)
                {
                    if (tar_match(a, n, i - start)) return -1;
                    i += n;
                    continue;
                }
            }
        }
        if (tar_symbol(a, data[i++])) return -1;
    }
    return tar_symbol(a, 256);
}

static int tar_finish_gzip(dihos_tar *a)
{
    if (tar_bits(a, 3, 3) || tar_symbol(a, 256) || tar_bits(a, 0, (8 - a->held) & 7)) return -1;
    for (unsigned i = 0; i < 4; ++i) if (tar_byte(a, a->crc >> (8 * i))) return -1;
    for (unsigned i = 0; i < 4; ++i) if (tar_byte(a, a->written >> (8 * i))) return -1;
    return dihos_output_write(&a->output, a->encoded, a->used);
}
