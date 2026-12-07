param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$source = Get-Content -Raw (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
$function = [regex]::Match($source, '(?s)static int qwifi_ce_send_frame\([^;]+?\n\{.*?\n\}').Value
$buffered = [regex]::Match($source, '(?s)static int qwifi_ce_send_frame_buffered\([^;]+?\n\{.*?\n\}').Value
if (!$function -or !$buffered) { throw 'Cannot locate CE submit implementation' }
$prefix = @'
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define QWIFI_CE_COUNT 5
#define QWIFI_HTC_MAX_EP 8
#define QWIFI_HTC_MAX_FRAME_BYTES 2048
#define QWIFI_CE_SRC_DESC_DWORDS 4
#define QWIFI_CE_DESC_LEN_SHIFT 16
#define QWIFI_HTC_FLAG_NEED_CREDIT_UPDATE 1
#define QWIFI_CE_USE_SHADOW_REGS 1
#define QWIFI_CE_SHADOW_INVALID UINT32_MAX
#define QWIFI_CE_R2_HP 0
#define terminal_print(...) ((void)0)
#define terminal_print_inline_hex64(...) ((void)0)
#define terminal_flush_log(...) ((void)0)
typedef struct { uint32_t buffer_addr_low, buffer_addr_info, meta_info, flags; } qwifi_ce_src_desc;
typedef struct { void *src_ring; uint32_t src_entries, src_wp, src_shadow_idx; } qwifi_ce_pipe;
static qwifi_ce_pipe g_qwifi_ce[5];
static uint32_t g_qwifi_assoc_trace_active;
static uint32_t g_qwifi_htc_seq[8];
static uint32_t g_qwifi_ce_tx_busy[QWIFI_CE_COUNT];
static uint8_t buffer[2048];
static qwifi_ce_src_desc ring[16];
static int direct_count, shadow_count, allocations, frees, shadow_rc;
static void *qwifi_alloc_zero_lowdma(uint64_t n) { assert(n <= sizeof(buffer)); ++allocations; memset(buffer, 0, sizeof(buffer)); return buffer; }
static uint64_t qwifi_pages_for(uint64_t bytes) { return (bytes + 4095u) >> 12; }
static void pmem_free_pages(void *p, uint64_t pages) { assert(p == buffer && pages == 1); ++frees; }
static void qwifi_write_le32(void *p, uint32_t v) { memcpy(p, &v, 4); }
static void qwifi_copy_to_buf(void *d, const void *s, uint32_t n) { memcpy(d,s,n); }
static void asm_dma_clean_range(void *p, uint32_t n) { (void)p; (void)n; }
static uint64_t pmem_virt_to_phys(void *p) { return (uintptr_t)p; }
static uint32_t qwifi_ce_ring_dwords(uint32_t n, uint32_t d) { return n*d; }
static uint32_t qwifi_ce_desc_addr_info(uint64_t p) { return (uint32_t)(p>>32)&255; }
static uint32_t qwifi_ce_reg_src(uint32_t ce) { return ce*4096; }
static int qwifi_ath12k_write32_quiet(uint64_t b, uint32_t r, uint32_t v) { (void)b; (void)r; (void)v; ++direct_count; return 0; }
static int qwifi_ce_shadow_write(uint64_t b, uint32_t r, uint32_t v) { (void)b; (void)r; (void)v; ++shadow_count; return shadow_rc; }
'@
$main = @'
int main(void) {
    uint8_t payload[4] = {0};
    g_qwifi_ce[3] = (qwifi_ce_pipe){ring,16,0,34};
    assert(qwifi_ce_send_frame(1,3,2,payload,4,1,"test"));
    assert(shadow_count == 1 && direct_count == 0 && allocations == 1);
    g_qwifi_ce[3].src_shadow_idx = QWIFI_CE_SHADOW_INVALID;
    assert(qwifi_ce_send_frame(1,3,2,payload,4,1,"test"));
    assert(shadow_count == 1 && direct_count == 1 && allocations == 2);
    g_qwifi_ce[3].src_wp = 64;
    assert(!qwifi_ce_send_frame(1,3,2,payload,4,1,"test"));
    g_qwifi_ce[3].src_wp = 1;
    assert(!qwifi_ce_send_frame(1,3,2,payload,4,1,"test"));
    g_qwifi_ce[3].src_wp = 0;
    assert(!qwifi_ce_send_frame(1,3,2,payload,UINT32_MAX,1,"test"));
    assert(!qwifi_ce_send_frame(1,3,2,0,4,1,"test"));
    assert(allocations == 2 && direct_count == 1 && shadow_count == 1);
    g_qwifi_ce[3] = (qwifi_ce_pipe){ring,16,28,34};
    shadow_rc = -1;
    assert(!qwifi_ce_send_frame(1,3,2,payload,4,1,"echo"));
    assert(direct_count == 1 && shadow_count == 2 && frees == 1 && g_qwifi_ce[3].src_wp == 28);
    shadow_rc = 0;
    assert(qwifi_ce_send_frame(1,3,2,payload,4,1,"echo"));
    assert(direct_count == 1 && shadow_count == 3 && frees == 1 && g_qwifi_ce[3].src_wp == 32);
    uint8_t owned[16] = {0};
    int before = allocations;
    assert(!qwifi_ce_send_frame_buffered(1,3,2,payload,4,1,0,owned,11));
    shadow_rc = -1;
    assert(!qwifi_ce_send_frame_buffered(1,3,2,payload,4,1,0,owned,sizeof(owned)));
    shadow_rc = 0;
    assert(qwifi_ce_send_frame_buffered(1,3,2,payload,4,1,0,owned,sizeof(owned)));
    assert(before == allocations && frees == 1 && g_qwifi_ce[3].src_wp == 36);
    puts("PASS: CE uses one doorbell and a failed write preserves the queue");
    return 0;
}
'@
$out = Join-Path $root 'build/qwifi_ce_submit_test.c'
$exe = Join-Path $root 'build/qwifi_ce_submit_test.exe'
Set-Content -LiteralPath $out -Value ($prefix + "`n" + $buffered + "`n" + $function + "`n" + $main) -Encoding ASCII
& $Clang $out -o $exe
if ($LASTEXITCODE -ne 0) { throw 'CE test compilation failed' }
& $exe
if ($LASTEXITCODE -ne 0) { throw 'CE submit regression failed' }
