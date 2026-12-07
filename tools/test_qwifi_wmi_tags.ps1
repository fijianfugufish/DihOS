param()
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$source = Get-Content -Raw (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
# Linux ath12k enum wmi_tlv_tag values. These are protocol identifiers, not
# source line numbers. Keep this offline so tests don't depend on the network.
# https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/wmi.h
$expected = @{
    VDEV_SET_PARAM_CMD = 95
    REORDER_QUEUE_SETUP_CMD = 549
    MGMT_TX_SEND_CMD = 422
    MGMT_TX_COMPL_EVENT = 423
    MGMT_TX_HDR = 159
    OFFCHAN_DATA_TX_SEND_CMD = 643
    OFFCHAN_DATA_TX_COMPL_EVENT = 642
    TX_SEND_PARAMS = 644
}
foreach ($name in $expected.Keys) {
    $m = [regex]::Match($source, "(?m)^#define QWIFI_WMI_TAG_$name (0x[0-9A-Fa-f]+|[0-9]+)u")
    if (!$m.Success) { throw "Missing WMI tag $name" }
    $literal = $m.Groups[1].Value
    $base = if ($literal.StartsWith('0x')) { 16 } else { 10 }
    $actual = [Convert]::ToUInt32($literal, $base)
    if ($actual -ne $expected[$name]) {
        throw "Wrong WMI tag ${name}: actual=$actual expected=$($expected[$name])"
    }
}
# The 36-byte fixed management-send struct has a 32-byte TLV payload.
$mgmt = [regex]::Match($source, '(?m)^#define QWIFI_WMI_TAG_MGMT_TX_SEND_CMD ([0-9]+)u')
$wire = ([uint32]$mgmt.Groups[1].Value -shl 16) -bor 32
if ($wire -ne 0x01A60020) { throw 'Incorrect management TX fixed TLV header' }
# The TX and RX format selectors are values in enum wmi_tlv_vdev_param.
# Firmware also accepts 0x61 as a parameter ID, for vdev capabilities.
foreach ($param in @{TX_ENCAP_TYPE = 0x30; RX_DECAP_TYPE = 0x5b}.GetEnumerator()) {
    $m = [regex]::Match($source, "(?m)^#define QWIFI_WMI_VDEV_PARAM_$($param.Key) (0x[0-9A-Fa-f]+)u")
    if (!$m.Success -or [Convert]::ToUInt32($m.Groups[1].Value, 16) -ne $param.Value) {
        throw "Wrong WMI vdev parameter ID for $($param.Key)"
    }
}
Write-Output 'PASS: WMI wire tags, management TX header and vdev TX/RX format parameter IDs'
