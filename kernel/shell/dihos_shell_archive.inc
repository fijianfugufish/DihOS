// Ustar files and directories. Validate every member and destination before
// creating output. Each parent directory precedes the files below it.
enum { TAR_LIMIT = 256, TAR_BLOCK = 512, TAR_GZIP_LIMIT = 32 * 1024 * 1024 };
typedef struct
{
    char name[257], source[DIHOS_SHELL_PATH_CAP];
    unsigned directory, implicit;
    uint64_t size, offset;
} dihos_tar_entry;

typedef struct
{
    dihos_tar_entry entries[TAR_LIMIT];
    unsigned count, directories;
    uint64_t bytes;
    KFile input;
    dihos_output_file output;
    char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP], folder[DIHOS_SHELL_PATH_CAP];
    char block[TAR_BLOCK], chunk[16384];
    char *decoded;
    uint32_t decoded_size;
    unsigned gzip, crc, written, bits, held, used;
    uint16_t history[4096];
    char encoded[16384];
} dihos_tar;

static int tar_inflate(dihos_tar *a);
static uint32_t tar_crc(uint32_t prior, const char *data, unsigned size);

#include "dihos_tar_writer.inc"

static int tar_entry(dihos_tar *a, const char *name, int dir, int implicit)
{
    unsigned n = (unsigned)strlen(name);
    for (unsigned i = 0; i < a->count; ++i)
    {
        dihos_tar_entry *e = &a->entries[i];
        if (strlen(e->name) != n || !dihos_strstr_ci(e->name, name)) continue;
        if (!dir || !e->directory || (!implicit && !e->implicit)) return -1;
        if (!implicit) e->implicit = 0;
        return (int)i;
    }
    if (a->count == TAR_LIMIT) return -1;
    dihos_tar_entry *e = a->entries + a->count;
    strcpy(e->name, name);
    e->directory = dir;
    e->implicit = implicit;
    e->offset = e->size = 0;
    if (dir) ++a->directories;
    return (int)a->count++;
}

static int tar_add(dihos_tar *a, char *name, int dir)
{
    if (!*name || strlen(name) > 256) return -1;
    char *part = name;
    unsigned depth = 0;
    for (char *p = name;; ++p)
    {
        if (*p && *p != '/')
        {
            if ((unsigned char)*p < 32 || (unsigned char)*p > 126 || strchr("\\:*?\"<>|", *p)) return -1;
            continue;
        }
        if (part == p || *part == ' ' || p[-1] == ' ' || p[-1] == '.' || ++depth > 16) return -1;
        if (!*p) return tar_entry(a, name, dir, 0);
        *p = 0;
        int parent = tar_entry(a, name, 1, 1);
        *p = '/';
        if (parent < 0) return -1;
        part = p + 1;
    }
}

static int tar_encode_name(char *header, const char *path)
{
    unsigned length = (unsigned)strlen(path);
    if (length <= 100) { memcpy(header, path, length); return 0; }
    for (unsigned split = length - 100; split <= 156 && split < length; ++split)
        if (path[split - 1] == '/')
        {
            memcpy(header + 345, path, split - 1);
            memcpy(header, path + split, length - split);
            return 0;
        }
    return -1;
}

static int tar_source(dihos_tar *a, char *name, const char *path)
{
    if (dihos_resolve_raw_path(path, a->friendly, a->raw)) return -1;
    KDir dir;
    int directory = !kdir_open(&dir, a->raw);
    uint64_t size = 0;
    if (directory) kdir_close(&dir);
    else
    {
        if (kfile_open(&a->input, a->raw, KFILE_READ))
        {
            dihos_file_error("Could not open archive input", path, kfile_last_result());
            return -1;
        }
        size = kfile_size(&a->input);
        kfile_close(&a->input);
    }
    char member[257];
    const char *label = name ? name : dihos_path_basename(a->friendly);
    if (!label || strlen(label) >= sizeof(member)) return -1;
    strcpy(member, label);
    int i = tar_add(a, member, directory);
    if (i < 0 || size > 077777777777ULL || tar_encode_name(a->block, member))
    {
        dihos_error3("Invalid or duplicate archive path, or archive limit reached: ", member, 0);
        return -1;
    }
    strcpy(a->entries[i].source, a->friendly);
    a->entries[i].size = size;
    return 0;
}

static int tar_gather(dihos_tar *a, dihos_shell_stage *stage)
{
    for (unsigned i = 1; i < stage->positional_count; ++i)
        if (tar_source(a, 0, stage->positional[i])) return -1;
    for (unsigned i = 0; i < a->count; ++i)
    {
        dihos_tar_entry *e = a->entries + i;
        if (!e->directory) continue;
        KDir dir;
        if (dihos_path_friendly_to_raw(e->source, a->raw, sizeof(a->raw)) || kdir_open(&dir, a->raw))
        {
            dihos_error3("Cannot read directory ", e->source, 0);
            return -1;
        }
        kdirent child;
        int rc;
        while ((rc = kdir_next(&dir, &child)) > 0)
        {
            if (!strcmp(child.name, ".") || !strcmp(child.name, "..")) continue;
            char member[257];
            ksb b;
            ksb_init(&b, member, sizeof(member));
            ksb_puts(&b, e->name);
            ksb_putc(&b, '/');
            ksb_puts(&b, child.name);
            if (b.overflow || strchr(child.name, '/') || strchr(child.name, '\\') ||
                dihos_path_join_friendly(e->source, child.name, a->folder, sizeof(a->folder)) ||
                tar_source(a, member, a->folder)) { rc = -1; break; }
        }
        kdir_close(&dir);
        if (rc < 0) { dihos_error3("Could not archive directory ", e->source, 0); return -1; }
    }
    return 0;
}

static void tar_octal(char *dst, unsigned width, uint64_t value)
{
    dst[--width] = 0;
    while (width) { dst[--width] = (char)('0' + (value & 7)); value >>= 3; }
}

static int tar_number(const char *src, unsigned length, uint64_t *value)
{
    unsigned i = 0;
    while (i < length && src[i] == ' ') ++i;
    unsigned start = i;
    uint64_t n = 0;
    while (i < length && src[i] >= '0' && src[i] <= '7') n = n * 8 + (src[i++] - '0');
    if (i == start) return -1;
    while (i < length && (!src[i] || src[i] == ' ')) ++i;
    *value = n;
    return i == length ? 0 : -1;
}

static unsigned tar_checksum(const char *block)
{
    unsigned sum = 0;
    for (unsigned i = 0; i < TAR_BLOCK; ++i)
        sum += i >= 148 && i < 156 ? 32 : (unsigned char)block[i];
    return sum;
}

static int tar_zero(const char *block)
{
    for (unsigned i = 0; i < TAR_BLOCK; ++i) if (block[i]) return 0;
    return 1;
}

static int tar_transfer(dihos_tar *a, uint64_t length)
{
    while (length)
    {
        uint32_t n = length > sizeof(a->chunk) ? sizeof(a->chunk) : (uint32_t)length, got;
        if (kfile_read(&a->input, a->chunk, n, &got) || got != n)
        {
            terminal_error("Could not read the complete input file.");
            return -1;
        }
        if (tar_write(a, a->chunk, n))
        {
            terminal_error("Could not write archive data.");
            return -1;
        }
        length -= n;
    }
    return 0;
}

static int tar_open_source(dihos_tar *a, const char *path)
{
    if (dihos_resolve_raw_path(path, a->friendly, a->raw)) return -1;
    if (!kfile_open(&a->input, a->raw, KFILE_READ)) return 0;
    dihos_file_error("Could not open archive input", a->friendly, kfile_last_result());
    return -1;
}

static int tar_create(dihos_tar *a, dihos_shell_stage *stage, int override)
{
    if (tar_gather(a, stage)) return -1;
    const char *dest = stage->positional[0];
    unsigned len = (unsigned)strlen(dest);
    a->gzip = (len >= 3 && dihos_strstr_ci(dest + len - 3, ".gz")) ||
              (len >= 4 && dihos_strstr_ci(dest + len - 4, ".tgz"));
    if (a->gzip)
    {
        uint64_t bytes = 1024;
        for (unsigned i = 0; i < a->count; ++i)
            bytes += 512 + ((a->entries[i].size + 511) & ~511ULL);
        if (bytes > TAR_GZIP_LIMIT) { terminal_error("Gzip archive exceeds 32 MiB before compression."); return -1; }
    }
    if (dihos_output_open(&a->output, stage->positional[0], 0, override, 0)) return -1;
    char *h = a->block;
    for (unsigned i = 0; i < a->count; ++i)
    {
        const dihos_tar_entry *e = a->entries + i;
        memset(h, 0, TAR_BLOCK);
        if (tar_encode_name(h, e->name)) goto failed;
        tar_octal(h + 100, 8, e->directory ? 0755 : 0644);
        tar_octal(h + 108, 8, 0);
        tar_octal(h + 116, 8, 0);
        tar_octal(h + 124, 12, e->size);
        tar_octal(h + 136, 12, 0);
        h[156] = e->directory ? '5' : '0';
        memcpy(h + 257, "ustar\0" "00", 8);
        tar_octal(h + 329, 8, 0);
        tar_octal(h + 337, 8, 0);
        tar_octal(h + 148, 7, tar_checksum(h));
        h[155] = ' ';
        if (tar_write(a, h, TAR_BLOCK)) goto failed;
        if (e->directory) continue;
        if (tar_open_source(a, e->source)) goto failed;
        int error = kfile_size(&a->input) != e->size || tar_transfer(a, e->size);
        kfile_close(&a->input);
        memset(h, 0, TAR_BLOCK);
        if (error || tar_write(a, h, (unsigned)((TAR_BLOCK - e->size % TAR_BLOCK) % TAR_BLOCK)))
            goto failed;
    }
    memset(h, 0, TAR_BLOCK);
    if (tar_write(a, h, TAR_BLOCK) || tar_write(a, h, TAR_BLOCK) ||
        (a->gzip && tar_finish_gzip(a))) goto failed;
    if (dihos_output_close(&a->output, 0)) return -1;
    dihos_file_success("Created archive", stage->positional[0]);
    return 0;
failed:
    return dihos_output_close(&a->output, 1);
}

static int tar_scan(dihos_tar *a)
{
    unsigned char magic[2];
    uint32_t read;
    if (kfile_read(&a->input, magic, 2, &read) || read != 2 || kfile_seek(&a->input, 0))
    { terminal_error("Cannot read archive header."); return -1; }
    if (magic[0] == 31 && magic[1] == 139 && tar_inflate(a))
    {
        terminal_error("Invalid gzip data, insufficient memory or expanded archive exceeds 32 MiB.");
        return -1;
    }
    uint64_t length = a->decoded ? a->decoded_size : kfile_size(&a->input), at = 0;
    char *h = a->block;
    unsigned zeros = 0;
    while (at + TAR_BLOCK <= length)
    {
        uint32_t got;
        if (a->decoded) memcpy(h, a->decoded + at, TAR_BLOCK);
        else if (kfile_read(&a->input, h, TAR_BLOCK, &got) || got != TAR_BLOCK) break;
        at += TAR_BLOCK;
        if (tar_zero(h)) { ++zeros; continue; }
        if (zeros)
        {
            terminal_error("Unexpected data after the archive end marker.");
            return -1;
        }
        if (a->count == TAR_LIMIT) { terminal_error("Archive exceeds 256 files."); return -1; }
        uint64_t check, size;
        if (tar_number(h + 148, 8, &check) || check != tar_checksum(h))
        {
            terminal_error("Archive header checksum mismatch.");
            return -1;
        }
        int directory = h[156] == '5';
        if ((memcmp(h + 257, "ustar\0" "00", 8) && memcmp(h + 257, "ustar  \0", 8)) ||
            (!directory && h[156] && h[156] != '0') || tar_number(h + 124, 12, &size) || (directory && size))
        {
            terminal_error("Only ustar files and directories are supported.");
            return -1;
        }
        char path[257];
        unsigned n = 0;
        if (h[345])
        {
            while (n < 155 && h[345 + n]) { path[n] = h[345 + n]; ++n; }
            path[n++] = '/';
        }
        for (unsigned j = 0; j < 100 && h[j]; ++j) path[n++] = h[j];
        if (directory && n && path[n - 1] == '/') --n;
        path[n] = 0;
        char *name = path;
        while (name[0] == '.' && name[1] == '/') name += 2;
        if (directory && !strcmp(name, ".")) continue;
        int index = tar_add(a, name, directory);
        if (index < 0)
        {
            terminal_error("Archive contains an unsafe or duplicate path, or exceeds the directory limit.");
            return -1;
        }
        dihos_tar_entry *e = a->entries + index;
        e->offset = at;
        e->size = size;
        at += (size + 511) & ~511ULL;
        if (at > length || (!a->decoded && kfile_seek(&a->input, at))) break;
        a->bytes += size;
    }
    if (zeros >= 2 && at == length) return 0;
    terminal_error("Truncated archive or invalid end markers.");
    return -1;
}

static int tar_destination(dihos_tar *a, unsigned i)
{
    if (dihos_path_join_friendly(a->folder, a->entries[i].name, a->friendly, sizeof(a->friendly)) ||
        dihos_path_friendly_to_raw(a->friendly, a->raw, sizeof(a->raw)))
    {
        terminal_error("Archive destination path is too long.");
        return -1;
    }
    return 0;
}

static int tar_extract(dihos_tar *a, const char *folder, int apply, int override)
{
    if (dihos_resolve_raw_path(folder, a->folder, a->raw)) return -1;
    KDir dir;
    if (kdir_open(&dir, a->raw)) { dihos_error3("Could not open folder ", folder, 0); return -1; }
    kdir_close(&dir);
    for (unsigned i = 0; i < a->count; ++i)
    {
        if (tar_destination(a, i) || dihos_check_write_path(a->friendly, override, 0)) return -1;
        // All ancestors are planned new directories. FatFs returns NO_PATH
        // for children until those parents have been created.
        if (strchr(a->entries[i].name, '/')) continue;
        FILINFO info;
        FRESULT rc = f_stat(a->raw, &info);
        if (rc != FR_NO_FILE)
        {
            dihos_file_error("Cannot extract to", a->friendly, rc == FR_OK ? FR_EXIST : rc);
            return -1;
        }
    }
    if (!apply) return 0;
    for (unsigned i = 0; i < a->count; ++i)
    {
        dihos_tar_entry *e = a->entries + i;
        int failed = tar_destination(a, i);
        if (!failed && e->directory)
        {
            failed = kfile_mkdir(a->raw);
            if (failed) dihos_file_error("Could not create directory", a->friendly, kfile_last_result());
        }
        else if (!failed)
        {
            failed = (!a->decoded && kfile_seek(&a->input, e->offset)) ||
                     dihos_output_open(&a->output, a->friendly, 0, override, 0);
            if (!failed)
            {
                int error = a->decoded ? dihos_output_write(&a->output, a->decoded + e->offset, (uint32_t)e->size)
                                       : tar_transfer(a, e->size);
                failed = dihos_output_close(&a->output, error);
            }
        }
        if (failed)
        {
            char count[16];
            dihos_u64_to_dec(i, count, sizeof(count));
            dihos_error3("Extraction stopped after ", count, " completed entries.");
            return -1;
        }
    }
    return 0;
}

static void tar_report(dihos_tar *a, int inspect, int extract, int applied)
{
    char bytes[24], count[16];
    if (inspect)
    {
        static const dihos_table_column cols[] = {{"format", 12}, {"files", 10, 1}, {"bytes", 16, 1}};
        dihos_u64_to_dec(a->count - a->directories, count, sizeof(count));
        dihos_u64_to_dec(a->bytes, bytes, sizeof(bytes));
        const char *cells[] = {a->decoded ? "tar.gz" : "ustar", count, bytes};
        dihos_table_row(cols, 3, 0);
        dihos_table_row(cols, 3, cells);
        return;
    }
    const dihos_table_column cols[] = {{"name", 24}, {"bytes", 12, 1}, {"destination", 32}, {"status", 12}};
    dihos_table_row(cols, extract ? 4 : 2, 0);
    for (unsigned i = 0; i < a->count; ++i)
    {
        if (extract && tar_destination(a, i)) return;
        dihos_u64_to_dec(a->entries[i].size, bytes, sizeof(bytes));
        char display[258];
        strcpy(display, a->entries[i].name);
        if (a->entries[i].directory) strcpy(display + strlen(display), "/");
        const char *cells[] = {display, bytes, a->friendly, applied ? "extracted" : "preview"};
        dihos_table_row(cols, extract ? 4 : 2, cells);
    }
}

static int dihos_cmd_archive(dihos_shell_stage *stage)
{
    int create = !strcmp(stage->name, "archive create"), extract = !strcmp(stage->name, "archive extract");
    const char *apply = dihos_stage_named(stage, "apply"), *unsafe = dihos_stage_named(stage, "unsafe");
    if ((create ? stage->positional_count < 2 : stage->positional_count != 1 + extract) ||
        stage->named_count != !!apply + !!unsafe || (apply && (!extract || (!dihos_is_yes(apply) && !dihos_is_no(apply)))) ||
        (unsafe && ((!create && !extract) || (!dihos_is_yes(unsafe) && !dihos_is_no(unsafe)))))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    unsigned pages = (sizeof(dihos_tar) + 4095) / 4096;
    dihos_tar *a = pmem_alloc_pages(pages);
    if (!a) { terminal_error("Could not allocate archive workspace."); return -1; }
    memset(a, 0, sizeof(*a));
    int rc = -1;
    if (create) rc = tar_create(a, stage, dihos_is_yes(unsafe));
    else if (!tar_open_source(a, stage->positional[0]))
    {
        rc = tar_scan(a);
        if (!rc && extract) rc = tar_extract(a, stage->positional[1], dihos_is_yes(apply), dihos_is_yes(unsafe));
        if (!rc) tar_report(a, !strcmp(stage->name, "archive inspect"), extract, dihos_is_yes(apply));
        kfile_close(&a->input);
    }
    if (a->decoded) pmem_free_pages(a->decoded, (a->decoded_size + 4096) / 4096);
    pmem_free_pages(a, pages);
    return rc;
}
