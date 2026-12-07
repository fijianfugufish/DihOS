param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$driver = Get-Content -Raw -LiteralPath (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
$build = Join-Path $root 'build'
function Get-DriverFunction($name) {
    $match = [regex]::Match($driver, "(?ms)^static [^;{`r`n]+?\b${name}\([^;{]*?\)\r?\n\{.*?^\}")
    if (!$match.Success) { throw "Missing driver function $name" }
    $match.Value
}
$defines = [regex]::Matches($driver, '(?m)^#define QWIFI_(?:WMI|CE)_\w+ (?:0x[0-9a-fA-F]+|[0-9]+)u\s*$') | ForEach-Object Value
$functions = foreach ($name in @('qwifi_read_le32', 'qwifi_read_le64', 'qwifi_write_le32', 'qwifi_wmi_tlv_hdr',
        'qwifi_wmi_tlv_cmd_hdr', 'qwifi_wmi_parse_service_ready', 'qwifi_enable_peer_stats',
        'qwifi_peer_stats_tlv', 'qwifi_read_peer_stats', 'qwifi_request_peer_stats')) {
    Get-DriverFunction $name
}
[IO.File]::WriteAllText((Join-Path $build 'qwifi_peer_stats_test.inc'), (($defines + $functions) -join "`n"))
$exe = Join-Path $build 'qwifi_peer_stats_test.exe'
& $Clang -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -nostdlib -fuse-ld=lld '-Wl,/entry:main,/subsystem:console,/nodefaultlib' -I $build -I (Join-Path $root 'include') -I (Join-Path $root 'kernel/include') (Join-Path $PSScriptRoot 'test_qwifi_peer_stats.c') (Join-Path $root 'kernel/kwrappers/kstring.c') -o $exe
if ($LASTEXITCODE) { throw "Peer stats test build failed ($LASTEXITCODE)" }
& $exe
if ($LASTEXITCODE) { throw "Peer stats test failed on line $LASTEXITCODE" }
Write-Output 'PASS: WCN7850 peer stats capability, wire commands, AP response validation and bounded timeout'
