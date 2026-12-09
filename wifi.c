/*******************************************************************************
 * wifi.c - Wi-Fi station (wifi.h): scan, join, WPA2-PSK keys, Ethernet over 802.11
 *
 * Frames sent: authentication (Open System), association request (11b/g
 * rates, RSN element: CCMP pairwise, PSK), EAPOL-Key messages 2 and 4 of the
 * 4-way handshake and message 2 of the group key handshake, deauthentication,
 * and data frames to the AP (ToDS, LLC/SNAP, CCMP). EAPOL replies are sent
 * protected exactly when the request came protected. Keys are only reset
 * when they change, so a repeated message 3 cannot rewind the packet numbers.
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "wifi.h"

#define SCAN_DWELL_MS       150u
#define MGMT_TIMEOUT_MS     250u        /* wait for an authentication or association answer */
#define MGMT_TRIES          4u
#define KEYS_TIMEOUT_MS     5000u       /* association to the end of the 4-way handshake */
#define BEACON_LOSS_MS      10000u
#define RETRY_MS            4000u       /* pause before the next attempt */

static const char usb_error[] = "USB error";
#define LINK_GAIN           0x32u       /* OFDM AGC gain while linked */

#ifndef STA_RSN_CAPS
#define STA_RSN_CAPS        0x0000u     /* RSN capabilities sent: no management frame protection */
#endif

/* Frame control, first byte (type and subtype) */
#define FC_ASSOC_REQ        0x00u
#define FC_ASSOC_RESP       0x10u
#define FC_REASSOC_RESP     0x30u
#define FC_BEACON           0x80u
#define FC_DISASSOC         0xa0u
#define FC_AUTH             0xb0u
#define FC_DEAUTH           0xc0u
#define FC_DATA             0x08u
#define FC_QOS              0x80u       /* data subtype bit: QoS control field */
#define FC_NODATA           0x40u       /* data subtype bit: null frames */
/* second byte */
#define FC1_TODS            0x01u
#define FC1_FROMDS          0x02u
#define FC1_PROTECTED       0x40u

#define CAP_ESS             0x0001u
#define CAP_PRIVACY         0x0010u
#define CAP_SHORT_PREAMBLE  0x0020u
#define CAP_SHORT_SLOT      0x0400u

#define CIPHER_TKIP         2u
#define CIPHER_CCMP         4u

/* EAPOL-Key: key information bits and field offsets from the version byte */
#define KI_VERSION          0x0007u     /* 2: HMAC-SHA1 MIC, AES key wrap */
#define KI_PAIRWISE         0x0008u
#define KI_INSTALL          0x0040u
#define KI_ACK              0x0080u
#define KI_MIC              0x0100u
#define KI_SECURE           0x0200u
#define KI_ENCRYPTED        0x1000u
#define EK_INFO             5u
#define EK_REPLAY           9u
#define EK_NONCE            17u
#define EK_RSC              65u
#define EK_MIC              81u
#define EK_DATA_LEN         97u
#define EK_DATA             99u
#define EK_KEYDATA_MAX      256u

#define ETH_EAPOL           0x888eu
#define MTU                 1500u

static const uint8_t llc_snap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };

static struct
{
    STA_STATE       state;
    const RTW_INFO *info;
    uint8_t   mac[6];
    uint8_t   ssid[WIFI_SSID_MAX], ssid_len;
    uint8_t   pmk[32];
    WIFI_NET  bss;
    uint8_t   rsn_ie[22];
    uint32_t  t_state, t_tx, t_beacon;
    uint8_t   tries, m2_sent;
    char      status[40];
    uint8_t   anonce[32], snonce[32];
    uint8_t   tptk[48], ptk[48];        /* KCK, KEK, TK */
    uint8_t   ptk_set;
    uint8_t   replay[8], replay_set;
    uint8_t   gtk[32], gtk_idx, gtk_set;
    uint64_t  tx_pn, rx_pn, rx_gpn;
    STA_STATS stats;
} s;

static uint8_t pool[20];                /* entropy for the nonce: frame bytes and timer values */
static void  (*eth_input)(uint8_t *frame, uint16_t len);
static uint8_t txf[24 + 8 + 8 + MTU + 8];
static uint8_t eap[EK_DATA + 32];

#ifdef STA_TEST_NONCE
void STA_TEST_NONCE(uint8_t nonce[32]);   /* host tests: a known nonce */
#endif

/* ------------------------------------------------------------------ helpers */

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint64_t le48(const uint8_t *p)
{
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) | ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
           ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40);
}

/* Packet number of a CCMP header: PN0 PN1 - key PN2 PN3 PN4 PN5 */
static uint64_t ccmp_pn(const uint8_t *h)
{
    return (uint64_t)h[0] | ((uint64_t)h[1] << 8) | ((uint64_t)h[4] << 16) | ((uint64_t)h[5] << 24) |
           ((uint64_t)h[6] << 32) | ((uint64_t)h[7] << 40);
}

/* Sequence counter of a TKIP header: TSC1 seed TSC0 key TSC2 TSC3 TSC4 TSC5 */
static uint64_t tkip_tsc(const uint8_t *h)
{
    return (uint64_t)h[2] | ((uint64_t)h[0] << 8) | ((uint64_t)h[4] << 16) | ((uint64_t)h[5] << 24) |
           ((uint64_t)h[6] << 32) | ((uint64_t)h[7] << 40);
}

static void stir(const uint8_t *p, uint16_t n)
{
    SHA1_CTX c;
    uint32_t t = Delay_GetTicks();
    uint8_t  tb[4] = { (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)(t >> 16), (uint8_t)(t >> 24) };

    Sha1_Init(&c);
    Sha1_Update(&c, pool, 20);
    Sha1_Update(&c, tb, 4);
    Sha1_Update(&c, p, n);
    Sha1_Final(&c, pool);
}

static void new_nonce(uint8_t nonce[32])
{
#ifdef STA_TEST_NONCE
    STA_TEST_NONCE(nonce);
#else
    uint8_t  d[10];
    uint32_t t = Delay_GetTicks();

    memcpy(d, s.mac, 6);
    d[6] = (uint8_t)t; d[7] = (uint8_t)(t >> 8); d[8] = (uint8_t)(t >> 16); d[9] = (uint8_t)(t >> 24);
    Wpa_Prf(pool, 20, "Init Counter", d, 10, nonce, 32);
    stir(nonce, 4);
#endif
}

static void set_state(STA_STATE st, const char *text)
{
    s.state = st;
    s.t_state = Delay_GetMs();
    strncpy(s.status, text, sizeof s.status - 1u);
}

/* 24-byte header; duration 314 us (an ACK at 1 Mbit/s), sequence number from the hardware */
static void header(uint8_t *f, uint8_t fc0, uint8_t fc1, const uint8_t *a1, const uint8_t *a3)
{
    f[0] = fc0;
    f[1] = fc1;
    f[2] = 0x3a;
    f[3] = 0x01;
    memcpy(&f[4], a1, 6);
    memcpy(&f[10], s.mac, 6);
    memcpy(&f[16], a3, 6);
    f[22] = f[23] = 0;
}

static void tx_mgmt(const uint8_t *f, uint16_t len)
{
    s.t_tx = Delay_GetMs();
    s.tries++;
    if (!RTW_Tx(f, len))
        s.stats.tx_errors++;
}

/* Data frame to the AP: LLC/SNAP + type + body, CCMP when protect */
static uint8_t tx_data(const uint8_t *da, uint16_t type, const uint8_t *body, uint16_t len, uint8_t protect)
{
    uint8_t *p = &txf[24];
    uint64_t pn;

    if (len > MTU)
        return 0;
    header(txf, FC_DATA, (uint8_t)(FC1_TODS | (protect ? FC1_PROTECTED : 0u)), s.bss.bssid, da);
    if (protect)
    {
        pn = ++s.tx_pn;
        p[0] = (uint8_t)pn;
        p[1] = (uint8_t)(pn >> 8);
        p[2] = 0;
        p[3] = 0x20;                            /* extended IV, key 0 */
        p[4] = (uint8_t)(pn >> 16);
        p[5] = (uint8_t)(pn >> 24);
        p[6] = (uint8_t)(pn >> 32);
        p[7] = (uint8_t)(pn >> 40);
        p += 8;
    }
    memcpy(p, llc_snap, 6);
    put_be16(&p[6], type);
    memcpy(&p[8], body, len);
    if (protect)
        Ccmp_Encrypt(&s.ptk[32], txf, 24, s.tx_pn, p, (uint16_t)(len + 8u));
    return RTW_Tx(txf, (uint16_t)(p - txf + 8 + len + (protect ? 8 : 0)));
}

static void send_deauth(uint16_t reason)
{
    uint8_t f[26];

    header(f, FC_DEAUTH, 0, s.bss.bssid, s.bss.bssid);
    f[24] = (uint8_t)reason;
    f[25] = (uint8_t)(reason >> 8);
    (void)RTW_Tx(f, sizeof f);
}

/* To STA_WAIT: a deauthentication first if the AP may think we are there */
static void give_up(const char *why, uint8_t deauth)
{
    if (deauth)
        send_deauth(3);                         /* leaving */
    (void)RTW_ClearLink();
    s.ptk_set = s.gtk_set = 0;
    set_state(STA_WAIT, why);
}

/* ------------------------------------------------------------------ joining */

static void start_scan(void)
{
    s.ptk_set = s.gtk_set = 0;
    (void)RTW_ClearLink();
    if (Wifi_ScanBegin(1, 13, SCAN_DWELL_MS))
        set_state(STA_SCAN, "scanning");
    else
        set_state(STA_WAIT, usb_error);
}

static void send_auth(void)
{
    uint8_t f[30];

    header(f, FC_AUTH, 0, s.bss.bssid, s.bss.bssid);
    memset(&f[24], 0, 6);
    f[26] = 1;                                  /* Open System, sequence 1 */
    tx_mgmt(f, sizeof f);
}

/* Capability, listen interval, SSID, our 12 rates (basic as the AP marks
 * them), RSN element */
static void send_assoc(void)
{
    uint8_t  f[28 + 2 + WIFI_SSID_MAX + 16 + 22], n, i;
    uint16_t cap = (uint16_t)(CAP_ESS | CAP_PRIVACY | (s.bss.capinfo & (CAP_SHORT_PREAMBLE | CAP_SHORT_SLOT)));

    header(f, FC_ASSOC_REQ, 0, s.bss.bssid, s.bss.bssid);
    f[24] = (uint8_t)cap;
    f[25] = (uint8_t)(cap >> 8);
    f[26] = 10;                                 /* listen interval */
    f[27] = 0;
    n = 28;
    f[n++] = 0;
    f[n++] = s.ssid_len;
    memcpy(&f[n], s.ssid, s.ssid_len);
    n = (uint8_t)(n + s.ssid_len);
    f[n++] = 1;
    f[n++] = 8;
    for (i = 0; i < 12u; i++)
    {
        if (i == 8u)
        {
            f[n++] = 50;                        /* extended supported rates */
            f[n++] = 4;
        }
        f[n++] = (uint8_t)(Wifi_RateOctet[i] | (((s.bss.basic >> i) & 1u) ? 0x80u : 0u));
    }
    memcpy(&f[n], s.rsn_ie, sizeof s.rsn_ie);
    tx_mgmt(f, (uint16_t)(n + sizeof s.rsn_ie));
}

/* RSN element: the AP's group cipher, CCMP pairwise, PSK */
static void make_rsn_ie(void)
{
    static const uint8_t t[22] = { 48, 20, 1, 0, 0x00, 0x0f, 0xac, CIPHER_CCMP, 1, 0, 0x00, 0x0f, 0xac, CIPHER_CCMP,
                                   1, 0, 0x00, 0x0f, 0xac, 2, 0, 0 };

    memcpy(s.rsn_ie, t, sizeof t);
    s.rsn_ie[7] = s.bss.rsn_group;
    s.rsn_ie[20] = (uint8_t)STA_RSN_CAPS;
    s.rsn_ie[21] = (uint8_t)(STA_RSN_CAPS >> 8);
}

/* Unicast data rate from the signal, at most 12 Mbit/s (QPSK: no IQ
 * calibration is done); hardware fallback does the rest */
static uint8_t data_rate(void)
{
    if (!(s.bss.rates & 0x0ff0u))               /* 11b network */
        return (s.bss.rssi >= -75) ? RTW_RATE_CCK11 : RTW_RATE_CCK1;
    return (s.bss.rssi >= -70) ? RTW_RATE_OFDM12 : (s.bss.rssi >= -80) ? RTW_RATE_OFDM6 : RTW_RATE_CCK1;
}

static void start_auth(const WIFI_NET *n)
{
    s.bss = *n;
    make_rsn_ie();
    if (!RTW_SetChannel(n->channel) || !RTW_SetTxPower(s.info, n->channel))
    {
        set_state(STA_WAIT, usb_error);
        return;
    }
    RTW_SetGain(LINK_GAIN);
    RTW_RxData(1);                              /* key message 1 may follow the association answer at once */
    RTW_TxRate(data_rate());
    s.tries = 0;
    s.ptk_set = s.gtk_set = s.replay_set = s.m2_sent = 0;
    s.t_beacon = Delay_GetMs();
    set_state(STA_AUTH, "authenticating");
    send_auth();
}

/* The strongest network with our SSID; it must offer PSK and CCMP */
static void scan_done(void)
{
    const WIFI_NET *n = 0, *w;
    uint8_t i;

    for (i = 0; i < Wifi_Count() && !n; i++)
    {
        w = Wifi_Get(i);
        stir(w->bssid, 8);                      /* BSSID, SSID start and RSSI timing */
        if (w->ssid_len == s.ssid_len && !memcmp(w->ssid, s.ssid, s.ssid_len))
            n = w;
    }
    if (!n)
        give_up("network not found", 0);
    else if (n->security != WIFI_SEC_WPA2 && n->security != WIFI_SEC_WPA2_WPA3)
        give_up("not a WPA2-PSK network", 0);
    else if (!n->rsn_ccmp || (n->rsn_group != CIPHER_CCMP && n->rsn_group != CIPHER_TKIP))
        give_up("no AES (CCMP) in the network", 0);
    else
        start_auth(n);
}

/* ------------------------------------------------------------------ EAPOL keys */

static void eapol_mic(const uint8_t *kck, const uint8_t *e, uint16_t len, uint8_t mic[20])
{
    const uint8_t *part[1] = { e };
    uint32_t plen[1] = { len };

    Hmac_Sha1(kck, 16, 1, part, plen, mic);
}

static uint8_t mic_ok(const uint8_t *kck, uint8_t *e, uint16_t len)
{
    uint8_t got[16], want[20];

    memcpy(got, &e[EK_MIC], 16);
    memset(&e[EK_MIC], 0, 16);
    eapol_mic(kck, e, len, want);
    memcpy(&e[EK_MIC], got, 16);
    return !memcmp(got, want, 16);
}

/* EAPOL-Key frame (version 1, RSN descriptor) with its MIC, to the AP */
static void eapol_send(uint16_t info, const uint8_t *replay, const uint8_t *nonce, const uint8_t *kd,
                       uint8_t kdlen, const uint8_t *kck, uint8_t protect)
{
    uint16_t len = (uint16_t)(EK_DATA + kdlen);
    uint8_t  mic[20];

    memset(eap, 0, len);
    eap[0] = 1;
    eap[1] = 3;                                 /* EAPOL-Key */
    put_be16(&eap[2], (uint16_t)(len - 4u));
    eap[4] = 2;                                 /* RSN */
    put_be16(&eap[EK_INFO], info);
    memcpy(&eap[EK_REPLAY], replay, 8);
    if (nonce)
        memcpy(&eap[EK_NONCE], nonce, 32);
    put_be16(&eap[EK_DATA_LEN], kdlen);
    memcpy(&eap[EK_DATA], kd, kdlen);
    eapol_mic(kck, eap, len, mic);
    memcpy(&eap[EK_MIC], mic, 16);
    if (!tx_data(s.bss.bssid, ETH_EAPOL, eap, len, protect))
        s.stats.tx_errors++;
}

/* PTK = PRF-384(PMK, "Pairwise key expansion", min/max addresses, min/max nonces) */
static void derive_ptk(void)
{
    uint8_t d[76], lo;

    lo = (uint8_t)(memcmp(s.bss.bssid, s.mac, 6) < 0);
    memcpy(&d[0], lo ? s.bss.bssid : s.mac, 6);
    memcpy(&d[6], lo ? s.mac : s.bss.bssid, 6);
    lo = (uint8_t)(memcmp(s.anonce, s.snonce, 32) < 0);
    memcpy(&d[12], lo ? s.anonce : s.snonce, 32);
    memcpy(&d[44], lo ? s.snonce : s.anonce, 32);
    Wpa_Prf(s.pmk, 32, "Pairwise key expansion", d, sizeof d, s.tptk, sizeof s.tptk);
}

/* GTK KDE: dd len 00-0F-AC-01, key ID, reserved, key. Installed with the RSC
 * as the last packet number seen, unless it is the key already in use. */
static void take_gtk(const uint8_t *kd, uint16_t n, const uint8_t *rsc)
{
    uint16_t i;
    uint8_t  len, glen;

    for (i = 0; i + 2u <= n; i = (uint16_t)(i + 2u + len))
    {
        len = kd[i + 1];
        if ((kd[i] == 0xddu && len == 0u) || i + 2u + len > n)
            break;                              /* padding, or cut short */
        if (kd[i] != 0xddu || len < 6u + 16u || memcmp(&kd[i + 2], "\x00\x0f\xac\x01", 4))
            continue;
        glen = (uint8_t)(len - 6u);
        if (glen > sizeof s.gtk)
            glen = sizeof s.gtk;
        if (!s.gtk_set || s.gtk_idx != (kd[i + 6] & 3u) || memcmp(s.gtk, &kd[i + 8], glen))
        {
            memcpy(s.gtk, &kd[i + 8], glen);
            s.gtk_idx = kd[i + 6] & 3u;
            s.rx_gpn = le48(rsc);
            s.gtk_set = 1;
        }
        return;
    }
}

/* Message 1: ANonce in, SNonce and our RSN element out */
static void key_msg1(uint8_t *e, uint8_t prot)
{
    if (s.m2_sent && !memcmp(&e[EK_NONCE], s.anonce, 32))
        s.m2_sent++;                            /* the AP did not take our message 2 */
    memcpy(s.anonce, &e[EK_NONCE], 32);
    derive_ptk();
    eapol_send(KI_PAIRWISE | KI_MIC | 2u, &e[EK_REPLAY], s.snonce, s.rsn_ie, sizeof s.rsn_ie, s.tptk, prot);
    if (!s.m2_sent)
        s.m2_sent = 1;
}

static uint8_t replay_ok(const uint8_t *e)
{
    return !s.replay_set || memcmp(&e[EK_REPLAY], s.replay, 8) > 0;
}

static uint8_t unwrap(const uint8_t *kek, const uint8_t *e, uint16_t info, uint8_t *kd, uint16_t *kdlen)
{
    uint16_t n = be16(&e[EK_DATA_LEN]);

    if (!(info & KI_ENCRYPTED) || n < 24u || n > EK_KEYDATA_MAX || !Aes_Unwrap(kek, &e[EK_DATA], n, kd))
        return 0;
    *kdlen = (uint16_t)(n - 8u);
    return 1;
}

/* Message 3: GTK in, message 4 out, then the PTK goes in use */
static void key_msg3(uint8_t *e, uint16_t len, uint16_t info, uint8_t prot)
{
    uint8_t  kd[EK_KEYDATA_MAX];
    uint16_t kdlen;

    if (!s.m2_sent || memcmp(&e[EK_NONCE], s.anonce, 32) || !mic_ok(s.tptk, e, len) || !replay_ok(e) ||
        !unwrap(&s.tptk[16], e, info, kd, &kdlen))
        return;
    memcpy(s.replay, &e[EK_REPLAY], 8);
    s.replay_set = 1;
    take_gtk(kd, kdlen, &e[EK_RSC]);
    eapol_send(KI_PAIRWISE | KI_MIC | KI_SECURE | 2u, &e[EK_REPLAY], 0, 0, 0, s.tptk, prot);

    if (!s.ptk_set || memcmp(&s.ptk[32], &s.tptk[32], 16))
    {
        s.tx_pn = s.rx_pn = 0;
        s.ptk_set = 1;
    }
    memcpy(s.ptk, s.tptk, sizeof s.ptk);
    if (s.state == STA_KEYS)
    {
        s.stats.joins++;
        s.t_beacon = Delay_GetMs();
        set_state(STA_UP, "connected");
    }
}

/* Group key message 1: new GTK in, message 2 out */
static void group_msg1(uint8_t *e, uint16_t len, uint16_t info, uint8_t prot)
{
    uint8_t  kd[EK_KEYDATA_MAX];
    uint16_t kdlen;

    if (!s.ptk_set || !mic_ok(s.ptk, e, len) || !replay_ok(e) || !unwrap(&s.ptk[16], e, info, kd, &kdlen))
        return;
    memcpy(s.replay, &e[EK_REPLAY], 8);
    take_gtk(kd, kdlen, &e[EK_RSC]);
    eapol_send(KI_MIC | KI_SECURE | 2u, &e[EK_REPLAY], 0, 0, 0, s.ptk, prot);
}

static void eapol(uint8_t *e, uint16_t len, uint8_t prot)
{
    uint16_t info, n;

    if (s.state < STA_KEYS || len < EK_DATA || e[1] != 3u || e[4] != 2u)
        return;                                 /* EAPOL-Key, RSN descriptor */
    n = (uint16_t)(be16(&e[2]) + 4u);
    info = be16(&e[EK_INFO]);
    if (n < EK_DATA || n > len || (info & KI_VERSION) != 2u || EK_DATA + be16(&e[EK_DATA_LEN]) > n)
        return;
    if (info & KI_PAIRWISE)
    {
        if ((info & (KI_ACK | KI_MIC)) == KI_ACK)
            key_msg1(e, prot);
        else if ((info & (KI_ACK | KI_MIC | KI_INSTALL)) == (KI_ACK | KI_MIC | KI_INSTALL))
            key_msg3(e, n, info, prot);
    }
    else if ((info & (KI_ACK | KI_MIC)) == (KI_ACK | KI_MIC))
        group_msg1(e, n, info, prot);
}

/* ------------------------------------------------------------------ receiving */

static void rx_mgmt(const uint8_t *p, uint16_t len, int8_t rssi)
{
    uint16_t code;
    char     t[40];

    if (s.state < STA_AUTH || s.state > STA_UP || len < 24u || memcmp(&p[16], s.bss.bssid, 6))
        return;
    switch (p[0])
    {
    case FC_BEACON:
        s.t_beacon = Delay_GetMs();
        s.bss.rssi = rssi;
        return;

    case FC_AUTH:                               /* Open System, sequence 2 */
        if (s.state != STA_AUTH || len < 30u || memcmp(&p[4], s.mac, 6) || le16(&p[24]) != 0u ||
            le16(&p[26]) != 2u)
            return;
        if ((code = le16(&p[28])) != 0u)
        {
            snprintf(t, sizeof t, "auth refused (status %u)", (unsigned)code);
            give_up(t, 0);
            return;
        }
        s.tries = 0;
        set_state(STA_ASSOC, "associating");
        send_assoc();
        return;

    case FC_ASSOC_RESP:
    case FC_REASSOC_RESP:
        if (s.state != STA_ASSOC || len < 30u || memcmp(&p[4], s.mac, 6))
            return;
        if ((code = le16(&p[26])) != 0u)
        {
            snprintf(t, sizeof t, "assoc refused (status %u)", (unsigned)code);
            give_up(t, 0);
            return;
        }
        if (!RTW_SetLink(s.bss.bssid, s.bss.beacon_int, s.bss.basic ? s.bss.basic : s.bss.rates, s.bss.max_basic,
                         s.bss.capinfo))
        {
            give_up(usb_error, 1);
            return;
        }
        new_nonce(s.snonce);
        set_state(STA_KEYS, "4-way handshake");
        return;

    case FC_DEAUTH:
    case FC_DISASSOC:
        if (len < 26u || (memcmp(&p[4], s.mac, 6) && !(p[4] & 1u)))
            return;
        code = le16(&p[24]);
        if (s.state == STA_KEYS && s.m2_sent)
            snprintf(t, sizeof t, "wrong password? (reason %u)", (unsigned)code);
        else
            snprintf(t, sizeof t, "%s by AP (reason %u)", (p[0] == FC_DEAUTH) ? "deauth" : "disassoc", (unsigned)code);
        give_up(t, 0);
        return;

    default:
        return;
    }
}

/* Group frame body (after the security header) decrypted in place; len
 * includes the MIC (and the TKIP ICV) */
static uint8_t group_decrypt(const uint8_t *p, uint8_t hl, const uint8_t *iv, uint8_t *body, uint16_t len)
{
    uint64_t pn;

    if (!s.gtk_set || (iv[3] >> 6) != s.gtk_idx)
        return 0;
    pn = (s.bss.rsn_group == CIPHER_TKIP) ? tkip_tsc(iv) : ccmp_pn(iv);
    if (pn <= s.rx_gpn)
    {
        s.stats.replays++;
        return 0;
    }
    if ((s.bss.rsn_group == CIPHER_TKIP) ? !Tkip_Decrypt(s.gtk, p, hl, pn, body, len) :
                                           !Ccmp_Decrypt(s.gtk, p, hl, pn, body, (uint16_t)(len - 8u)))
    {
        s.stats.mic_errors++;
        return 0;
    }
    s.rx_gpn = pn;
    s.stats.rx_group++;
    return 1;
}

static void rx_data(uint8_t *p, uint16_t len)
{
    uint8_t  hl = (p[0] & FC_QOS) ? 26u : 24u, group = p[4] & 1u, prot = (uint8_t)((p[1] & FC1_PROTECTED) != 0u);
    uint8_t *body = p + hl, da[6], sa[6];
    uint16_t blen, type;
    uint64_t pn;

    if (s.state < STA_KEYS || (p[1] & (FC1_TODS | FC1_FROMDS)) != FC1_FROMDS || (p[0] & FC_NODATA) ||
        len < hl + 8u || memcmp(&p[10], s.bss.bssid, 6) || (!group && memcmp(&p[4], s.mac, 6)) ||
        (hl == 26u && (p[24] & 0x80u)))
        return;                                 /* not for us, null frame or A-MSDU */
    blen = (uint16_t)(len - hl);
    if (prot)
    {
        if (blen < 8u + 8u + 12u || !(body[3] & 0x20u))
            return;                             /* no extended IV: not CCMP/TKIP */
        if (group)
        {
            if (!group_decrypt(p, hl, body, body + 8, (uint16_t)(blen - 8u)))
                return;
            blen = (uint16_t)(blen - ((s.bss.rsn_group == CIPHER_TKIP) ? 20u : 16u));
        }
        else
        {
            pn = ccmp_pn(body);
            if (!s.ptk_set || pn <= s.rx_pn)
            {
                s.stats.replays++;
                return;
            }
            if (!Ccmp_Decrypt(&s.ptk[32], p, hl, pn, body + 8, (uint16_t)(blen - 16u)))
            {
                s.stats.mic_errors++;
                return;
            }
            s.rx_pn = pn;
            blen = (uint16_t)(blen - 16u);
        }
        body += 8;
    }
    if (blen < 8u || memcmp(body, llc_snap, 6))
        return;
    type = be16(&body[6]);
    if (type == ETH_EAPOL)
    {
        eapol(body + 8, (uint16_t)(blen - 8u), prot);
        return;
    }
    if (!prot || s.state != STA_UP || !memcmp(&p[16], s.mac, 6) || !eth_input)
        return;                                 /* unprotected, not up, or our own broadcast relayed back */

    memcpy(da, &p[4], 6);                       /* Ethernet header over the LLC/SNAP and security header */
    memcpy(sa, &p[16], 6);
    body -= 6;
    memcpy(body, da, 6);
    memcpy(body + 6, sa, 6);
    s.stats.rx_frames++;
    eth_input(body, (uint16_t)(blen + 6u));
}

static void on_frame(const RTW_FRAME *f)
{
    uint8_t *p = f->data;

    if (f->len < 24u)
        return;
    switch ((p[0] >> 2) & 3u)
    {
    case 0:
        stir(p, (f->len < 64u) ? f->len : 64u);
        rx_mgmt(p, f->len, f->rssi);
        break;
    case 2:
        rx_data(p, f->len);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ API */

void Sta_Join(const RTW_INFO *info, const char *ssid, const char *pass)
{
    size_t n = strlen(ssid), k = strlen(pass);

    memset(&s, 0, sizeof s);
    s.info = info;
    memcpy(s.mac, info->mac, 6);
    s.ssid_len = (uint8_t)((n > WIFI_SSID_MAX) ? WIFI_SSID_MAX : n);
    memcpy(s.ssid, ssid, s.ssid_len);
    stir(info->mac, 6);
    if (k < 8u || k > 63u)
    {
        set_state(STA_IDLE, "password must be 8-63 chars");
        return;
    }
    Wpa_Pmk(pass, s.ssid, s.ssid_len, s.pmk);
    start_scan();
}

void Sta_Poll(void)
{
    uint32_t now = Delay_GetMs();
    int8_t   r;

    switch (s.state)
    {
    case STA_IDLE:
        return;
    case STA_SCAN:
        if ((r = Wifi_ScanStep()) > 0)
            return;
        if (r < 0)
            set_state(STA_WAIT, usb_error);
        else
            scan_done();
        return;
    case STA_WAIT:
        if (now - s.t_state >= RETRY_MS)
            start_scan();
        return;
    case STA_AUTH:
    case STA_ASSOC:
        if (now - s.t_tx >= MGMT_TIMEOUT_MS)
        {
            if (s.tries >= MGMT_TRIES)
            {
                give_up((s.state == STA_AUTH) ? "no answer to auth" : "no answer to assoc", 1);
                return;
            }
            if (s.state == STA_AUTH)
                send_auth();
            else
                send_assoc();
        }
        break;
    case STA_KEYS:
        if (now - s.t_state >= KEYS_TIMEOUT_MS)
        {
            give_up(s.m2_sent > 1u ? "wrong password? (no M3)" : s.m2_sent ? "no M3 from the AP" :
                    "no key handshake from AP", 1);
            return;
        }
        break;
    case STA_UP:
        if (now - s.t_beacon >= BEACON_LOSS_MS)
        {
            give_up("beacons lost", 1);
            return;
        }
        break;
    }
    if (RTW_RxPoll(on_frame) < 0)
        give_up(usb_error, 0);
}

void Sta_Stop(void)
{
    s.ptk_set = s.gtk_set = 0;
    set_state(STA_IDLE, "stopped");
}

uint8_t Sta_UsbFailed(void)
{
    return s.status == usb_error;
}

STA_STATE Sta_State(void)
{
    return s.state;
}

const char *Sta_Status(void)
{
    return s.status;
}

const WIFI_NET *Sta_Network(void)
{
    return &s.bss;
}

const STA_STATS *Sta_Stats(void)
{
    return &s.stats;
}

void Sta_SetInput(void (*input)(uint8_t *frame, uint16_t len))
{
    eth_input = input;
}

uint8_t Sta_Output(const uint8_t *frame, uint16_t len)
{
    if (s.state != STA_UP || len < 14u || len > 14u + MTU)
        return 0;
    if (!tx_data(frame, be16(&frame[12]), &frame[14], (uint16_t)(len - 14u), 1))
    {
        s.stats.tx_errors++;
        return 0;
    }
    s.stats.tx_frames++;
    return 1;
}
