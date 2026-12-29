// Use the repository's FreeType copy of the zlib inflater with private
// linkage. This is the last include in dihos_shell.c to isolate zlib macros.
#define MY_ZCALLOC
#define ZEXPORT
#define ZEXTERN static
#define HAVE_MEMCPY 1
#define Z_SOLO 1
#define Z_FREETYPE 1
#define ft_memcpy memcpy
#define ft_memcmp memcmp
#define ft_memset memset
#include "../../third_party/freetype/src/gzip/zutil.c"
#include "../../third_party/freetype/src/gzip/inffast.c"
#include "../../third_party/freetype/src/gzip/inflate.c"
#include "../../third_party/freetype/src/gzip/inftrees.c"
#include "../../third_party/freetype/src/gzip/adler32.c"
#include "../../third_party/freetype/src/gzip/crc32.c"

static void *tar_zalloc(void *opaque, unsigned items, unsigned size)
{
    (void)opaque;
    uint64_t bytes = (uint64_t)items * size;
    if (bytes > 65536) return 0;
    unsigned pages = (unsigned)(bytes + 16 + 4095) / 4096;
    uint32_t *base = pmem_alloc_pages(pages);
    if (!base) return 0;
    memset(base, 0, pages * 4096);
    *base = pages;
    return base + 4;
}

static void tar_zfree(void *opaque, void *address)
{
    (void)opaque;
    if (!address) return;
    uint32_t *base = (uint32_t *)address - 4;
    pmem_free_pages(base, *base);
}

static uint32_t tar_crc(uint32_t prior, const char *data, unsigned size)
{
    return (uint32_t)crc32(prior, (const unsigned char *)data, size);
}

// The trailer is only an allocation hint. Limit output independently, check
// CRC and actual decoded size, and reject extra members or trailing bytes.
static int tar_inflate(dihos_tar *a)
{
    uint64_t bytes = kfile_size(&a->input);
    unsigned char trailer[4];
    uint32_t got;
    if (bytes < 18 || bytes > TAR_GZIP_LIMIT * 2 || kfile_seek(&a->input, bytes - 4) ||
        kfile_read(&a->input, trailer, 4, &got) || got != 4 || kfile_seek(&a->input, 0)) return -1;
    uint32_t length = trailer[0] | trailer[1] << 8 | trailer[2] << 16 | (uint32_t)trailer[3] << 24;
    if (length > TAR_GZIP_LIMIT || length < 1024 || length % 512) return -1;
    a->decoded_size = length;
    a->decoded = pmem_alloc_pages((length + 4096) / 4096);
    if (!a->decoded) return -1;
    z_stream stream = {.zalloc = tar_zalloc, .zfree = tar_zfree};
    if (inflateInit2(&stream, 31) != Z_OK) return -1;
    stream.next_out = (unsigned char *)a->decoded;
    stream.avail_out = length + 1;
    int status = Z_OK;
    while (status == Z_OK && stream.avail_out)
    {
        if (!stream.avail_in)
        {
            if (kfile_read(&a->input, a->chunk, sizeof(a->chunk), &got) || !got) break;
            stream.next_in = (unsigned char *)a->chunk;
            stream.avail_in = got;
        }
        status = inflate(&stream, Z_NO_FLUSH);
    }
    int valid = status == Z_STREAM_END && stream.total_out == length && stream.total_in == bytes;
    inflateEnd(&stream);
    return valid ? 0 : -1;
}
