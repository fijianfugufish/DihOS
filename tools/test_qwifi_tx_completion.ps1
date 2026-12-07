param([string]$Clang = "C:\Program Files\LLVM\bin\clang.exe")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$source = Get-Content -Raw (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
# Compile the actual driver function against a deterministic fake transport/clock.
$pattern = '(?s)static int qwifi_wmi_wait_mgmt_tx_completion\([^;]+?\n\{.*?\n\}'
$match = [regex]::Match($source, $pattern)
if (!$match.Success) { throw 'Cannot locate completion wait implementation' }
$function = $match.Value
$globals = [regex]::Matches($function, '\bg_qwifi_\w+') | ForEach-Object Value | Sort-Object -Unique
$declarations = ($globals | ForEach-Object { "static uint64_t $_;" }) -join "`n"
$reset = ($globals | ForEach-Object { "$_ = 0;" }) -join "`n"
$prefix = @'
#include <stdint.h>
#include <stdio.h>
#define QWIFI_CE_HTC_CONTROL_RX 0
#define QWIFI_CE_WMI_CONTROL_RX 1
#define terminal_print(...) ((void)0)
#define terminal_print_inline_hex64(...) ((void)0)
#define terminal_flush_log(...) ((void)0)
#define qwifi_dp_tx_comp_poll(...) 0u
#define qwifi_dp_tcl_log_state(...) ((void)0)
#define qwifi_wmi_debug_print_recent_events(...) ((void)0)
#define qwifi_log_elapsed(...) ((void)0)
static uint64_t now;
static int scenario, timed;
static uint64_t qwifi_time_us(void) { now += 1000; return timed ? now : 0; }
static void short_delay(void) {}
'@
$transport = @'
static void qwifi_ce_poll_rx_pipe(uint64_t bar, uint32_t pipe) {
    (void)bar; (void)pipe;
    if (scenario == 1) {
        ++g_qwifi_wmi_event_count;
        ++g_qwifi_wmi_mgmt_rx_event_count;
    }
    if (scenario >= 2) {
        ++g_qwifi_wmi_mgmt_tx_event_count;
        g_qwifi_wmi_mgmt_tx_last_desc = scenario == 4 ? 99 : 7;
        g_qwifi_wmi_mgmt_tx_last_status = scenario == 3 ? 1 : 0;
    }
}
'@
$main = @'
int main(void) {
    for (timed = 0; timed <= 1; ++timed) {
        for (scenario = 0; scenario <= 4; ++scenario) {
            reset_state();
            int got = qwifi_wmi_wait_mgmt_tx_completion(1, 7, 0, 4, "test");
            if (got != (scenario == 2) || g_qwifi_htc_wmi_control_tx_credits != 0) {
                printf("FAIL timed=%d scenario=%d result=%d credits=%llu\n",
                       timed, scenario, got, (unsigned long long)g_qwifi_htc_wmi_control_tx_credits);
                return 1;
            }
        }
    }
    puts("PASS: 10 completion/timeout/credit cases (clock and fallback)");
    return 0;
}
'@
$out = Join-Path $root 'build/qwifi_tx_completion_test.c'
$exe = Join-Path $root 'build/qwifi_tx_completion_test.exe'
$generated = $prefix + "`n" + $declarations + "`n" + $transport + "`n" + $function + "`nstatic void reset_state(void) {`n" + $reset + "`nnow = 0;`n}`n" + $main
Set-Content -LiteralPath $out -Value $generated -Encoding ASCII
& $Clang $out -o $exe
if ($LASTEXITCODE -ne 0) { throw 'Host test compilation failed' }
& $exe
if ($LASTEXITCODE -ne 0) { throw 'Completion regression test failed' }
