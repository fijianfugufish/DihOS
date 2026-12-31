#include "process/dihos_process_report.h"
#include "process/dihos_user_runtime.h"
#include "apps/sacx_runtime.h"
#include "process/dihos_report_text.h"

_Static_assert(DIHOS_USER_TASKS + SACX_RUNTIME_TASK_CAPACITY <= DIHOS_REPORT_MAX_ROWS,
               "increase process reporting capacity when runtime limits increase");

/* Set during boot before the desktop or any shell session is active. */
dihos_report_formatter dihos_report_module_formatter;

const char *dihos_report_kind_name(uint32_t kind) { return report_kind(kind); }
const char *dihos_report_state_name(uint32_t state) { return report_state(state); }

void dihos_report_format(const dihos_report_row *rows, uint32_t count,
                         dihos_report_emit emit, void *context)
{
    if (!emit || (!rows && count)) return;
    if (count > DIHOS_REPORT_MAX_ROWS) count = DIHOS_REPORT_MAX_ROWS;
    dihos_report_formatter formatter = dihos_report_module_formatter;
    (formatter ? formatter : report_rows)(rows, count, emit, context);
}

static void set_name(dihos_report_row *row, const char *name)
{
    const char *base = name;
    for (const char *p = name; *p; ++p)
        if ((*p == '/' || *p == '\\') && p[1]) base = p + 1;
    uint32_t i = 0;
    for (; i + 1 < sizeof(row->name) && base[i]; ++i)
        row->name[i] = (unsigned char)base[i] < 32 ? '?' : base[i];
    row->name[i] = 0;
}

uint32_t dihos_report_snapshot(dihos_report_row *rows, uint32_t capacity)
{
    static const uint32_t native_states[] = {
        0, DIHOS_REPORT_READY, DIHOS_REPORT_WAITING, DIHOS_REPORT_EXITED,
        DIHOS_REPORT_FAULTED, DIHOS_REPORT_STOPPED, DIHOS_REPORT_LOADING
    };
    static const uint32_t sacx_states[] = {
        0, DIHOS_REPORT_READY, DIHOS_REPORT_WAITING, DIHOS_REPORT_EXITED, DIHOS_REPORT_FAULTED
    };
    dihos_user_task_info native[DIHOS_USER_TASKS];
    sacx_task_info sacx[SACX_RUNTIME_TASK_CAPACITY];
    if (!rows || !capacity) return 0;
    uint32_t native_count = dihos_user_runtime_snapshot(native, DIHOS_USER_TASKS);
    uint32_t sacx_count = sacx_runtime_task_snapshot(sacx, SACX_RUNTIME_TASK_CAPACITY);
    uint32_t count = 0;
    for (uint32_t i = 0; i < native_count && count < capacity; ++i) {
        const dihos_user_task_info *task = &native[i];
        dihos_report_row *row = &rows[count++];
        *row = (dihos_report_row){0};
        row->kind = DIHOS_REPORT_NATIVE;
        row->id = ((uint32_t)task->handle.generation << 16) | task->handle.slot;
        if (task->state < sizeof(native_states) / sizeof(native_states[0]))
            row->state = native_states[task->state];
        row->memory_bytes = task->memory_committed;
        row->memory_known = task->memory_committed != 0;
        set_name(row, task->name[0] ? task->name : "Native fixture");
    }
    for (uint32_t i = 0; i < sacx_count && count < capacity; ++i) {
        const sacx_task_info *task = &sacx[i];
        dihos_report_row *row = &rows[count++];
        *row = (dihos_report_row){0};
        row->kind = DIHOS_REPORT_SACX;
        row->id = task->task_id;
        if (task->state < sizeof(sacx_states) / sizeof(sacx_states[0]))
            row->state = sacx_states[task->state];
        row->memory_bytes = (uint64_t)task->arena_size + task->memory_size;
        row->memory_known = 1;
        set_name(row, task->friendly_path[0] ? task->friendly_path : "SACX task");
    }
    return count;
}

int dihos_report_stop_native(uint32_t id)
{
    dihos_process_handle handle = {(uint16_t)id, (uint16_t)(id >> 16)};
    return dihos_user_runtime_stop(handle);
}
