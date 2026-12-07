/* Native ARM station supplicant. All entry points share the connection lock.
 * The IP stack can use the link only after both firmware key confirmations. */
enum kwifi_native_phase { NATIVE_WAIT_ID, NATIVE_TLS, NATIVE_RSN, NATIVE_UP, NATIVE_FAILED };
static struct {
    enum kwifi_native_phase phase;
    kwifi_inner_state inner;
    uint64_t last_start_ms, last_poll_ms, last_progress_ms;
    uint8_t have_response, response_id, associated, start_attempted, inner_error;
    uint8_t authenticator[6], have_authenticator;
    uint8_t rx[2048], response[1010], tx[1514];
} native;

static void kwifi_native_clear(void *ptr, size_t len)
{
    volatile uint8_t *p = ptr;
    while (len--) *p++ = 0;
}

static void kwifi_native_reset(void)
{
    if (g_kwifi_connect.enterprise && g_kwifi_connect.control_port_authorized)
        (void)pci_kernel_wifi_set_peer_authorize(0);
    kwifi_peap_tls_end();
    kwifi_rsn_end();
    kwifi_native_clear(&native, sizeof(native));
    g_kwifi_connect.connected = 0;
    g_kwifi_connect.control_port_authorized = 0;
    g_kwifi_connect.eapol_start_attempts = 0;
    g_kwifi_connect.eap_identity_sent = 0;
}

static void kwifi_native_status(const char *msg)
{
    if (!kwifi_str_eq(msg, g_kwifi_connect.status)) {
        kwifi_set_status(msg);
        terminal_print_inline("[K:WIFI] ");
        terminal_print(msg);
        terminal_flush_log();
    }
}

static void kwifi_native_fail(const char *msg)
{
    kwifi_native_reset();
    native.phase = NATIVE_FAILED;
    g_kwifi_connect.terminal_failure = 1;
    kwifi_set_eap_phase(8, "failed");
    kwifi_native_status(msg);
}

/* The first line binds the trust anchors to the exact SSID. A malformed
 * or unrelated file cannot silently widen trust to the system CA bundle. */
static size_t kwifi_profile_pins(uint8_t *buf, size_t len, const char *ssid, uint8_t pins[8][20])
{
    size_t count = 0, line = 0, pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && buf[pos] != '\n') ++pos;
        size_t end = pos;
        if (pos < len) ++pos;
        if (end > start && buf[end - 1] == '\r') --end;
        size_t n = end - start;
        if (!line++) {
            if (n != 5 + strlen(ssid) || memcmp(buf+start, "ssid=", 5) ||
                memcmp(buf+start+5, ssid, n-5)) return 0;
            continue;
        }
        if (n != 50 || count == 8 || memcmp(buf+start, "root_sha1=", 10)) return 0;
        for (size_t i = 0; i < 20; ++i) {
            uint8_t hi, lo;
            size_t at = start + 10 + i * 2;
            if (!kwifi_hex_nibble((char)buf[at], &hi) ||
                !kwifi_hex_nibble((char)buf[at+1], &lo)) return 0;
            pins[count][i] = (uint8_t)((hi << 4) | lo);
        }
        ++count;
    }
    return count;
}

/* 1 = read, 0 = absent, -1 = present but unreadable or oversized. */
static int kwifi_profile_read(const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    KFile file;
    uint32_t got = 0;
    *len = 0;
    if (kfile_open(&file, path, KFILE_READ)) return 0;
    uint64_t size = kfile_size(&file);
    int ok = size && size < cap && !kfile_read(&file, buf, (uint32_t)size, &got) && got == size;
    kfile_close(&file);
    if (!ok) return -1;
    buf[got] = 0;
    *len = got;
    return 1;
}

static int kwifi_native_begin_tls(void)
{
    static uint8_t ca[32769];
    uint8_t profile[512], pins[8][20];
    size_t len;
    if (kwifi_profile_read("0:/OS/System/WiFi/enterprise.conf", profile, sizeof(profile), &len) != 1)
        return 0;
    size_t count = kwifi_profile_pins(profile, len, g_kwifi_connect.ssid, pins);
    if (!count) return 0;
    int have_ca = kwifi_profile_read("0:/OS/System/WiFi/enterprise-ca.pem", ca, sizeof(ca), &len);
    if (have_ca < 0) return 0;
    if (have_ca && ca[0] != 0x30) ++len; /* PEM reader includes the terminator. */
    int rc = kwifi_peap_tls_begin_pinned(pins, count, have_ca ? ca : NULL, len);
    if (!rc && kwifi_str_eq(g_kwifi_connect.ssid, "QENET")) {
        uint8_t fingerprint[33];
        if (kwifi_profile_read("0:/OS/System/WiFi/QENET-legacy.sha256", fingerprint,
                               sizeof(fingerprint), &len) == 1 && len == 32) {
            terminal_print("[K:WIFI] Warning: SHA-1 signatures are weak. QENET allows SHA-1 only for the saved server fingerprint.");
            terminal_flush_log();
            kwifi_peap_allow_sha1_leaf(fingerprint);
        }
    }
    return rc ? rc : 1;
}

static int kwifi_native_inner(const uint8_t *req, size_t n, uint8_t *out, size_t cap, size_t *written)
{
    int rc = kwifi_inner_request(&native.inner, g_kwifi_connect.username, g_kwifi_connect.password,
                                 req, n, out, cap, written);
    if (rc) native.inner_error = 1;
    return rc;
}

static void kwifi_save_public_cert(const char *path, const uint8_t *der, size_t size)
{
    KFile file;
    if (!der || !size || kfile_open(&file,path,KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC)) return;
    uint32_t written = 0;
    int ok = !kfile_write(&file,der,(uint32_t)size,&written) && written == size;
    kfile_close(&file);
    if (!ok) { (void)kfile_unlink(path); return; }
    terminal_print_inline("[K:WIFI] Saved public PEAP certificate to ");
    terminal_print(path);
}

static void kwifi_native_tls_error(int rc)
{
    uint32_t flags;
    const char *verification = kwifi_peap_verify_failure(&flags);
    terminal_print("[K:WIFI] PEAP error magnitude=");
    terminal_print_inline_hex64(rc < 0 ? (uint32_t)-(int64_t)rc : (uint32_t)rc);
    if (native.inner_error)
        kwifi_native_fail("Protected MSCHAPv2 authentication or result verification failed");
    else if (rc == KWIFI_PEAP_ERR_ANCHOR_MISSING) {
        size_t size;
        const uint8_t *der = kwifi_peap_issuer_hint(&size);
        kwifi_save_public_cert("0:/OS/System/WiFi/peer-issuer-hint.cer",der,size);
        kwifi_native_fail("PEAP needs a matching QENET root certificate in enterprise-ca.pem");
    }
    else if (rc == KWIFI_PEAP_ERR_CLOCK)
        kwifi_native_fail("PEAP cannot validate certificate dates without a UTC clock");
    else if (!rc)
        kwifi_native_fail("Missing or invalid WiFi trust profile for this SSID");
    else if (verification) {
        uint64_t utc = 0;
        size_t size;
        const uint8_t *der = kwifi_peap_rejected_server(&size);
        kwifi_save_public_cert("0:/OS/System/WiFi/peer-server.cer",der,size);
        terminal_print_inline("[K:WIFI] Certificate verification flags=");
        terminal_print_inline_hex64(flags);
        if (!dihos_time_utc(&utc)) {
            terminal_print_inline(" UTC epoch=");
            terminal_print_inline_hex64(utc);
        }
        terminal_print_inline("\n");
        kwifi_native_fail(verification);
    }
    else
        kwifi_native_fail("PEAP TLS verification or protocol exchange failed");
}

static int kwifi_native_reply(uint8_t id, uint8_t type, const void *method, size_t len)
{
    uint8_t *f = native.tx;
    if (len > sizeof(native.tx)-23 || !native.have_authenticator ||
        !pci_kernel_wifi_get_local_mac(f+6)) return 0;
    memcpy(f, native.authenticator, 6);
    kwifi_write_be16(f+12, 0x888e);
    f[14] = 1;
    f[15] = 0;
    kwifi_write_be16(f+16, (uint16_t)(5 + len));
    f[18] = 2;
    f[19] = id;
    kwifi_write_be16(f+20, (uint16_t)(5 + len));
    f[22] = type;
    memcpy(f+23, method, len);
    size_t total = 23 + len;
    if (total < 60) {
        memset(f+total, 0, 60-total);
        total = 60;
    }
    if (!pci_kernel_wifi_tx_l2_frame(f, (uint32_t)total)) return 0;
    native.have_response = 1;
    native.response_id = id;
    return 1;
}

static int kwifi_native_destination(const uint8_t *addr, const uint8_t local[6])
{
    static const uint8_t pae[6] = {1,0x80,0xc2,0,0,3};
    return !memcmp(addr,local,6) || !memcmp(addr,pae,6);
}

static const uint8_t *kwifi_native_eapol(const uint8_t *f, size_t n, uint32_t kind,
                                          size_t *size, const uint8_t **source)
{
    static const uint8_t snap[8] = {0xaa,0xaa,3,0,0,0,0x88,0x8e};
    static const uint8_t zero[6];
    int from_ap = (kind & PCI_KERNEL_WIFI_RX_FROM_BSSID) != 0;
    kind &= ~PCI_KERNEL_WIFI_RX_FROM_BSSID;
    uint8_t ap[6], local[6];
    size_t offset;
    if ((kind & ~3u) != 0x80000000u || !pci_kernel_wifi_get_bssid(ap) ||
        !pci_kernel_wifi_get_local_mac(local)) return NULL;
    if (kind & 2u) {
        if (n < 14 || !kwifi_native_destination(f,local)) return NULL;
        *source = f+6;
        offset = 14;
        if ((kind & 3u) == 3) {
            size_t body = kwifi_read_be16(f+12);
            if (body > 1500 || body > n-14 || body < 8 || memcmp(f+14,snap,8)) return NULL;
            n = 14 + body;
            offset += 8;
        } else if (kwifi_read_be16(f+12) != 0x888e) return NULL;
    } else {
        if (n < 24 || (f[0] & 0x4f) != 8 || (f[1] & 7) != 2 || (f[22] & 15) ||
            !kwifi_native_destination(f+4,local) || memcmp(f+10,ap,6)) return NULL;
        offset = 24;
        if (f[0] & 0x80) {
            offset += 2;
            if (f[1] & 0x80) offset += 4;
        }
        if (n < offset + 8 || memcmp(f+offset,snap,8)) return NULL;
        from_ap = 1; /* address 2 above is the over-the-air transmitter */
        *source = f+16;
        offset += 8;
    }
    if (n < offset + 4 || f[offset] < 1 || f[offset] > 3) return NULL;
    if (((*source)[0] & 1u) || !memcmp(*source,zero,6) || !memcmp(*source,local,6)) return NULL;
    /* A distribution-system authenticator can source EAP through the BSS.
     * WPA2 EAPOL-Key packets must still originate at the key holder (AP). */
    if (memcmp(*source,ap,6) && (!from_ap || f[offset+1] != KWIFI_EAPOL_TYPE_EAP_PACKET))
        return NULL;
    *size = 4u + kwifi_read_be16(f+offset+2);
    return *size <= n-offset ? f+offset : NULL;
}

static void kwifi_native_eap(const uint8_t *eap, size_t n, const uint8_t source[6])
{
    if (n < 4 || kwifi_read_be16(eap+2) != n || native.phase >= NATIVE_RSN) return;
    if (native.have_authenticator && memcmp(native.authenticator,source,6)) return;
    uint8_t id = eap[1];
    if (eap[0] == KWIFI_EAP_CODE_SUCCESS || eap[0] == KWIFI_EAP_CODE_FAILURE) {
        if (n != 4 || !native.have_response || native.response_id != id) return;
        if (eap[0] == KWIFI_EAP_CODE_FAILURE) {
            kwifi_native_fail("QENET authenticator returned EAP Failure");
            return;
        }
        uint8_t msk[64];
        if (native.phase != NATIVE_TLS || !native.inner.proof_ok || !native.inner.result_ok) return;
        int ok = !kwifi_peap_tls_msk(msk) && kwifi_rsn_begin(msk);
        kwifi_native_clear(msk, sizeof(msk));
        if (!ok) {
            kwifi_native_fail("Could not derive WPA2 keys for this access point");
            return;
        }
        kwifi_peap_tls_end();
        kwifi_native_clear(&native.inner,sizeof(native.inner));
        native.phase = NATIVE_RSN;
        kwifi_set_peap_phase(7, "verified");
        kwifi_set_eap_phase(6, "wpa2-four-way");
        kwifi_native_status("PEAP authentication succeeded. Waiting for the WPA2 four-way handshake");
        return;
    }
    if (eap[0] != KWIFI_EAP_CODE_REQUEST || n < 5) return;
    uint8_t type = eap[4];
    if (!native.have_authenticator) {
        if (type == KWIFI_EAP_TYPE_PEAP && (n < 6 || !(eap[5] & KWIFI_PEAP_FLAG_START))) return;
        if (type != KWIFI_EAP_TYPE_IDENTITY && type < 4) return;
        memcpy(native.authenticator,source,6);
        native.have_authenticator = 1;
    }
    if (type == KWIFI_EAP_TYPE_IDENTITY && native.phase == NATIVE_WAIT_ID) {
        if (kwifi_native_reply(id,type,g_kwifi_connect.username,strlen(g_kwifi_connect.username))) {
            g_kwifi_connect.eap_identity_sent = 1;
            kwifi_set_eap_phase(4,"identity-sent");
            kwifi_native_status("EAP Identity sent. Waiting for PEAP");
        }
        return;
    }
    if (type != KWIFI_EAP_TYPE_PEAP) {
        uint8_t preferred = KWIFI_EAP_TYPE_PEAP;
        if (native.phase == NATIVE_WAIT_ID && type >= 4)
            (void)kwifi_native_reply(id,3,&preferred,1);
        return;
    }
    if (n < 6) return;
    if (native.phase == NATIVE_WAIT_ID) {
        if (!(eap[5] & KWIFI_PEAP_FLAG_START)) return;
        int rc = kwifi_native_begin_tls();
        if (rc != 1) { kwifi_native_tls_error(rc); return; }
        native.phase = NATIVE_TLS;
        kwifi_set_eap_phase(5,"peap");
        kwifi_set_peap_phase(5,"tls");
        kwifi_native_status("PEAP started. Validating the authentication server");
    }
    size_t reply_len = 0;
    int rc = kwifi_peap_tls_request(id,eap+5,n-5,native.response,sizeof(native.response),
                                    &reply_len,kwifi_native_inner);
    if (rc) { kwifi_native_tls_error(rc); return; }
    if (kwifi_native_reply(id,type,native.response,reply_len)) {
        if (native.inner.result_ok)
            kwifi_native_status("Protected PEAP result verified. Waiting for outer EAP Success");
        else if (native.inner.challenged) {
            kwifi_set_peap_phase(6,"mschapv2");
            kwifi_native_status("Verified PEAP tunnel. Exchanging protected MSCHAPv2 messages");
        }
    }
}

static int kwifi_native_service(uint32_t rounds, int background)
{
    uint64_t now = dihos_time_monotonic_ms();
    if (!g_kwifi_connect.requested || !g_kwifi_connect.enterprise || g_kwifi_connect.terminal_failure)
        return 0;
    if (background && (!g_kwifi_connect.supplicant_ready || now-native.last_poll_ms < 20))
        return 0;
    native.last_poll_ms = now;
    if (background || pci_kernel_wifi_peer_assoc_done()) pci_kernel_wifi_poll_auth_events();
    else (void)pci_kernel_wifi_poll_events(rounds ? rounds : 2);
    if (!pci_kernel_wifi_peer_assoc_done()) {
        if (native.associated) kwifi_native_fail("Access point association lost");
        else if (!background && kwifi_have_visible_network(g_kwifi_connect.ssid))
            (void)kwifi_try_assoc_kick();
        return 0;
    }
    if (!g_kwifi_connect.supplicant_ready) {
        kwifi_native_status("Associated. Waiting for the enterprise supplicant");
        return 1;
    }
    if (!native.associated) {
        native.associated = 1;
        native.last_progress_ms = now;
        kwifi_set_eap_phase(3,"waiting-identity");
        kwifi_set_peap_phase(3,"waiting-start");
        kwifi_native_status("Associated. Waiting for the authenticator's EAP Identity request");
    }
    /* Process an AP-initiated exchange before transmitting our own Start. */
    for (unsigned i = 0; i < 16 && native.phase != NATIVE_FAILED; ++i) {
        uint32_t len, kind;
        size_t size;
        if (!pci_kernel_wifi_rx_frame_pop(native.rx,sizeof(native.rx),&len,&kind)) break;
        const uint8_t *source;
        const uint8_t *p = kwifi_native_eapol(native.rx,len,kind,&size,&source);
        if (!p) continue;
        if (p[1] == 0) kwifi_native_eap(p+4,size-4,source);
        else if (p[1] == 3 && (native.phase == NATIVE_RSN || native.phase == NATIVE_UP))
            (void)kwifi_rsn_receive(p,size);
        native.last_progress_ms = now;
    }
    if (native.phase == NATIVE_FAILED) return 0;
    if (native.phase == NATIVE_WAIT_ID && !g_kwifi_connect.eap_identity_sent &&
        (!native.start_attempted || now-native.last_start_ms >= 2500) &&
        g_kwifi_connect.eapol_start_attempts < 4) {
        native.start_attempted = 1;
        native.last_start_ms = now;
        (void)kwifi_send_eapol_start();
        pci_kernel_wifi_print_rx_progress();
    }
    if (native.phase == NATIVE_RSN || native.phase == NATIVE_UP) {
        int keyed = kwifi_rsn_poll();
        if (keyed < 0) { kwifi_native_fail("Firmware rejected a negotiated WPA2 key"); return 0; }
        if (keyed && native.phase == NATIVE_RSN && pci_kernel_wifi_set_peer_authorize(1)) {
            native.phase = NATIVE_UP;
            g_kwifi_connect.control_port_authorized = 1;
            g_kwifi_connect.connected = 1;
            kwifi_set_eap_phase(7,"authorized");
            kwifi_native_status("WPA2 keys installed. WiFi authorized for IP traffic");
        }
    }
    if (native.phase != NATIVE_UP && now-native.last_progress_ms > 60000) {
        if (native.phase == NATIVE_WAIT_ID && !g_kwifi_connect.eap_identity_sent)
            kwifi_native_fail("Timed out waiting for an EAP Identity request from the access point");
        else if (native.phase == NATIVE_RSN)
            kwifi_native_fail("Timed out waiting for the WPA2 four-way handshake or key installation");
        else kwifi_native_fail("Timed out waiting for the next EAP request from the authenticator");
        return 0;
    }
    return 1;
}
