#include <stdint.h>
#include <stddef.h>
#include "kwrappers/ktext.h"
#include "kwrappers/kgfx.h"
#include "kwrappers/kfile.h"
#include "kwrappers/kemoji_font.h"

// PSF2 header
#pragma pack(push, 1)
typedef struct
{
    uint32_t magic; // 0x864AB572
    uint32_t version;
    uint32_t headersize;
    uint32_t flags;
    uint32_t glyph_count;
    uint32_t bytes_per_glyph;
    uint32_t height;
    uint32_t width;
} psf2_hdr;
#pragma pack(pop)

// Add near the top of ktext.c, next to psf2_hdr
#pragma pack(push, 1)
typedef struct
{
    uint16_t magic;   // 0x0436 (little-endian)
    uint8_t mode;     // bit 0: 512 glyphs; bit 1: has unicode table; bit 2: has sequences
    uint8_t charsize; // bytes per glyph (PSF1 is always 8 pixels wide)
} psf1_hdr;
#pragma pack(pop)

typedef struct ktext_unicode_map_entry
{
    uint32_t codepoint;
    uint32_t glyph_index;
} ktext_unicode_map_entry;

#define PSF1_MAGIC 0x0436
#define PSF1_MODE512 0x01
#define PSF1_MODEHASTAB 0x02

#define KTEXT_SCALE_BASE 10u
#define KTEXT_FILE_READ_CHUNK_BYTES (64u * 1024u)

static inline uint32_t ktext_scale_to_tenths(uint32_t scale)
{
    uint64_t fp;
    uint32_t tenths;

    if (scale == 0)
        return 0;

    if (scale & KTEXT_SCALE_FP_FLAG)
    {
        fp = (uint64_t)(scale & KTEXT_SCALE_FP_MASK);
        tenths = (uint32_t)((fp * KTEXT_SCALE_BASE + (KTEXT_SCALE_FP_ONE / 2u)) / KTEXT_SCALE_FP_ONE);
        return tenths ? tenths : 1u;
    }

    return KTEXT_SCALE_BASE + (scale - 1u);
}

uint32_t ktext_scale_from_fp(uint32_t fp)
{
    if (fp == 0u)
        fp = 1u;
    if (fp > KTEXT_SCALE_FP_MASK)
        fp = KTEXT_SCALE_FP_MASK;
    return KTEXT_SCALE_FP_FLAG | fp;
}

uint32_t ktext_scale_mul_px(uint32_t px, uint32_t scale)
{
    uint64_t scaled = 0;
    uint32_t tenths = ktext_scale_to_tenths(scale);

    if (px == 0 || tenths == 0)
        return 0;

    scaled = (uint64_t)px * (uint64_t)tenths;
    scaled = (scaled + (KTEXT_SCALE_BASE / 2u)) / KTEXT_SCALE_BASE;
    if (scaled == 0u)
        scaled = 1u;
    return (uint32_t)scaled;
}

/* ------------ file -> pmem -------------- */
static int read_all_file(const char *path, void **out, uint32_t *out_sz)
{
    KFile f;
    if (kfile_open(&f, path, KFILE_READ) != 0)
        return -1;

    uint64_t sz = kfile_size(&f);
    if (sz == 0 || sz > (1ull << 31))
    {
        kfile_close(&f);
        return -1;
    }

    uint64_t pages = (sz + 4095) >> 12;
    void *buf = pmem_alloc_pages(pages);
    if (!buf)
    {
        kfile_close(&f);
        return -1;
    }

    uint8_t *p = (uint8_t *)buf;
    uint32_t left = (uint32_t)sz;
    while (left)
    {
        uint32_t chunk = left > KTEXT_FILE_READ_CHUNK_BYTES ? KTEXT_FILE_READ_CHUNK_BYTES : left;
        uint32_t got = 0;
        if (kfile_read(&f, p, chunk, &got) != 0 || got != chunk)
        {
            kfile_close(&f);
            return -1;
        }
        p += chunk;
        left -= chunk;
    }
    kfile_close(&f);
    *out = buf;
    *out_sz = (uint32_t)sz;
    return 0;
}

/* ------------ variable-width helpers -------------- */

// Compute tight bounds (leftmost non-empty column and width) for one glyph
static void psf2_glyph_tight_bounds(const uint8_t *glyph,
                                    uint32_t w, uint32_t h, uint32_t row_bytes,
                                    uint8_t *out_left, uint8_t *out_width)
{
    uint32_t left = w; // sentinel for empty
    int32_t right = -1;

    for (uint32_t x = 0; x < w; ++x)
    {
        // check column x
        uint8_t any = 0;
        for (uint32_t y = 0; y < h; ++y)
        {
            const uint8_t *rowbits = glyph + y * row_bytes;
            uint8_t b = rowbits[x >> 3];
            uint8_t mask = (uint8_t)(1u << (7 - (x & 7)));
            if (b & mask)
            {
                any = 1;
                break;
            }
        }
        if (any)
        {
            if (left == w)
                left = x;
            right = (int32_t)x;
        }
    }

    if (right < 0)
    {
        // empty glyph
        *out_left = (uint8_t)w;
        *out_width = 0;
    }
    else
    {
        *out_left = (uint8_t)left;
        *out_width = (uint8_t)((uint32_t)(right - (int32_t)left + 1));
    }
}

// ktext.c  (add near other static helpers)

static inline void plot(int x, int y, kcolor c, uint8_t a)
{
    kgfx_put_px_blend(x, y, c, a);
}

// Draw one glyph using tight bounds, scaled, at (x,y)
static void draw_glyph_tight_scaled(
    const kfont *f, uint32_t gi,
    int x, int y, uint32_t scale,
    kcolor col, uint8_t alpha)
{
    const uint32_t scale_tenths = ktext_scale_to_tenths(scale);

    if (!f || gi >= f->glyph_count || scale == 0)
        return;
    uint8_t left = f->tight_left[gi];
    uint8_t tw = f->tight_width[gi];
    if (tw == 0 || left >= f->w)
        return;

    const uint32_t row_bytes = (f->w + 7) >> 3;
    const uint8_t *g = f->glyphs + (uint64_t)gi * f->bytes_per_glyph;

    if (scale_tenths % KTEXT_SCALE_BASE)
    {
        uint32_t dst_w = ktext_scale_mul_px(tw, scale);
        uint32_t dst_h = ktext_scale_mul_px(f->h, scale);

        for (uint32_t dy = 0; dy < dst_h; ++dy)
        {
            for (uint32_t dx = 0; dx < dst_w; ++dx)
            {
                // Exact area coverage preserves thin strokes when shrinking
                // and smooths fractional display scaling without blur passes.
                uint32_t x0=dx*tw,x1=x0+tw,y0=dy*f->h,y1=y0+f->h;
                uint64_t coverage=0;
                for(uint32_t sy=y0/dst_h;sy<f->h&&sy*dst_h<y1;++sy)
                {
                    uint32_t top=y0>sy*dst_h?y0:sy*dst_h,bottom=y1<(sy+1)*dst_h?y1:(sy+1)*dst_h;
                    const uint8_t *rowbits=g+sy*row_bytes;
                    for(uint32_t sx=x0/dst_w;sx<tw&&sx*dst_w<x1;++sx)
                    {
                        uint32_t xcol=left+sx;if(!(rowbits[xcol>>3]&(1u<<(7-(xcol&7)))))continue;
                        uint32_t lo=x0>sx*dst_w?x0:sx*dst_w,hi=x1<(sx+1)*dst_w?x1:(sx+1)*dst_w;
                        coverage+=(uint64_t)(hi-lo)*(bottom-top);
                    }
                }
                uint64_t area=(uint64_t)tw*f->h;uint32_t a=(uint32_t)((coverage*alpha+area/2)/area);
                if(a)plot(x+(int)dx,y+(int)dy,col,(uint8_t)a);
            }
        }
        return;
    }

    for (uint32_t row = 0; row < f->h; ++row)
    {
        int py0 = y + (int)(((uint64_t)row * scale_tenths) / KTEXT_SCALE_BASE);
        int py1 = y + (int)((((uint64_t)row + 1u) * scale_tenths) / KTEXT_SCALE_BASE);

        if (py1 <= py0)
            py1 = py0 + 1;

        const uint8_t *rowbits = g + row * row_bytes;
        for (uint32_t bit = 0; bit < tw; ++bit)
        {
            uint32_t xcol = (uint32_t)left + bit;
            uint8_t b = rowbits[xcol >> 3];
            uint8_t m = (uint8_t)(1u << (7 - (xcol & 7)));
            if (b & m)
            {
                int px0 = x + (int)(((uint64_t)bit * scale_tenths) / KTEXT_SCALE_BASE);
                int px1 = x + (int)((((uint64_t)bit + 1u) * scale_tenths) / KTEXT_SCALE_BASE);
                if (px1 <= px0)
                    px1 = px0 + 1;

                for (int py = py0; py < py1; ++py)
                    for (int px = px0; px < px1; ++px)
                        plot(px, py, col, alpha);
            }
        }
    }
}

static int ktext_utf8_next(const unsigned char **inout, uint32_t *out_cp)
{
    const unsigned char *p = *inout;
    uint32_t cp;
    if (p[0] < 0x80u) { *out_cp = p[0]; *inout = p + 1; return 1; }
    if ((p[0] & 0xe0u) == 0xc0u && p[1] && (p[1] & 0xc0u) == 0x80u) {
        cp = ((uint32_t)(p[0] & 0x1fu) << 6) | (p[1] & 0x3fu);
        if (cp >= 0x80u) { *out_cp = cp; *inout = p + 2; return 1; }
    } else if ((p[0] & 0xf0u) == 0xe0u && p[1] && p[2] && (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u) {
        cp = ((uint32_t)(p[0] & 0x0fu) << 12) | ((uint32_t)(p[1] & 0x3fu) << 6) | (p[2] & 0x3fu);
        if (cp >= 0x800u && !(cp >= 0xd800u && cp <= 0xdfffu)) { *out_cp = cp; *inout = p + 3; return 1; }
    } else if ((p[0] & 0xf8u) == 0xf0u && p[1] && p[2] && p[3] && (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u && (p[3] & 0xc0u) == 0x80u) {
        cp = ((uint32_t)(p[0] & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3fu) << 12) | ((uint32_t)(p[2] & 0x3fu) << 6) | (p[3] & 0x3fu);
        if (cp >= 0x10000u && cp <= 0x10ffffu) { *out_cp = cp; *inout = p + 4; return 1; }
    }
    *out_cp = 0xfffdu; *inout = p + 1; return 0;
}

static int ktext_psf2_unicode_map(const uint8_t *table, const uint8_t *end,
                                   uint32_t glyph_count, kfont *out)
{
    const uint8_t *p = table;
    uint32_t count = 0u;
    for (uint32_t gi = 0u; gi < glyph_count; ++gi) {
        uint8_t in_sequence = 0u, ended = 0u;
        while (p < end) {
            if (*p == 0xffu) { ++p; ended = 1u; break; }
            if (*p == 0xfeu) { ++p; in_sequence = 1u; continue; }
            const unsigned char *q = p; uint32_t cp;
            if (!ktext_utf8_next(&q, &cp) || q > end) return -1;
            if (!in_sequence) ++count;
            p = q;
        }
        if (!ended) return -1;
    }
    if (!count) return 0;
    ktext_unicode_map_entry *map = (ktext_unicode_map_entry *)pmem_alloc_pages(((uint64_t)count * sizeof(*map) + 4095u) >> 12);
    if (!map) return -1;
    p = table; count = 0u;
    for (uint32_t gi = 0u; gi < glyph_count; ++gi) {
        uint8_t in_sequence = 0u;
        while (p < end && *p != 0xffu) {
            if (*p == 0xfeu) { ++p; in_sequence = 1u; continue; }
            const unsigned char *q = p; uint32_t cp;
            if (!ktext_utf8_next(&q, &cp) || q > end) return -1;
            if (!in_sequence) { map[count].codepoint = cp; map[count].glyph_index = gi; ++count; }
            p = q;
        }
        if (p >= end) return -1;
        ++p;
    }
    out->unicode_map = map;
    out->unicode_map_count = count;
    return 0;
}

static uint32_t ktext_glyph_index(const kfont *f, uint32_t cp)
{
    if (f && f->unicode_map) {
        for (uint32_t i = 0u; i < f->unicode_map_count; ++i)
            if (f->unicode_map[i].codepoint == cp) return f->unicode_map[i].glyph_index;
    }
    return cp < f->glyph_count ? cp : f->glyph_count;
}

static uint32_t ktext_advance(const kfont *f, uint32_t cp, uint32_t scale)
{
    if (f->fixed_advance)
        return ktext_scale_mul_px(f->w, scale);
    uint32_t gi = ktext_glyph_index(f, cp);
    uint32_t adv = f->w;
    if (gi < f->glyph_count && f->tight_width[gi]) adv = f->tight_width[gi];
    else if (cp == ' ') adv = f->space_advance;
    else {
        uint32_t emoji = kemoji_font_advance(cp, ktext_scale_mul_px(f->h, scale));
        if (emoji) return emoji;
    }
    return ktext_scale_mul_px(adv, scale);
}

// For a given radius 't', iterate a disk of offsets (dx,dy) with dx^2+dy^2 <= t^2.
// Calls 'fn(dx,dy)' for each integer offset, skipping (0,0).
static void foreach_outline_offset(uint32_t t, void (*fn)(int dx, int dy, void *), void *ctx)
{
    if (t == 0 || !fn)
        return;
    int r = (int)t;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy)
    {
        for (int dx = -r; dx <= r; ++dx)
        {
            if (dx == 0 && dy == 0)
                continue;
            if (dx * dx + dy * dy <= r2)
                fn(dx, dy, ctx);
        }
    }
}

static int ktext_parse_psf_blob(const uint8_t *p, uint32_t sz, kfont *out)
{
    if (!p || !out || sz < 4)
        return -1;

    /* Try PSF2 first */
    if (sz >= sizeof(psf2_hdr))
    {
        const psf2_hdr *h2 = (const psf2_hdr *)p;
        if (h2->magic == 0x864AB572u)
        {
            if (h2->headersize > sz)
                return -1;
            uint64_t need = (uint64_t)h2->headersize +
                            (uint64_t)h2->glyph_count * (uint64_t)h2->bytes_per_glyph;
            if (need > sz)
                return -1;
            if (h2->width == 0 || h2->height == 0)
                return -1;

            out->glyphs = p + h2->headersize;
            out->glyph_count = h2->glyph_count;
            out->bytes_per_glyph = h2->bytes_per_glyph;
            out->w = h2->width;
            out->h = h2->height;

            if ((h2->flags & 1u) && ktext_psf2_unicode_map(p + need, p + sz, out->glyph_count, out) != 0)
                return -1;

            /* allocate tight metrics (left + width) */
            uint64_t meta_bytes = (uint64_t)out->glyph_count * 2u;
            uint64_t meta_pages = (meta_bytes + 4095) >> 12;
            uint8_t *meta = (uint8_t *)pmem_alloc_pages(meta_pages);
            if (!meta)
                return -1;

            out->tight_left = meta;
            out->tight_width = meta + out->glyph_count;

            const uint32_t row_bytes = (out->w + 7) >> 3;
            for (uint32_t gi = 0; gi < out->glyph_count; ++gi)
            {
                const uint8_t *g = out->glyphs + (uint64_t)gi * out->bytes_per_glyph;
                psf2_glyph_tight_bounds(g, out->w, out->h, row_bytes,
                                        (uint8_t *)&out->tight_left[gi],
                                        (uint8_t *)&out->tight_width[gi]);
            }

            /* space advance */
            uint8_t sp_adv = (uint8_t)(out->w / 2);
            if ((' ' < out->glyph_count) && out->tight_width[' '] != 0)
                sp_adv = out->tight_width[' '];
            out->space_advance = sp_adv;

            return 0;
        }
    }

    /* Try PSF1 (fixed width = 8px) */
    if (sz >= sizeof(psf1_hdr))
    {
        const psf1_hdr *h1 = (const psf1_hdr *)p;
        if (h1->magic == PSF1_MAGIC)
        {
            uint32_t glyph_count = (h1->mode & PSF1_MODE512) ? 512u : 256u;
            uint32_t bpg = (uint32_t)h1->charsize; // bytes per glyph
            uint32_t headersize = (uint32_t)sizeof(psf1_hdr);

            uint64_t need = (uint64_t)headersize + (uint64_t)glyph_count * (uint64_t)bpg;
            if (need > sz)
                return -1;

            out->glyphs = p + headersize;
            out->glyph_count = glyph_count;
            out->bytes_per_glyph = bpg;
            out->w = 8;             // PSF1 is always 8 pixels wide
            out->h = (uint32_t)bpg; // height in rows

            /* allocate tight metrics */
            uint64_t meta_bytes = (uint64_t)out->glyph_count * 2u;
            uint64_t meta_pages = (meta_bytes + 4095) >> 12;
            uint8_t *meta = (uint8_t *)pmem_alloc_pages(meta_pages);
            if (!meta)
                return -1;

            out->tight_left = meta;
            out->tight_width = meta + out->glyph_count;

            const uint32_t row_bytes = 1; // 8 pixels wide → 1 byte per row
            for (uint32_t gi = 0; gi < out->glyph_count; ++gi)
            {
                const uint8_t *g = out->glyphs + (uint64_t)gi * out->bytes_per_glyph;
                psf2_glyph_tight_bounds(g, out->w, out->h, row_bytes,
                                        (uint8_t *)&out->tight_left[gi],
                                        (uint8_t *)&out->tight_width[gi]);
            }

            uint8_t sp_adv = 4; // 8/2 default for PSF1
            if ((' ' < out->glyph_count) && out->tight_width[' '] != 0)
                sp_adv = out->tight_width[' '];
            out->space_advance = sp_adv;

            return 0;
        }
    }

    return -1; // unknown format
}

int ktext_load_psf_blob(const void *blob, uint32_t size, kfont *out)
{
    if (!blob || !out)
        return -1;
    *out = (kfont){0};
    return ktext_parse_psf_blob((const uint8_t *)blob, size, out);
}

int ktext_set_emoji_font(const char *path, uint32_t face_index)
{
    return kemoji_font_set_path(path, face_index);
}

/* ------------ public load (PSF2 or PSF1) -------------- */
int ktext_load_psf_file(const char *path, kfont *out, void **out_blob, uint32_t *out_size)
{
    if (!path || !out || !out_blob || !out_size)
        return -1;

    void *blob = 0;
    uint32_t sz = 0;
    if (read_all_file(path, &blob, &sz) != 0)
        return -1;

    *out = (kfont){0};
    if (ktext_parse_psf_blob((const uint8_t *)blob, sz, out) != 0)
        return -1;

    *out_blob = blob;
    *out_size = sz;
    return 0;
}

/* ------------ drawing -------------- */

uint32_t ktext_line_height(const kfont *f, uint32_t scale, int line_spacing)
{
    uint32_t glyph_h = 0;

    if (!f || scale == 0)
        return 0;
    glyph_h = ktext_scale_mul_px(f->h, scale);
    int lh = (int)glyph_h + line_spacing;
    return (lh > 0) ? (uint32_t)lh : 0;
}

static int ktext_hex_nibble(unsigned char c)
{
    if (c >= '0' && c <= '9')
        return (int)(c - '0');
    if (c >= 'a' && c <= 'f')
        return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'F')
        return (int)(c - 'A') + 10;
    return -1;
}

static int ktext_try_parse_inline_color(const unsigned char *p,
                                        kcolor *out_col,
                                        uint8_t *out_reset,
                                        uint32_t *out_consumed)
{
    int rh = -1;
    int rl = -1;
    int gh = -1;
    int gl = -1;
    int bh = -1;
    int bl = -1;

    if (!p || *p != (unsigned char)KTEXT_INLINE_COLOR_CTRL)
        return 0;

    if (p[1] == '.')
    {
        if (out_reset)
            *out_reset = 1;
        if (out_consumed)
            *out_consumed = 2;
        return 1;
    }

    if (p[1] != '<')
    {
        if (out_reset)
            *out_reset = 0;
        if (out_consumed)
            *out_consumed = 1;
        return 1;
    }

    if (p[2] == '\0' || p[3] == '\0' || p[4] == '\0' || p[5] == '\0' ||
        p[6] == '\0' || p[7] == '\0' || p[8] != '>')
    {
        if (out_reset)
            *out_reset = 0;
        if (out_consumed)
            *out_consumed = 1;
        return 1;
    }

    rh = ktext_hex_nibble(p[2]);
    rl = ktext_hex_nibble(p[3]);
    gh = ktext_hex_nibble(p[4]);
    gl = ktext_hex_nibble(p[5]);
    bh = ktext_hex_nibble(p[6]);
    bl = ktext_hex_nibble(p[7]);
    if (rh < 0 || rl < 0 || gh < 0 || gl < 0 || bh < 0 || bl < 0)
    {
        if (out_reset)
            *out_reset = 0;
        if (out_consumed)
            *out_consumed = 1;
        return 1;
    }

    if (out_col)
    {
        out_col->r = (uint8_t)((rh << 4) | rl);
        out_col->g = (uint8_t)((gh << 4) | gl);
        out_col->b = (uint8_t)((bh << 4) | bl);
    }
    if (out_reset)
        *out_reset = 0;
    if (out_consumed)
        *out_consumed = 9;
    return 1;
}

uint32_t ktext_measure_line_px(const kfont *f, const char *s, uint32_t scale, int char_spacing)
{
    if (!f || !s || scale == 0)
        return 0;
    uint32_t row_bytes = (f->w + 7) >> 3;
    (void)row_bytes;

    uint32_t adv_sum = 0;
    const unsigned char *p = (const unsigned char *)s;
    int first = 1;

    while (*p && *p != '\n')
    {
        uint32_t consumed = 0;
        uint8_t was_reset = 0;
        if (ktext_try_parse_inline_color(p, 0, &was_reset, &consumed))
        {
            (void)was_reset;
            p += consumed;
            continue;
        }

        uint32_t cp;
        (void)ktext_utf8_next(&p, &cp);
        adv_sum += ktext_advance(f, cp, scale);
        if (!first)
        {
            // apply spacing between characters (for N chars, we add N-1 spacings)
            adv_sum += (char_spacing > 0) ? (uint32_t)char_spacing : 0;
        }
        first = 0;
    }
    return adv_sum;
}

void ktext_draw_str_ex(const kfont *f, int x, int y, const char *s,
                       kcolor col, uint8_t alpha, uint32_t scale,
                       int char_spacing, int line_spacing)
{
    uint32_t font_h_scaled = 0;
    kcolor active_col = col;

    if (!f || !s || !f->glyphs || f->w == 0 || f->h == 0 || scale == 0)
        return;
    font_h_scaled = ktext_scale_mul_px(f->h, scale);
    const int start_x = x;

    const unsigned char *p = (const unsigned char *)s;
    while (*p)
    {
        if (*p == '\n')
        {
            // newline: move to next baseline
            x = start_x;
            y += (int)font_h_scaled + line_spacing;
            ++p;
            continue;
        }

        uint32_t consumed = 0;
        uint8_t was_reset = 0;
        kcolor parsed_col = {0, 0, 0};
        if (ktext_try_parse_inline_color(p, &parsed_col, &was_reset, &consumed))
        {
            active_col = was_reset ? col : parsed_col;
            p += consumed;
            continue;
        }

        uint32_t cp;
        (void)ktext_utf8_next(&p, &cp);
        uint32_t gi = ktext_glyph_index(f, cp);
        uint8_t left = f->w; // default for empty
        uint8_t tw = 0;

        if (gi < f->glyph_count)
        {
            left = f->tight_left[gi];
            tw = f->tight_width[gi];
        }

        // choose advance and draw range
        uint32_t adv;
        uint32_t draw_cols = 0;

        if (tw != 0 && left < f->w)
        {
            // normal glyph: draw only [left, left+tw)
            adv = tw;
            draw_cols = tw;
        }
        else if (cp == ' ')
        {
            // space: no draw, just advance
            adv = f->space_advance;
            draw_cols = 0;
        }
        else
        {
            // empty/unknown: use full cell width
            adv = f->w;
            draw_cols = 0; // draw nothing; you can choose to draw full box by setting = f->w;
        }

        // draw bitmap columns in the tight range
        if (draw_cols)
        {
            draw_glyph_tight_scaled(f, gi, x, y, scale, active_col, alpha);
        }
        else if (!f->fixed_advance)
        {
            uint32_t emoji_adv = kemoji_font_advance(cp, font_h_scaled);
            if (emoji_adv) {
                kemoji_font_draw(cp, x, y, font_h_scaled, alpha);
                adv = emoji_adv;
                x += (int)adv;
                x += char_spacing;
                continue;
            }
        }

        // advance pen
        x += (int)ktext_scale_mul_px(f->fixed_advance ? f->w : adv, scale);
        // inter-character spacing (between rendered chars)
        x += char_spacing;
    }
}

void ktext_draw_str_align(const kfont *f, int anchor_x, int y, const char *s,
                          kcolor col, uint8_t alpha, uint32_t scale,
                          int char_spacing, int line_spacing, ktext_align align)
{
    uint32_t font_h_scaled = 0;
    kcolor active_col = col;

    if (!f || !s || !f->glyphs || f->w == 0 || f->h == 0 || scale == 0)
        return;
    font_h_scaled = ktext_scale_mul_px(f->h, scale);

    const unsigned char *p = (const unsigned char *)s;
    while (*p)
    {
        // 1) measure this line (up to '\n' or '\0')
        uint32_t line_w = ktext_measure_line_px(f, (const char *)p, scale, char_spacing);

        // 2) choose the starting x based on alignment
        int x;
        switch (align)
        {
        case KTEXT_ALIGN_CENTER:
            x = anchor_x - (int)(line_w / 2);
            break;
        case KTEXT_ALIGN_RIGHT:
            x = anchor_x - (int)line_w;
            break;
        default:
            x = anchor_x;
            break;
        }

        // 3) draw chars of this line (stop at '\n' or '\0')
        while (*p && *p != '\n')
        {
            uint32_t consumed = 0;
            uint8_t was_reset = 0;
            kcolor parsed_col = {0, 0, 0};
            if (ktext_try_parse_inline_color(p, &parsed_col, &was_reset, &consumed))
            {
                active_col = was_reset ? col : parsed_col;
                p += consumed;
                continue;
            }

            uint32_t cp;
            (void)ktext_utf8_next(&p, &cp);
            uint32_t gi = ktext_glyph_index(f, cp);
            uint8_t left = f->w;
            uint8_t tw = 0;

            if (gi < f->glyph_count)
            {
                left = f->tight_left[gi];
                tw = f->tight_width[gi];
            }

            uint32_t adv;
            uint32_t draw_cols = 0;

            if (tw != 0 && left < f->w)
            {
                adv = tw;
                draw_cols = tw;
            }
            else if (cp == ' ')
            {
                adv = f->space_advance;
                draw_cols = 0;
            }
            else
            {
                adv = f->w;
                draw_cols = 0;
            }

            if (draw_cols)
            {
                draw_glyph_tight_scaled(f, gi, x, y, scale, active_col, alpha);
            }
            else if (!f->fixed_advance)
            {
                uint32_t emoji_adv = kemoji_font_advance(cp, font_h_scaled);
                if (emoji_adv) {
                    kemoji_font_draw(cp, x, y, font_h_scaled, alpha);
                    x += (int)emoji_adv + char_spacing;
                    continue;
                }
            }

            x += (int)ktext_scale_mul_px(f->fixed_advance ? f->w : adv, scale);
            x += char_spacing;
        }

        // 4) if we stopped on newline, move to next baseline
        if (*p == '\n')
        {
            ++p; // skip '\n'
            y += (int)font_h_scaled + line_spacing;
        }
    }
}

typedef struct
{
    const kfont *f;
    uint32_t gi;
    int x, y;
    uint32_t scale;
    kcolor col;
    uint8_t a;
} _glyph_draw_ctx;

static void _outline_drawer(int dx, int dy, void *vctx)
{
    _glyph_draw_ctx *c = (_glyph_draw_ctx *)vctx;
    draw_glyph_tight_scaled(c->f, c->gi, c->x + dx, c->y + dy, c->scale, c->col, c->a);
}

void ktext_draw_str_align_outline(
    const kfont *f,
    int anchor_x, int y,
    const char *s,
    kcolor fill, uint8_t fill_alpha,
    uint32_t scale,
    int char_spacing, int line_spacing,
    ktext_align align,
    uint32_t outline_width, kcolor outline, uint8_t outline_alpha)
{
    if (!f || !s || !f->glyphs || f->w == 0 || f->h == 0 || scale == 0)
        return;

    uint32_t font_h_scaled = ktext_scale_mul_px(f->h, scale);
    kcolor active_fill = fill;
    const unsigned char *p = (const unsigned char *)s;

    while (*p)
    {
        // 1) measure this line (stop at '\n' or '\0') for alignment
        uint32_t line_w = ktext_measure_line_px(f, (const char *)p, scale, char_spacing);

        // 2) choose starting x from alignment
        int x;
        switch (align)
        {
        case KTEXT_ALIGN_CENTER:
            x = anchor_x - (int)(line_w / 2);
            break;
        case KTEXT_ALIGN_RIGHT:
            x = anchor_x - (int)line_w;
            break;
        default:
            x = anchor_x;
            break;
        }

        // 3) draw glyphs in this line
        while (*p && *p != '\n')
        {
            uint32_t consumed = 0;
            uint8_t was_reset = 0;
            kcolor parsed_col = {0, 0, 0};
            if (ktext_try_parse_inline_color(p, &parsed_col, &was_reset, &consumed))
            {
                active_fill = was_reset ? fill : parsed_col;
                p += consumed;
                continue;
            }

            uint32_t cp;
            (void)ktext_utf8_next(&p, &cp);
            uint32_t gi = ktext_glyph_index(f, cp);
            uint8_t left = f->w, tw = 0;

            if (gi < f->glyph_count)
            {
                left = f->tight_left[gi];
                tw = f->tight_width[gi];
            }

            // choose advance
            uint32_t adv;
            if (tw != 0 && left < f->w)
            {
                adv = tw;
            }
            else if (cp == ' ')
            {
                adv = f->space_advance;
            }
            else
            {
                adv = f->w;
            }

            // Outline pass (outside): render the glyph at a disk of offsets, then fill on top.
            if (outline_width && tw != 0 && left < f->w && outline_alpha)
            {
                _glyph_draw_ctx ctx = {f, gi, x, y, scale, outline, outline_alpha};
                foreach_outline_offset(outline_width, _outline_drawer, &ctx);
            }

            // Fill pass
            if (tw != 0 && left < f->w)
            {
                draw_glyph_tight_scaled(f, gi, x, y, scale, active_fill, fill_alpha);
            }
            else if (!f->fixed_advance)
            {
                uint32_t emoji_adv = kemoji_font_advance(cp, font_h_scaled);
                if (emoji_adv) {
                    kemoji_font_draw(cp, x, y, font_h_scaled, fill_alpha);
                    x += (int)emoji_adv + char_spacing;
                    continue;
                }
            }
            // spaces/empty just advance

            // advance pen
            x += (int)ktext_scale_mul_px(f->fixed_advance ? f->w : adv, scale);
            x += char_spacing;
        }

        // 4) newline?
        if (*p == '\n')
        {
            ++p;
            y += (int)font_h_scaled + line_spacing;
        }
    }
}
