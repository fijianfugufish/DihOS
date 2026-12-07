param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path $root 'build/native-wifi-radio-queues'
[IO.Directory]::CreateDirectory($dir) | Out-Null
$driver = Get-Content -Raw -LiteralPath (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
$start = $driver.IndexOf('static int qwifi_dp_post_buffers(')
$end = $driver.IndexOf('static int qwifi_dp_htt_ring_id_type(', $start)
if ($start -lt 0 -or $end -le $start) { throw 'RX posting functions missing' }
$posting = $driver.Substring($start, $end-$start)
$fixture = @'
#include <stdint.h>
#include <string.h>
#define QWIFI_WCN7850_DELAY_STA_START 1u
#define QWIFI_DP_WBM_BUFFER_RING_DWORDS 2u
#define QWIFI_DP_RXDMA_PER_PDEV 2u
#define QWIFI_DP_RX_REFILL_ENTRIES 8u
#define QWIFI_DP_RX_MON_STATUS_ENTRIES 4u
#define QWIFI_DP_RX_BUF_BYTES 2048u
#define QWIFI_DP_RX_MON_STATUS_BUF_BYTES 2048u
#define QWIFI_DP_RX_BUF_MAX 13u
#define QWIFI_HAL_RX_BUF_RBM_SW1_BM 6u
typedef struct { uint32_t entries, entry_dwords, hp_dwords, ring_id, mac_id; void *ring; } qwifi_dp_srng;
static uint32_t desc[3][16], g_qwifi_dp_wrp[64];
static qwifi_dp_srng g_qwifi_dp_rx_refill_ring = {8,2,0,160,0,desc[0]};
static qwifi_dp_srng g_qwifi_dp_rx_mon_status_ring[] = {{4,2,0,185,0,desc[1]},{4,2,0,193,1,desc[2]}};
static void *g_qwifi_dp_rx_bufs[QWIFI_DP_RX_BUF_MAX];
static uint64_t g_qwifi_dp_rx_buf_phys[QWIFI_DP_RX_BUF_MAX];
static uint32_t g_qwifi_dp_rx_buf_count;
static uint8_t pages[16][4096];
static unsigned live[16], alloc_calls, fail_at, allocator_error, premature_head;
static unsigned qwifi_pages_for(uint64_t bytes) { return (unsigned)((bytes+4095u)/4096u); }
static unsigned qwifi_dp_ring_idx(unsigned id) { return id-160; }
static uint64_t pmem_virt_to_phys(const void *p) {
    return 0x20000000u + (uint64_t)((uintptr_t)p-(uintptr_t)pages);
}
static void *qwifi_alloc_zero_lowdma(uint64_t bytes) {
    if (++alloc_calls == fail_at) return 0;
    unsigned i=0;
    while (i<16 && live[i]) ++i;
    if (i==16 || bytes>sizeof(pages[0])) { ++allocator_error; return 0; }
    live[i]=1;
    return memset(pages[i],0,sizeof(pages[i]));
}
static void pmem_free_pages(void *p, uint64_t count) {
    for (unsigned i=0; i<16; ++i) {
        if (p != pages[i]) continue;
        if (count != 1 || live[i] != 1) ++allocator_error;
        live[i]=0;
        return;
    }
    ++allocator_error;
}
static unsigned qwifi_dp_buf_addr_info(uint64_t pa, unsigned rbm, unsigned cookie) {
    return (unsigned)(pa>>32) | rbm<<8 | cookie<<12;
}
static void asm_dma_clean_range(const void *p, uint64_t bytes) {
    (void)bytes;
    uintptr_t addr = (uintptr_t)p;
    if (addr >= (uintptr_t)g_qwifi_dp_wrp &&
        addr < (uintptr_t)(g_qwifi_dp_wrp+64) &&
        *(const uint32_t*)p && alloc_calls < 13)
        ++premature_head;
}
#define qwifi_zero(p,n) memset(p,0,n)
#define terminal_print(s) ((void)(s))
#define terminal_print_inline_hex64(n) ((void)(n))
#define terminal_flush_log() ((void)0)
'@
$checks = @'
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int main(void) {
    /* Fail each allocation in turn, including both monitor rings. */
    for (fail_at=1; fail_at<=13; ++fail_at) {
        alloc_calls=0;
        CHECK(!qwifi_dp_prepare_rx_buffers());
        CHECK(alloc_calls==fail_at && !allocator_error && !premature_head);
        CHECK(!g_qwifi_dp_rx_buf_count && !g_qwifi_dp_rx_refill_ring.hp_dwords);
        CHECK(!g_qwifi_dp_rx_mon_status_ring[0].hp_dwords && !g_qwifi_dp_rx_mon_status_ring[1].hp_dwords);
        CHECK(!g_qwifi_dp_wrp[0] && !g_qwifi_dp_wrp[25] && !g_qwifi_dp_wrp[33]);
        for (unsigned i=0; i<QWIFI_DP_RX_BUF_MAX; ++i)
            CHECK(!live[i] && !g_qwifi_dp_rx_bufs[i] && !g_qwifi_dp_rx_buf_phys[i]);
        for (unsigned i=0; i<3; ++i)
            for (unsigned j=0; j<16; ++j) CHECK(!desc[i][j]);
    }
    alloc_calls=0; fail_at=0;
    CHECK(qwifi_dp_prepare_rx_buffers());
    CHECK(alloc_calls==13 && g_qwifi_dp_rx_buf_count==13 && !allocator_error && !premature_head);
    CHECK(g_qwifi_dp_wrp[0]==14 && g_qwifi_dp_wrp[25]==6 && g_qwifi_dp_wrp[33]==6);
    unsigned id=0;
    for (unsigned ring=0; ring<3; ++ring) {
        unsigned entries=ring ? 3 : 7;
        for (unsigned i=0; i<entries; ++i, ++id) {
            const unsigned cookie=id | (ring==2 ? 1u<<18 : 0u);
            CHECK(live[id] && g_qwifi_dp_rx_bufs[id]==pages[id]);
            CHECK(g_qwifi_dp_rx_buf_phys[id]==pmem_virt_to_phys(pages[id]));
            CHECK(desc[ring][i*2]==g_qwifi_dp_rx_buf_phys[id] && desc[ring][i*2+1]==((cookie<<12)|0x600u));
        }
    }
    /* A retry after successful posting must leave device-owned entries alone. */
    desc[0][0]=0x12345678u;
    CHECK(qwifi_dp_prepare_rx_buffers());
    CHECK(alloc_calls==13 && g_qwifi_dp_rx_buf_count==13 && desc[0][0]==0x12345678u);
    return 0;
}
'@
$c = Join-Path $dir 'rx_post_test.c'
$exe = Join-Path $dir 'rx_post_test.exe'
[IO.File]::WriteAllText($c, (($fixture,$posting,$checks) -join "`n"))
& $Clang -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -nostdlib -fuse-ld=lld '-Wl,/entry:main,/subsystem:console,/nodefaultlib' -I (Join-Path $root 'include') -I (Join-Path $root 'kernel/include') $c (Join-Path $root 'kernel/kwrappers/kstring.c') -o $exe
if ($LASTEXITCODE) { throw "RX posting test build failed ($LASTEXITCODE)" }
& $exe
if ($LASTEXITCODE) { throw "RX posting test failed on line $LASTEXITCODE" }
Write-Output 'PASS: native RX posting rolls back at each allocation and preserves cookies on retry'
