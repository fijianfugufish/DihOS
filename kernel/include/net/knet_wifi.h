#pragma once
#include <stdint.h>

/* The WCN7850 receive ring has one serialized producer. The IP stack owns
 * the consumer under its transport lock. EAPOL uses the supplicant queue. */
/* 1 queued, 0 belongs to another protocol, -1 recognized but dropped. */
int knet_wifi_ingress(const uint8_t *frame, uint32_t length);
uint32_t knet_wifi_epoch(void);
uint32_t knet_wifi_previous_ipv4(const uint8_t mac[6]);
int knet_wifi_dequeue(void *out, uint32_t capacity, uint32_t *bytes, uint32_t epoch);
uint32_t knet_wifi_pending(void);
uint32_t knet_wifi_received_count(void);
void knet_wifi_discard(void);
