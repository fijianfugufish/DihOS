// Two independent generations per record. Replace only the older slot.
namespace {
struct TerminalRecord
{
    uint32_t magic, size;
    uint64_t generation;
    uint32_t checksum, version;
};

constexpr uint32_t historyMagic = 0x48544944, settingsMagic = 0x53544944;
constexpr uint32_t historyMax = DIHOS_MODE_HISTORY_CAP * (16384u + (DIHOS_HISTORY_GROUPS - 1) * DIHOS_MODE_HISTORY_LINE_CAP + 4u * DIHOS_HISTORY_GROUPS);
static const char *recordPath(uint32_t magic, unsigned slot)
{
    if (magic == historyMagic)
        return desktop_profile_path(slot ? "0:/Documents/Terminal/history.1" : "0:/Documents/Terminal/history.0");
    return desktop_profile_path(slot ? "0:/Documents/Terminal/settings.1" : "0:/Documents/Terminal/settings.0");
}

static uint32_t recordChecksum(const TerminalRecord *record)
{
    uint32_t hash = 2166136261u;
    const auto *bytes = reinterpret_cast<const uint8_t *>(record);
    for (uint32_t i = 0; i < sizeof(*record) + record->size; ++i)
        if (i < 16 || i >= 20) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static bool validHistory(const uint8_t *data, uint32_t size)
{
    unsigned counts[DIHOS_HISTORY_GROUPS] = {};
    while (size)
    {
        if (size < 4 || data[0] >= DIHOS_HISTORY_GROUPS || data[1] > 1 || (data[0] && data[1])) return false;
        if (++counts[data[0]] > DIHOS_MODE_HISTORY_CAP) return false;
        unsigned length = data[2] + 256u * data[3];
        if (!length || length > size - 4 || length >= (data[1] ? 16384u : DIHOS_MODE_HISTORY_LINE_CAP)) return false;
        for (unsigned i = 0; i < length; ++i) if (!data[4 + i]) return false;
        data += 4 + length;
        size -= 4 + length;
    }
    return true;
}

static bool validSettings(const dihos_terminal_settings &s)
{
    if (s.profile > 1 || s.private_history > 1 || s.prompt[sizeof(s.prompt)-1] ||
        s.search[sizeof(s.search)-1] || (*s.search && *s.search != '/')) return false;
    for (const unsigned char c : s.prompt) if (c && (c < 32 || c > 126)) return false;
    return true;
}

static uint64_t recordPages(uint32_t bytes)
{
    return (sizeof(TerminalRecord) + bytes + 4095u) / 4096u;
}

static void freeRecord(TerminalRecord *r)
{
    if (r) pmem_free_pages(r, recordPages(r->size));
}

static TerminalRecord *loadRecord(uint32_t magic, uint64_t &generation, bool &damaged)
{
    generation = 0;
    damaged = false;
    TerminalRecord *best = nullptr;
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        const char *path = recordPath(magic, slot);
        FILINFO info;
        FRESULT found = f_stat(path, &info);
        if (found == FR_NO_FILE || found == FR_NO_PATH) continue;
        KFile file;
        if (found != FR_OK || kfile_open(&file, path, KFILE_READ)) { damaged = true; continue; }
        uint64_t bytes = kfile_size(&file);
        const uint32_t limit = magic == historyMagic ? historyMax : sizeof(dihos_terminal_settings);
        if (bytes < sizeof(TerminalRecord) || bytes > sizeof(TerminalRecord) + limit)
        {
            kfile_close(&file);
            damaged = true;
            continue;
        }
        unsigned size = (unsigned)bytes - sizeof(TerminalRecord);
        auto *r = static_cast<TerminalRecord *>(pmem_alloc_pages(recordPages(size)));
        uint32_t got = 0;
        bool ok = r && !kfile_read(&file, r, (uint32_t)bytes, &got) && got == bytes;
        kfile_close(&file);
        if (!ok || r->magic != magic || r->version != 1 || r->size != size ||
            !r->generation || (r->generation & 1u) != slot || r->checksum != recordChecksum(r) ||
            !(magic == historyMagic ? validHistory(reinterpret_cast<uint8_t *>(r + 1), size) :
              size == sizeof(dihos_terminal_settings) && validSettings(*reinterpret_cast<dihos_terminal_settings *>(r + 1))))
        {
            if (r) pmem_free_pages(r, recordPages(size));
            damaged = true;
            continue;
        }
        if (r->generation <= generation) { freeRecord(r); continue; }
        freeRecord(best);
        best = r;
        generation = r->generation;
    }
    return best;
}

// Never truncate or erase an unrelated document with a reserved filename.
static bool ownedRecord(const char *path, uint32_t magic)
{
    KFile file;
    if (kfile_open(&file, path, KFILE_READ)) return false;
    uint32_t header = 0, got = 0;
    bool match = !kfile_read(&file, &header, sizeof(header), &got) && got == sizeof(header) && header == magic;
    kfile_close(&file);
    return match;
}

static bool storeRecord(TerminalRecord *r, uint64_t &generation)
{
    if (!kfile_storage_writable() || generation == UINT64_MAX) return false;
    const char *path = recordPath(r->magic, (generation + 1u) & 1u);
    if (!*path || !dihos_terminal_write_allowed(path + 2)) return false;
    FILINFO info;
    const char *folder = "0:/Documents/Terminal";
    FRESULT found = f_stat(folder, &info);
    if (found == FR_NO_FILE || found == FR_NO_PATH)
    {
        if (found == FR_NO_PATH)
        {
            const char *parent = "0:/Documents";
            FRESULT parentResult = f_stat(parent, &info);
            if (parentResult == FR_NO_FILE)
            {
                if (!dihos_terminal_write_allowed(parent + 2) || kfile_mkdir(parent)) return false;
            }
            else if (parentResult != FR_OK || !(info.fattrib & AM_DIR)) return false;
        }
        if (kfile_mkdir(folder)) return false;
    }
    else if (found != FR_OK || !(info.fattrib & AM_DIR)) return false;
    r->generation = generation + 1;
    r->version = 1;
    r->checksum = recordChecksum(r);
    FIL file;
    found = f_stat(path, &info);
    if (found != FR_NO_FILE && (found != FR_OK || (info.fattrib & AM_DIR) || !ownedRecord(path, r->magic)))
        return false;
    if (f_open(&file, path, FA_WRITE | (found == FR_NO_FILE ? FA_CREATE_NEW : FA_CREATE_ALWAYS)) != FR_OK)
        return false;
    UINT written = 0, bytes = sizeof(*r) + r->size;
    bool ok = f_write(&file, r, bytes, &written) == FR_OK && written == bytes && f_sync(&file) == FR_OK;
    if (f_close(&file) != FR_OK) ok = false;
    if (!ok) { (void)kfile_unlink(path); return false; }
    generation = r->generation;
    return true;
}
}
