#pragma once
#include <stddef.h>
#include <stdint.h>

/* WPA2 Enterprise with negotiated CCMP-128 and EAPOL-Key descriptor version 2. */
void kwifi_rsn_end(void);
int kwifi_rsn_begin(const uint8_t msk[64]);
int kwifi_rsn_receive(const uint8_t *packet, size_t len);
int kwifi_rsn_poll(void); /* 1 when both keys are installed, -1 on failure */
/* Reserve this best-effort QoS TID for station-encrypted data. Firmware
 * encryption uses TID 0, which has a separate CCMP nonce domain. */
#define KWIFI_RSN_DATA_TID 3u
uint32_t kwifi_rsn_seal_data(uint8_t *out, uint32_t cap, const uint8_t ap[6],
                             const uint8_t *eth, uint32_t len);
