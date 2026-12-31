#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "apps/sacx_runtime.h"
#include "process/dihos_process_report.h"
#include "process/dihos_user_runtime.h"

static dihos_process_handle native_handle = {1, 2};
static unsigned stops;
static unsigned lines;
static char output[DIHOS_REPORT_LINE_BYTES * 4];

uint32_t dihos_user_runtime_snapshot(dihos_user_task_info *out, uint32_t capacity)
{
    assert(capacity >= 1);
    *out = (dihos_user_task_info){0};
    out->handle = native_handle;
    out->state = DIHOS_USER_WAITING;
    out->memory_committed = 2048;
    strcpy(out->name, "0:/OS/System/Programs/demo.elf");
    return 1;
}

uint32_t sacx_runtime_task_snapshot(sacx_task_info *out, uint32_t capacity)
{
    assert(capacity >= 1);
    *out = (sacx_task_info){0};
    out->task_id = 7;
    out->state = SACX_TASK_FAULTED;
    out->arena_size = 4096;
    out->image_size = 3000;
    out->memory_size = 1024;
    strcpy(out->friendly_path, "0:/Programs/demo\napp.sacx");
    return 1;
}

int dihos_user_runtime_stop(dihos_process_handle handle)
{
    if (handle.slot != native_handle.slot || handle.generation != native_handle.generation)
        return -1;
    ++stops;
    return 0;
}

static void capture(const char *line, uint32_t length, void *context)
{
    assert(context == output && length < DIHOS_REPORT_LINE_BYTES);
    size_t at = strlen(output);
    assert(at + length + 2 <= sizeof(output));
    memcpy(output + at, line, length);
    output[at + length] = '\n';
    output[at + length + 1] = 0;
    ++lines;
}

int main(void)
{
    dihos_report_row rows[DIHOS_REPORT_MAX_ROWS] = {0};
    assert(dihos_report_snapshot(NULL, 0) == 0);
    assert(dihos_report_snapshot(rows, 1) == 1 && rows[1].kind == 0);
    assert(dihos_report_snapshot(rows, DIHOS_REPORT_MAX_ROWS) == 2);
    assert(rows[0].id == 131073 && rows[0].kind == DIHOS_REPORT_NATIVE);
    assert(rows[0].state == DIHOS_REPORT_WAITING && rows[0].memory_bytes == 2048);
    assert(rows[1].id == 7 && rows[1].kind == DIHOS_REPORT_SACX);
    assert(rows[1].state == DIHOS_REPORT_FAULTED && rows[1].memory_bytes == 5120);

    dihos_report_format(rows, 2, capture, output);
    assert(lines == 3);
    assert(strstr(output, "131073  Native  Waiting  2  demo.elf\n"));
    assert(strstr(output, "7  SACX  Faulted  5  demo?app.sacx\n"));
    native_handle.generation++;
    assert(dihos_report_stop_native(rows[0].id) < 0 && stops == 0);
    assert(dihos_report_snapshot(rows, 1) == 1);
    assert(dihos_report_stop_native(rows[0].id) == 0 && stops == 1);
    puts("PASS: process snapshot, report formatting, and generation-checked End");
}
