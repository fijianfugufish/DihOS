// Allocate state lazily. A batch or flatten cursor owns one page. Distinct
// stores a bounded open-addressed index plus the exact keys for collision checks.
enum { VS_DISTINCT_SLOTS = 8192, VS_DISTINCT_BYTES = 256 * 1024 };
typedef struct dihos_stage_buffer
{
    unsigned count, used;
    char data[];
} dihos_stage_buffer;

static unsigned vs_buffer_pages(unsigned action)
{
    unsigned bytes = action == VS_DISTINCT ? VS_DISTINCT_SLOTS * sizeof(uint32_t) + VS_DISTINCT_BYTES
                                            : DIHOS_SCRIPT_VAR_VALUE_CAP;
    return (sizeof(dihos_stage_buffer) + bytes + 4095) / 4096;
}

static dihos_stage_buffer *vs_buffer(dihos_stream_stage *stage)
{
    if (!stage->buffer)
    {
        stage->buffer = pmem_alloc_pages(vs_buffer_pages(stage->action));
        if (!stage->buffer) return 0;
        unsigned index = stage->action == VS_DISTINCT ? VS_DISTINCT_SLOTS * sizeof(uint32_t) : 0;
        memset(stage->buffer, 0, sizeof(*stage->buffer) + index);
    }
    return stage->buffer;
}

static int vs_first(dihos_stage_buffer *b, sac_value item)
{
    uint32_t *slots = (uint32_t *)b->data;
    char *keys = (char *)(slots + VS_DISTINCT_SLOTS);
    unsigned kind = item.kind;
    const char *data = item.text;
    unsigned bytes;
    if (kind == SAC_INT || kind == SAC_FLOAT || kind == SAC_BOOL || kind == SAC_NULL)
    {
        if (kind == SAC_FLOAT) kind = SAC_INT;
        if (item.number == 0) item.number = 0;
        data = (const char *)&item.number;
        bytes = sizeof(item.number);
    }
    else bytes = sac_payload_size(item);
    uint32_t hash = 2166136261u ^ kind;
    for (unsigned i = 0; i < bytes; ++i) hash = (hash ^ (uint8_t)data[i]) * 16777619u;
    unsigned bucket = hash & (VS_DISTINCT_SLOTS - 1);
    while (slots[bucket])
    {
        const char *record = keys + slots[bucket] - 1;
        uint16_t length;
        memcpy(&length, record + 1, sizeof(length));
        if ((uint8_t)*record == kind && length == bytes && !memcmp(record + 3, data, bytes)) return 0;
        bucket = (bucket + 1) & (VS_DISTINCT_SLOTS - 1);
    }
    if (b->count >= VS_DISTINCT_SLOTS / 2 || bytes + 3 > VS_DISTINCT_BYTES - b->used) return -1;
    slots[bucket] = b->used + 1;
    char *record = keys + b->used;
    uint16_t length = (uint16_t)bytes;
    record[0] = (char)kind;
    memcpy(record + 1, &length, sizeof(length));
    memcpy(record + 3, data, bytes);
    b->used += bytes + 3;
    ++b->count;
    return 1;
}

// Drain the furthest downstream ready cursor before pulling another item.
// At EOF flush incomplete batches from left to right. A take discards work
// upstream of its cutoff but still allows its last item to finish downstream.
static unsigned vs_pending(const dihos_value_stream *s, int eof)
{
    unsigned partial = 0;
    for (unsigned i = s->stages; i > s->cutoff; --i)
    {
        const dihos_stream_stage *stage = &s->stage[i - 1];
        if (!stage->buffer || !stage->buffer->count) continue;
        if (stage->action == VS_FLATTEN) return i;
        if (stage->action == VS_BATCH)
        {
            if (stage->buffer->count == stage->remaining) return i;
            if (eof) partial = i;
        }
    }
    return partial;
}

static sac_value vs_pull_pending(sac_parser *p, dihos_stream_stage *stage)
{
    dihos_stage_buffer *b = stage->buffer;
    if (stage->action == VS_FLATTEN)
    {
        const char *cursor = b->data + b->used, *key;
        sac_value item = sac_next_record(&cursor, &key);
        b->used = (unsigned)(cursor - b->data);
        --b->count;
        return item;
    }
    memcpy(p->strings, b->data, b->used);
    p->used = b->used;
    unsigned n = b->count;
    b->used = b->count = 0;
    return sac_finish_collection(p, 0, n, 0);
}

static sac_value vs_inspection(sac_parser *p, const dihos_value_stream *s)
{
    static const char *const labels[] = {"count", "numbers", "strings", "booleans", "nulls", "lists", "dicts", "tables"};
    const unsigned *n = s->observed;
    const unsigned counts[] = {s->emitted, n[SAC_INT] + n[SAC_FLOAT], n[SAC_STRING], n[SAC_BOOL],
                               n[SAC_NULL], n[SAC_LIST], n[SAC_DICT], n[SAC_TABLE]};
    p->used = 0;
    for (unsigned i = 0; i < sizeof(counts) / sizeof(*counts); ++i)
        if (sac_append_record(p, labels[i], (sac_value){SAC_INT, counts[i], 0}))
            return sac_fail(p, "stream inspection result too large");
    return sac_finish_collection(p, 0, sizeof(counts) / sizeof(*counts), 1);
}
