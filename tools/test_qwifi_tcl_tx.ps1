param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$driver = Get-Content -Raw (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
function Get-TestFunction([string]$name) {
    $fn = [regex]::Match($driver, "(?ms)^static (?:uint32_t|int) ${name}\([^;{]*?\)\r?\n\{.*?^\}")
    if (!$fn.Success) { throw "Driver function missing: $name" }
    return $fn.Value
}
$stub = @'
#include <stdint.h>
#include <string.h>
#include "crypto/kwifi_rsn.h"
#define assert(expr) do { if (!(expr)) __builtin_trap(); } while (0)
#define QWIFI_WCN7850_DELAY_STA_START 1
#define QWIFI_DP_TCL_DATA_ENTRIES 128u
#define QWIFI_HAL_SRNG_RING_ID_SW2TCL1 24u
#define QWIFI_HAL_SRNG_RING_ID_WBM2SW0_RELEASE 128u
#define QWIFI_WBM2SW0_RELEASE_SHADOW_TP_IDX 21u
#define QWIFI_TCL_DATA_SHADOW_HP_IDX 12u
#define QWIFI_HW_TXRX_ETHERNET 2u
#define QWIFI_HW_TXRX_NATIVE_WIFI 1u
#define QWIFI_HW_TXRX_RAW 0u
#define QWIFI_HAL_RX_BUF_RBM_SW0_BM 5u
#define QWIFI_HAL_TCL_SW_CONFIG_BANK_ADDR 0xA4408Cu
#define terminal_print(...) ((void)0)
static unsigned start_snapshot, snapshots, nvalues;
static uint64_t snapshot[6];
static void terminal_print_inline(const char *s) {
    if (strstr(s,"EAPOL-Start TX")) { start_snapshot=1; nvalues=0; ++snapshots; }
    if (!strcmp(s,"\n")) start_snapshot=0;
}
static void terminal_print_inline_hex64(uint64_t v) {
    if (start_snapshot) { assert(nvalues<6); snapshot[nvalues++]=v; }
}
#define terminal_flush_log() ((void)0)
#define asm_dma_clean_range(...) ((void)0)
#define asm_dma_invalidate_range(...) ((void)0)
#define qwifi_dma_read_barrier() ((void)0)
#define qwifi_zero(p,l) memset(p,0,l)
#define qwifi_copy_to_buf(d,s,l) memcpy(d,s,l)
static uint32_t g_qwifi_connect_bssid_valid=1, g_qwifi_wmi_pairwise_key_sent, g_qwifi_htt_peer_map_valid=1;
static uint32_t g_qwifi_wmi_peer_authorized;
static struct { uint32_t qos; } g_qwifi_assoc_peer;
#define PCI_KERNEL_WIFI_AUTH_OPEN 1u
#define PCI_KERNEL_WIFI_AUTH_WPA2_ENTERPRISE 3u
static uint32_t g_qwifi_connect_auth_type=3u, g_qwifi_rx_key_mask;
static const uint8_t g_qwifi_vdev_mac[6]={2,10,11,12,13,14};
#define qwifi_mac_eq6(a,b) (memcmp(a,b,6)==0)
static uint32_t g_qwifi_htt_peer_map_hw_peer_id=0x23, g_qwifi_htt_peer_map_ast_hash=3;
static uint8_t g_qwifi_connect_bssid[6]={2,1,2,3,4,5}, page[4096];
static uint8_t pool[8][4096], command[120];
static uint32_t pool_pages, use_pool, refuse_command, g_qwifi_connect_chan_mhz=5180;
static uint32_t g_qwifi_data_epoch=1, g_qwifi_data_retry_epoch;
static uint32_t g_qwifi_wmi_vdev_start_max_tx_power_valid=1, g_qwifi_wmi_vdev_start_max_tx_power=21;
static uint32_t g_qwifi_htc_wmi_control_connected=1, g_qwifi_htc_wmi_control_eid=2, g_qwifi_htc_wmi_scan_eid=3;
static uint32_t g_qwifi_htc_wmi_control_tx_credits=8, g_qwifi_htc_wmi_scan_tx_credits=30;
#define QWIFI_WMI_MGMT_TX_SEND_CMDID 0x7008u
#define QWIFI_WMI_TAG_MGMT_TX_COMPL_EVENT 423u
#define QWIFI_WMI_TAG_MGMT_TX_SEND_CMD 422u
#define QWIFI_WMI_TAG_TX_SEND_PARAMS 644u
#define QWIFI_WMI_TLV_TAG_ARRAY_BYTE 17u
#define QWIFI_CE_WMI_CONTROL_TX 3u
#define qwifi_wmi_cmd_uses_scan_endpoint(id) 1
#define qwifi_htc_wmi_credit_cost(n) 1u
#define qwifi_wmi_tlv_hdr(tag,bytes) (((tag)<<16)|(bytes))
#define qwifi_wmi_tlv_cmd_hdr(tag,size) qwifi_wmi_tlv_hdr(tag,(size)-4)
#define qwifi_read_le32 word
static void qwifi_htc_wmi_credit_tx_done(uint32_t *credits,uint32_t eid,uint32_t bytes,const char *label) {
    assert(eid==3 && bytes<=sizeof(command) && *credits>0); --*credits;
}
static int qwifi_ce_send_frame_buffered(uint64_t bar,uint32_t ce,uint32_t eid,const uint8_t *cmd,
                                        uint32_t bytes,int update,const char *label,uint8_t *transport,uint32_t cap) {
    assert(bar && ce==3 && eid==3 && update && bytes+8<=cap && bytes<=sizeof(command));
    memcpy(command,cmd,bytes); memcpy(transport+8,cmd,bytes); return !refuse_command;
}
static int allow_seal;
static uint32_t kwifi_seal_station_data(uint8_t *out, uint32_t cap, const uint8_t ap[6],
                                        const uint8_t *eth,uint32_t len) {
    assert(cap >= len + 36 && !memcmp(ap,g_qwifi_connect_bssid,6));
    assert(!memcmp(eth+6,g_qwifi_vdev_mac,6));
    if (!allow_seal) return 0;
    memset(out,0xd7,len+36);
    return len+36;
}
static uint32_t rdp[256], tcl[1024], wbm[1024], *g_qwifi_dp_rdp=rdp, g_qwifi_dp_tx_comp_ready=1;
static int page_busy, block_head, block_tail;
static uint32_t head, tail;
typedef struct { void *ring; uint32_t entries, entry_dwords, hp_dwords; } qwifi_dp_srng;
static qwifi_dp_srng g_qwifi_dp_tcl_data_ring={tcl,128,8,0}, g_qwifi_dp_tx_comp_ring={wbm,128,8,0};
static void qwifi_write_le32(void *p,uint32_t v) { memcpy(p,&v,4); }
static void qwifi_write_le16(void *p,uint16_t v) { memcpy(p,&v,2); }
static uint32_t word(const uint8_t *p) { uint32_t v; memcpy(&v,p,4); return v; }
static void *qwifi_alloc_zero_lowdma(uint32_t n) {
    assert(n == 4096);
    if (use_pool) { assert(pool_pages<8); return pool[pool_pages++]; }
    assert(!page_busy); page_busy=1; memset(page,0,n); return page;
}
static void pmem_free_pages(void *p,int n) { assert(p==page && page_busy && n==1); page_busy=0; }
static uint64_t pmem_virt_to_phys(void *p) {
    for (unsigned i=0;i<pool_pages;++i) if (p==pool[i]) return 0x189000000ull+4096u*i;
    assert(p==page); return 0x89675000u;
}
static int qwifi_dp_tcl_setup(uint64_t bar) { return bar != 0; }
static int qwifi_ath12k_write32_quiet(uint64_t b,uint32_t r,uint32_t v) {
    assert(b && ((r==QWIFI_HAL_TCL_SW_CONFIG_BANK_ADDR && v==0x4a04) ||
                 (r==QWIFI_HAL_TCL_SW_CONFIG_BANK_ADDR+4 && v==0x4a04) ||
                 (r==QWIFI_HAL_TCL_SW_CONFIG_BANK_ADDR+8 && v==0x4a38)));
    return 0;
}
static int qwifi_ce_shadow_write(uint64_t b,uint32_t i,uint32_t v) {
    assert(b); if(i==12) { if(block_head) return -1; head=v; } else { assert(i==21); if(block_tail) return -1; tail=v; } return 0;
}
'@
$checks = @'
int main(void) {
    uint8_t eth[60] = {1,0x80,0xc2,0,0,3, 2,10,11,12,13,14, 0x88,0x8e,1,1,0,0};
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==8 && page_busy);
    assert(tcl[0]==0x89675000 && tcl[1]==0x80500 && tcl[2]==2 && tcl[3]==0x50000);
    assert(tcl[4]==((1u<<21)|104) && tcl[6]==0x300023);
    assert(word(page+24)==0x89675080 && word(page+28)==(36u<<16 | 0x3900));
    assert(word(page+72)==0x80000100u && page[128]==8 && page[129]==1);
    assert(memcmp(page+132,g_qwifi_connect_bssid,6)==0 && memcmp(page+138,eth+6,6)==0);
    assert(memcmp(page+144,eth,6)==0 && page[150] == 16);
    assert(memcmp(page+152,"\xaa\xaa\x03\x00\x00\x00\x88\x8e",8)==0 && memcmp(page+160,eth+14,4)==0);
    assert(snapshots==1 && nvalues==6 && snapshot[0]==8 && snapshot[1]==0 &&
           snapshot[2]==0 && snapshot[3]==0 && snapshot[4]==0 && snapshot[5]==0);
    rdp[24]=8; /* Hardware consumed the TCL descriptor, but still owns the page. */
    wbm[0]=tcl[0]; wbm[1]=tcl[1]-(1u<<12); wbm[2]=3; rdp[128]=8;
    assert(!qwifi_dp_tx_comp_poll(1,0) && page_busy && tail==8);
    wbm[8]=tcl[0]; wbm[9]=tcl[1]; wbm[10]=3; rdp[128]=16; block_tail=1;
    assert(qwifi_dp_tx_comp_poll(1,0)==1 && !page_busy && tail==8);
    block_tail=0;
    assert(!qwifi_dp_tx_comp_poll(1,0) && tail==16);
    qwifi_dp_log_start_tx();
    assert(nvalues==6 && snapshot[0]==8 && snapshot[1]==8 && snapshot[2]==16 &&
           snapshot[3]==16 && snapshot[4]==1 && snapshot[5]==1);
    eth[16]=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==8 && !page_busy);
    eth[16]=0; block_head=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==8 && !page_busy);
    block_head=0;
    eth[12]=0x08; eth[13]=0;
    memset(eth,0xff,6);
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==8);
    g_qwifi_wmi_peer_authorized=1; g_qwifi_rx_key_mask=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==8);
    g_qwifi_wmi_pairwise_key_sent=1; g_qwifi_rx_key_mask=0;
    g_qwifi_htt_peer_map_valid=0;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==8);
    g_qwifi_htt_peer_map_valid=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==8);
    g_qwifi_rx_key_mask=1;
    eth[6]^=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==8);
    eth[6]^=1;
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==16 && page_busy);
    assert(tcl[10]==6 && tcl[11]==0x50000 && tcl[12]==((1u<<21)|104u) && tcl[14]==0x300023);
    const uint8_t *air=page+128;
    assert(word(page+24)==0x89675080 && word(page+28)==((sizeof(eth)+18u)<<16 | 0x0300));
    assert(word(page+72)==0x80008100u && air[0]==8 && air[1]==0x41);
    assert(!memcmp(air+4,g_qwifi_connect_bssid,6) && !memcmp(air+10,g_qwifi_vdev_mac,6) && !memcmp(air+16,eth,6));
    assert(!memcmp(air+24,"\xaa\xaa\x03\x00\x00\x00",6));
    assert(!memcmp(air+30,eth+12,sizeof(eth)-12));
    assert(g_qwifi_native_data_submitted==1);
    assert(g_qwifi_data_submitted==1 && !g_qwifi_data_completed);
    wbm[16]=tcl[8]; wbm[17]=tcl[9]; wbm[18]=3; rdp[128]=24;
    assert(qwifi_dp_tx_comp_poll(1,0)==1 && !page_busy);
    assert(g_qwifi_data_completed==1 && g_qwifi_data_last_release==3);
    eth[12]=0x88; eth[13]=0x8e;
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==24);
    assert(tcl[18]==4 && tcl[19]==0x10000 && tcl[22]==0x300023 && !memcmp(page,eth,sizeof(eth)));
    wbm[24]=tcl[16]; wbm[25]=tcl[17]; wbm[26]=3; rdp[128]=32;
    assert(qwifi_dp_tx_comp_poll(1,0)==1);
    eth[0]=2; eth[12]=8; eth[13]=0;
    g_qwifi_assoc_peer.qos=1;
    g_qwifi_htt_peer_map_valid=0;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==24);
    g_qwifi_htt_peer_map_valid=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==24);
    allow_seal=1; block_head=1;
    assert(!qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && !page_busy && head==24);
    assert(!g_qwifi_host_ccmp_submitted);
    block_head=0;
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==32);
    assert(tcl[26]==10 && tcl[27]==0x10000 && tcl[28]==72 && tcl[29]==0x31 && tcl[30]==0x300023);
    assert(word(page+72)==0 && word(page+28)==((sizeof(eth)+36u)<<16 | 0x3900));
    for (unsigned i=0;i<sizeof(eth)+36u;++i) assert(air[i]==0xd7);
    wbm[32]=tcl[24]; wbm[33]=tcl[25]; wbm[34]=0; rdp[128]=40; /* TQM released the data */
    assert(qwifi_dp_tx_comp_poll(1,0)==1);
    memset(eth,0xff,6); eth[13]=6;
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==40 && tcl[34]==10);
    assert(tcl[35]==0x10000 && tcl[36]==72 && word(page+72)==0);
    assert(tcl[37]==0x31 && g_qwifi_host_ccmp_submitted==2 && g_qwifi_native_data_submitted==1);
    wbm[40]=tcl[32]; wbm[41]=tcl[33]; wbm[42]=3; rdp[128]=48;
    assert(qwifi_dp_tx_comp_poll(1,0)==1);
    g_qwifi_connect_auth_type=PCI_KERNEL_WIFI_AUTH_OPEN; g_qwifi_rx_key_mask=0;
    assert(qwifi_dp_tx_l2_ethernet(1,eth,sizeof(eth)) && head==48 && tcl[42]==4 && tcl[44]==sizeof(eth) && !memcmp(page,eth,sizeof(eth)));
    uint8_t dhcp[342]={0};
    memcpy(dhcp,eth,14);
    dhcp[13]=0;
    g_qwifi_connect_auth_type=PCI_KERNEL_WIFI_AUTH_WPA2_ENTERPRISE;
    g_qwifi_data_retry_epoch=g_qwifi_data_epoch;
    assert(!qwifi_dp_tx_l2_ethernet(1,dhcp,sizeof(dhcp)) && !pool_pages);
    g_qwifi_rx_key_mask=1; use_pool=1;
    assert(qwifi_dp_tx_l2_ethernet(1,dhcp,sizeof(dhcp)) && head==48 && pool_pages==1);
    uint32_t token=word(command+12);
    assert(word(command)==0x7008 && word(command+4)==0x01a60020u && word(command+8)==0);
    assert(word(command+16)==0 && word(command+20)==0x89000080u && word(command+24)==1);
    assert(word(command+28)==378 && word(command+32)==64 && word(command+36)==1);
    assert(word(command+40)==((17u<<16)|64u) && !memcmp(command+44,pool[0]+128,64));
    assert(word(command+108)==((644u<<16)|8u) && word(command+112)==((4u<<28)|42u) && word(command+116)==(1u<<20));
    assert(pool[0][128+377]==0xd7 && g_qwifi_sta_submitted==1 && !g_qwifi_sta_acked);
    /* Native log: 44-byte fixed payload on channel, 16-byte payload for the
     * old off-channel discard. Only our own on-channel response frees DMA. */
    uint32_t event[12]={0x01a7002cu,1,0,1,0x301,0xffffffc4u};
    uint32_t offchan[]={0x02820010u,token,1,1,0};
    assert(!qwifi_sta_data_complete((uint8_t*)offchan,sizeof(offchan)));
    assert(!qwifi_sta_data_complete((uint8_t*)event,sizeof(event)) && g_qwifi_sta_data[0].token==token);
    assert(token==32u);
    event[1]=token;
    assert(!qwifi_sta_data_complete((uint8_t*)event,sizeof(event)-4) && g_qwifi_sta_data[0].token==token);
    assert(qwifi_sta_data_complete((uint8_t*)event,sizeof(event)) && !g_qwifi_sta_data[0].token && g_qwifi_sta_acked==1);
    refuse_command=1;
    assert(!qwifi_sta_data_send(1,dhcp,sizeof(dhcp)) && !g_qwifi_sta_data[0].token && g_qwifi_sta_submitted==1);
    refuse_command=0;
    for (unsigned i=0;i<8;++i) assert(qwifi_sta_data_send(1,dhcp,sizeof(dhcp)));
    assert(!qwifi_sta_data_send(1,dhcp,sizeof(dhcp)) && pool_pages==8);
    assert(qwifi_sta_data_complete((uint8_t*)event,sizeof(event)) && g_qwifi_sta_data[0].token && g_qwifi_sta_acked==1);
    event[1]=g_qwifi_sta_data[0].token; event[2]=3;
    assert(qwifi_sta_data_complete((uint8_t*)event,sizeof(event)) && g_qwifi_sta_failed==1 && !g_qwifi_sta_discard_epoch);
    assert(qwifi_sta_data_send(1,dhcp,sizeof(dhcp)) && pool_pages==8);
    event[1]=g_qwifi_sta_data[0].token; event[2]=1;
    assert(qwifi_sta_data_complete((uint8_t*)event,sizeof(event)) && !qwifi_sta_data_send(1,dhcp,sizeof(dhcp)));
    ++g_qwifi_data_epoch;
    assert(qwifi_sta_data_send(1,dhcp,sizeof(dhcp)));
    /* Keep seven packets outstanding across wire-ID rollover. */
    g_qwifi_htc_wmi_scan_tx_credits=100;
    uint32_t mgmt_id=0;
    for (unsigned i=0;i<80;++i) {
        mgmt_id=qwifi_next_mgmt_id(mgmt_id);
        assert(mgmt_id>=1 && mgmt_id<32);
        event[1]=word(command+12); event[2]=0;
        assert(event[1]>=32 && event[1]<=63 && (event[1]%8)==0);
        assert(qwifi_sta_data_complete((uint8_t*)event,sizeof(event)));
        assert(qwifi_sta_data_send(1,dhcp,sizeof(dhcp)) && pool_pages==8);
    }
    return 0;
}
'@
$code = @($stub,(Get-TestFunction 'qwifi_wmi_build_80211_eapol_frame'),
    (Get-Content -Raw (Join-Path $root 'kernel/pci/qwifi_tcl_tx.inc')),
    (Get-Content -Raw (Join-Path $root 'kernel/pci/qwifi_sta_data_tx.inc')),
    (Get-TestFunction 'qwifi_dp_tx_l2_ethernet_locked'),(Get-TestFunction 'qwifi_dp_tx_l2_ethernet'),
    (Get-TestFunction 'qwifi_dp_tx_comp_poll'),$checks) -join "`n"
$source = Join-Path $root 'build/qwifi_tcl_tx_test.c'
$exe = Join-Path $root 'build/qwifi_tcl_tx_test.exe'
Set-Content -LiteralPath $source -Encoding ascii -Value $code
& $Clang -std=c11 -O2 -ffreestanding -fno-builtin -nostdlib -fuse-ld=lld '-Wl,/entry:main,/subsystem:console,/nodefaultlib' -I (Join-Path $root 'include') -I (Join-Path $root 'kernel/include') $source (Join-Path $root 'kernel/kwrappers/kstring.c') -o $exe
if ($LASTEXITCODE) { throw 'TCL transmit test failed to compile' }
& $exe
if ($LASTEXITCODE) { throw 'TCL transmit regression failed' }
Write-Output 'PASS: WCN7850 EAPOL, firmware and station-encrypted data descriptors, DMA lifetime and completion retries'
