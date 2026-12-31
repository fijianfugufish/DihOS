#pragma once
#include "process/dihos_process_report.h"

static void report_append(char *line, uint32_t *at, const char *text)
{
    while (*text && *at < DIHOS_REPORT_LINE_BYTES - 1u) line[(*at)++] = *text++;
}

static void report_number(char *line, uint32_t *at, uint64_t number)
{
    char digits[20];
    uint32_t n = 0;
    do {
        digits[n++] = (char)('0' + number % 10);
        number /= 10;
    } while (number);
    while (n && *at < DIHOS_REPORT_LINE_BYTES - 1u) line[(*at)++] = digits[--n];
}

static const char *report_kind(uint32_t kind)
{
    return kind == DIHOS_REPORT_NATIVE ? "Native" : "SACX";
}

static const char *report_state(uint32_t state)
{
    switch (state) {
    case DIHOS_REPORT_LOADING: return "Loading";
    case DIHOS_REPORT_READY: return "Ready";
    case DIHOS_REPORT_WAITING: return "Waiting";
    case DIHOS_REPORT_EXITED: return "Exited";
    case DIHOS_REPORT_FAULTED: return "Faulted";
    case DIHOS_REPORT_STOPPED: return "Stopped";
    default: return "Unknown";
    }
}

static void report_rows(const dihos_report_row *rows, uint32_t count,
                        dihos_report_emit emit, void *context)
{
    static const char header[] = "ID  Type  State  Memory (KiB)  Name";
    static const char empty[] = "No processes or SACX tasks.";
    if (!count) { emit(empty, sizeof(empty) - 1u, context); return; }
    emit(header, sizeof(header) - 1u, context);
    for (uint32_t i = 0; i < count; ++i) {
        const dihos_report_row *row = &rows[i];
        char line[DIHOS_REPORT_LINE_BYTES];
        uint32_t at = 0;
        report_number(line, &at, row->id);
        report_append(line, &at, "  ");
        report_append(line, &at, report_kind(row->kind));
        report_append(line, &at, "  ");
        report_append(line, &at, report_state(row->state));
        report_append(line, &at, "  ");
        if (row->memory_known) report_number(line, &at, row->memory_bytes / 1024u);
        else report_append(line, &at, "--");
        report_append(line, &at, "  ");
        report_append(line, &at, row->name);
        emit(line, at, context);
    }
}
