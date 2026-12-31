#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIHOS_REPORT_ABI 1u
#define DIHOS_REPORT_MAX_ROWS 20u
#define DIHOS_REPORT_NAME_BYTES 64u
#define DIHOS_REPORT_LINE_BYTES 160u

enum { DIHOS_REPORT_NATIVE = 1, DIHOS_REPORT_SACX = 2 };
enum {
    DIHOS_REPORT_LOADING = 1, DIHOS_REPORT_READY, DIHOS_REPORT_WAITING,
    DIHOS_REPORT_EXITED, DIHOS_REPORT_FAULTED, DIHOS_REPORT_STOPPED
};

typedef struct dihos_report_row {
    uint64_t memory_bytes;
    uint32_t id, kind, state, memory_known;
    char name[DIHOS_REPORT_NAME_BYTES];
} dihos_report_row;

typedef void (*dihos_report_emit)(const char *line, uint32_t length, void *context);
typedef void (*dihos_report_formatter)(const dihos_report_row *, uint32_t,
                                       dihos_report_emit, void *);

uint32_t dihos_report_snapshot(dihos_report_row *rows, uint32_t capacity);
int dihos_report_stop_native(uint32_t id);
const char *dihos_report_kind_name(uint32_t kind);
const char *dihos_report_state_name(uint32_t state);
void dihos_report_format(const dihos_report_row *rows, uint32_t count,
                         dihos_report_emit emit, void *context);
void dihos_report_load_module(void);

#ifdef __cplusplus
}
#endif
