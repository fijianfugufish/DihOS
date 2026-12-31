#include "process/dihos_report_text.h"

void dihos_process_report_entry(const dihos_report_row *rows, uint32_t count,
                                dihos_report_emit emit, void *context)
{
    uint32_t native = 0;
    for (uint32_t i = 0; i < count; ++i) native += rows[i].kind == DIHOS_REPORT_NATIVE;
    char line[DIHOS_REPORT_LINE_BYTES];
    uint32_t at = 0;
    report_append(line, &at, "Native processes: ");
    report_number(line, &at, native);
    report_append(line, &at, "  SACX tasks: ");
    report_number(line, &at, count - native);
    emit(line, at, context);
    report_rows(rows, count, emit, context);
}
