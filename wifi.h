/*******************************************************************************
 * wifi.h - the TL-WN722N v2 stick: the USB host (usb_host.c), the RTL8188EU
 * driver and the scan (rtl8188eu.c, firmware in rtl8188eu_fw.c), the station
 * (wifi.c) and its WPA2 cryptography (wpa_crypto.c)
 ******************************************************************************/
#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Bare-metal USB host for one device on the PIC32MZ USBHS port
 *
 * From the music player's USB_MSC_BARE.h: the same high-speed bring-up, reset
 * and EP0 handling, without the mass-storage layer, plus control writes with a
 * data stage. VBUS is powered externally (always on); USBID (RF3) is driven
 * low, so FUSBIDIO must be OFF.
 * ========================================================================== */

#define USBH_MAX_BULK       4u          /* bulk endpoints kept per direction */

#define USBH_SPEED_HS       1u          /* values of the SPEED register fields */
#define USBH_SPEED_FS       2u
#define USBH_SPEED_LS       3u

/* Request types for USBH_ControlIn / USBH_ControlOut */
#define USBH_RT_VENDOR_IN   0xC0u
#define USBH_RT_VENDOR_OUT  0x40u

typedef struct
{
    uint16_t vid;
    uint16_t pid;
    uint16_t bcd_device;
    uint8_t  speed;                     /* USBH_SPEED_* */
    uint8_t  dev_class;
    uint8_t  config_value;
    uint8_t  max_power_2ma;             /* bMaxPower, units of 2 mA */
    uint8_t  if_class;                  /* first interface */
    uint8_t  n_bulk_in;
    uint8_t  n_bulk_out;
    uint8_t  bulk_in[USBH_MAX_BULK];    /* endpoint addresses, in descriptor order */
    uint16_t bulk_in_mps[USBH_MAX_BULK];
    uint8_t  bulk_out[USBH_MAX_BULK];
    uint16_t bulk_out_mps[USBH_MAX_BULK];
} USBH_DEVICE;

/* Progress messages during USBH_Connect (may be NULL) */
void USBH_SetTrace(void (*fn)(const char *msg));

/* Host mode, then wait up to 5 s for a device: reset, enumerate, configure.
 * Returns 1 when the device is configured. */
uint8_t USBH_Connect(USBH_DEVICE *dev);

uint8_t USBH_IsConnected(void);

/* Control transfers on EP0. Return 1 on success. */
uint8_t USBH_ControlIn(uint8_t request_type, uint8_t request, uint16_t value,
                       uint16_t index, uint8_t *data, uint16_t len);
uint8_t USBH_ControlOut(uint8_t request_type, uint8_t request, uint16_t value,
                        uint16_t index, const uint8_t *data, uint16_t len);

/* The last failure: a short message and the registers at that moment */
/* Bulk IN pipe (one at a time), set up after USBH_Connect */
#define USBH_BULK_ERROR     (-1)        /* stall or bus error (USBH_LastError) */
#define USBH_BULK_OVERFLOW  (-2)        /* transfer longer than the buffer: dropped */

uint8_t USBH_BulkInOpen(uint8_t ep_addr, uint16_t mps);

/* Polls the bulk IN pipe without waiting. A transfer ends with a short packet;
 * returns its byte count once complete, 0 while waiting, or a USBH_BULK_ code */
int32_t USBH_BulkInPoll(uint8_t *buf, uint32_t size);

/* Bulk OUT pipes 0 and 1, set up after USBH_Connect. USBH_BulkOut waits
 * until the device has taken the whole transfer (ended by a short or
 * zero-length packet). */
uint8_t USBH_BulkOutOpen(uint8_t pipe, uint8_t ep_addr, uint16_t mps);
uint8_t USBH_BulkOut(uint8_t pipe, const uint8_t *data, uint16_t len);

const char *USBH_LastError(void);
void        USBH_LastRegs(uint32_t *ep0csr, uint32_t *usbcsr0, uint32_t *usbcsr2, uint32_t *usbotg);

/* ============================================================================
 * Realtek RTL8188EU(S) over the USB host (rtl8188eu.c): register access,
 * efuse, power-on, transmit buffers, firmware, LED, radio set-up, receiving
 *
 * Ported from OpenBSD's urtwn/rtwn drivers. Each step returns 1 on success;
 * otherwise RTW_Error() names what failed.
 * ========================================================================== */

#define R88E_ROM_SIZE   512                 /* logical efuse map, bytes */

typedef struct
{
    uint8_t  rom[R88E_ROM_SIZE];    /* logical efuse map */
    uint16_t efuse_used;            /* physical efuse bytes in use */
    uint16_t rom_id;                /* 0x8129 on a good map */
    uint16_t rom_vid, rom_pid;      /* USB IDs stored in the efuse */
    uint8_t  mac[6];
    uint8_t  xtal;
    uint32_t sys_cfg;
    uint16_t fw_version, fw_subversion;
    uint32_t rf_chnlbw;             /* RF register 0x18 read back after the RF init */
    uint8_t  cck_hipwr;             /* CCK high-power flag of the baseband */
} RTW_INFO;

/* A received 802.11 frame, without the FCS. data points into the driver's
 * receive buffer: valid, and writable (in-place decryption), until the next
 * RTW_RxPoll. */
typedef struct
{
    uint8_t *data;
    uint16_t len;
    int8_t   rssi;                  /* dBm */
    uint8_t  rate;                  /* hardware rate: 0..3 CCK, 4..11 OFDM, 12.. MCS */
} RTW_FRAME;

typedef struct
{
    uint32_t transfers;             /* bulk IN transfers */
    uint32_t frames;                /* frames passed on */
    uint32_t bad;                   /* CRC or ICV errors, truncated frames */
    uint32_t dropped;               /* transfers longer than the buffer */
    uint8_t  head[10];              /* first bytes of the first transfer */
} RTW_RX_STATS;

/* 1 if the USB IDs are an RTL8188EU stick this driver knows */
uint8_t RTW_Match(uint16_t vid, uint16_t pid);

uint8_t  RTW_Read8(uint16_t addr);
uint16_t RTW_Read16(uint16_t addr);
uint32_t RTW_Read32(uint16_t addr);
void     RTW_Write8(uint16_t addr, uint8_t val);
void     RTW_Write16(uint16_t addr, uint16_t val);
void     RTW_Write32(uint16_t addr, uint32_t val);

/* The bring-up steps, in this order */
uint8_t RTW_ReadEfuse(RTW_INFO *info);
uint8_t RTW_PowerOn(void);
uint8_t RTW_DmaInit(uint8_t n_bulk_out);
uint8_t RTW_LoadFirmware(RTW_INFO *info, void (*progress)(uint16_t done, uint16_t total));
void    RTW_SetLed(uint8_t on);

/* Radio: MAC, baseband and RF set-up after the firmware, channel 1 */
uint8_t  RTW_RadioInit(RTW_INFO *info);
uint8_t  RTW_SetChannel(uint8_t chan);   /* 1..14, 20 MHz */
uint8_t  RTW_ScanMode(void);             /* beacons of every network, no data frames */
uint32_t RTW_RfRead(uint8_t addr);
void     RTW_RfWrite(uint8_t addr, uint32_t val);

/* Station mode */
uint8_t  RTW_SetTxPower(const RTW_INFO *info, uint8_t chan);
void     RTW_SetGain(uint8_t gain);         /* OFDM AGC: 0x20 scanning, 0x32 linked */
void     RTW_RxData(uint8_t on);            /* pass data frames up (off while scanning) */
uint8_t  RTW_SetLink(const uint8_t bssid[6], uint16_t beacon_int, uint16_t rates, uint8_t max_basic,
                     uint16_t capinfo);     /* rates: bit n = hardware rate n */
uint8_t  RTW_ClearLink(void);

/* Transmitting: frames are complete (and encrypted) 802.11 frames */
#define RTW_RATE_CCK1   0u                  /* hardware rates: CCK 1, 2, 5.5, 11 */
#define RTW_RATE_CCK11  3u
#define RTW_RATE_OFDM6  4u                  /* OFDM 6, 9, 12, 18, 24, 36, 48, 54 */
#define RTW_RATE_OFDM12 6u
#define RTW_RATE_OFDM24 8u
#define RTW_RATE_OFDM54 11u

uint8_t  RTW_TxStart(const uint8_t *ep_addr, const uint16_t *mps, uint8_t n);
void     RTW_TxRate(uint8_t rate);          /* unicast data rate, default OFDM 12 */
uint8_t  RTW_Tx(const uint8_t *frame, uint16_t len);
uint32_t RTW_TxCount(void);

/* Receiving through the bulk IN endpoint */
uint8_t RTW_RxStart(const RTW_INFO *info, uint8_t ep_addr, uint16_t mps);
int16_t RTW_RxPoll(void (*fn)(const RTW_FRAME *f));    /* frames passed on, -1 on a USB error */
const RTW_RX_STATS *RTW_RxStats(void);

const char *RTW_Error(void);

/* ============================================================================
 * Passive Wi-Fi scan: the networks heard on channels 1..13
 * ========================================================================== */

#define WIFI_MAX_NETS   32
#define WIFI_SSID_MAX   32

enum
{
    WIFI_SEC_OPEN,
    WIFI_SEC_WEP,
    WIFI_SEC_WPA,           /* WPA (1) element only */
    WIFI_SEC_WPA2,          /* RSN with a pre-shared key */
    WIFI_SEC_WPA2_WPA3,     /* RSN offering both PSK and SAE */
    WIFI_SEC_WPA3,          /* RSN with SAE or OWE only */
    WIFI_SEC_ENTERPRISE     /* RSN with 802.1X */
};

typedef struct
{
    uint8_t  bssid[6];
    uint8_t  ssid[WIFI_SSID_MAX];       /* as sent, not terminated */
    uint8_t  ssid_len;                  /* 0: hidden */
    uint8_t  channel;
    int8_t   rssi;                      /* strongest frame, dBm */
    uint8_t  security;                  /* WIFI_SEC_* */
    uint16_t frames;                    /* beacons and probe responses heard */
    uint16_t beacon_int;                /* TU */
    uint16_t capinfo;
    uint16_t rates;                     /* bit n: hardware rate n (CCK 1 .. OFDM 54) */
    uint16_t basic;                     /* the basic rates among them */
    uint8_t  max_basic;                 /* highest basic rate, hardware index */
    uint8_t  rsn_group;                 /* RSN group cipher suite type, 4 = CCMP */
    uint8_t  rsn_ccmp;                  /* RSN offers CCMP for pairwise keys */
} WIFI_NET;

/* Listens dwell_ms on each channel first..last; progress, if given, is
 * called as each channel starts. The list ends sorted, strongest first.
 * Returns 0 on a USB error (RTW_Error()). */
uint8_t Wifi_Scan(uint8_t first, uint8_t last, uint16_t dwell_ms,
                  void (*progress)(uint8_t chan, uint8_t nets));

/* The same in steps: each Wifi_ScanStep listens on one channel. Returns 1
 * while channels remain, 0 when the scan is complete (list sorted), -1 on a
 * USB error. */
uint8_t Wifi_ScanBegin(uint8_t first, uint8_t last, uint16_t dwell_ms);
int8_t  Wifi_ScanStep(void);
uint8_t Wifi_ScanChannel(void);             /* channel of the next step */

uint8_t         Wifi_Count(void);
const WIFI_NET *Wifi_Get(uint8_t i);

/* Printable SSID for the screen: accented Latin letters without the accent,
 * other characters as '?', "(hidden)" if the network sends none */
void Wifi_SsidText(const WIFI_NET *n, char *out, uint8_t size);

const char *Wifi_SecurityName(uint8_t security);

/* Adds the rates of a Supported/Extended Supported Rates element to the
 * hardware rate bitmaps rates and basic */
void Wifi_Rates(const uint8_t *ie, uint8_t len, uint16_t *rates, uint16_t *basic);

/* Rate octets of the hardware rates, in 500 kbit/s units */
extern const uint8_t Wifi_RateOctet[12];

/* ============================================================================
 * Crypto for WPA2-PSK: SHA-1, HMAC-SHA1, the passphrase-to-PMK
 * function (PBKDF2), the 802.11 PRF, AES-128, AES key unwrap (RFC 3394),
 * CCMP (AES-CCM, 8-byte MIC), and TKIP decryption for a TKIP group key
 * ========================================================================== */

/* SHA-1 */
typedef struct
{
    uint32_t h[5];
    uint32_t total;                     /* bytes hashed */
    uint8_t  buf[64];
    uint8_t  used;
} SHA1_CTX;

void Sha1_Init(SHA1_CTX *c);
void Sha1_Update(SHA1_CTX *c, const uint8_t *p, uint32_t n);
void Sha1_Final(SHA1_CTX *c, uint8_t out[20]);

/* HMAC-SHA1 over the concatenation of n pieces */
void Hmac_Sha1(const uint8_t *key, uint32_t klen, uint8_t n, const uint8_t *const part[],
               const uint32_t len[], uint8_t mac[20]);

/* Called now and then during Wpa_Pmk (tens of milliseconds), e.g. to keep a clock running */
void Wpa_SetYield(void (*fn)(void));

/* PMK = PBKDF2-HMAC-SHA1(passphrase, SSID, 4096, 32) */
void Wpa_Pmk(const char *pass, const uint8_t *ssid, uint8_t ssid_len, uint8_t pmk[32]);

/* 802.11 PRF: HMAC-SHA1(key, label 0 data i), i = 0, 1, ... */
void Wpa_Prf(const uint8_t *key, uint32_t klen, const char *label, const uint8_t *data,
             uint32_t dlen, uint8_t *out, uint32_t olen);

/* AES-128 */
typedef struct
{
    uint8_t rk[176];                    /* round keys */
} AES_CTX;

void Aes_SetKey(AES_CTX *a, const uint8_t key[16]);
void Aes_Encrypt(const AES_CTX *a, const uint8_t in[16], uint8_t out[16]);
void Aes_Decrypt(const AES_CTX *a, const uint8_t in[16], uint8_t out[16]);

/* RFC 3394 key unwrap: len = wrapped bytes (multiple of 8, >= 24); out gets
 * len - 8 bytes. Returns 0 if the integrity check fails. */
uint8_t Aes_Unwrap(const uint8_t kek[16], const uint8_t *in, uint16_t len, uint8_t *out);

/* CCMP. hdr is the 802.11 header (hdr_len 24 or 26 with QoS); pn is the
 * 48-bit packet number. Encrypt: data[len] is encrypted in place and the
 * 8-byte MIC is written after it. Decrypt: data[len] holds ciphertext then
 * MIC; it is decrypted in place, returns 0 if the MIC does not match. */
void    Ccmp_Encrypt(const uint8_t tk[16], const uint8_t *hdr, uint8_t hdr_len, uint64_t pn,
                     uint8_t *data, uint16_t len);
uint8_t Ccmp_Decrypt(const uint8_t tk[16], const uint8_t *hdr, uint8_t hdr_len, uint64_t pn,
                     uint8_t *data, uint16_t len);

/* Michael MIC over a 16-byte pseudo header (DA, SA, priority, 0, 0, 0; NULL
 * for none) and data */
void Michael(const uint8_t key[8], const uint8_t *hdr16, const uint8_t *data, uint16_t len, uint8_t mic[8]);

/* TKIP, receive side. key: TK (16 bytes), then the sender's Michael key (8).
 * hdr is the 802.11 header (TA = A2; DA and SA by the DS bits), tsc the
 * 48-bit sequence counter. data[len]: MSDU + Michael MIC + ICV, decrypted in
 * place. Returns 0 if the ICV or the MIC does not match. */
uint8_t Tkip_Decrypt(const uint8_t key[24], const uint8_t *hdr, uint8_t hdr_len, uint64_t tsc,
                     uint8_t *data, uint16_t len);

/* ============================================================================
 * Wi-Fi station: joins a WPA2-PSK network and carries Ethernet
 * frames over it
 *
 * Scan, Open System authentication, association, the EAPOL 4-way and group
 * key handshakes; CCMP in software, TKIP for a TKIP group key. Sta_Poll does
 * the work: call it from the main loop. After a deauthentication, lost
 * beacons or a failed attempt it starts again by itself.
 * ========================================================================== */

typedef enum
{
    STA_IDLE,                       /* not started, or a bad passphrase */
    STA_SCAN,                       /* looking for the network */
    STA_AUTH,                       /* authentication */
    STA_ASSOC,                      /* association */
    STA_KEYS,                       /* 4-way handshake */
    STA_UP,                         /* connected: Ethernet frames pass */
    STA_WAIT                        /* failed or lost: tries again soon */
} STA_STATE;

typedef struct
{
    uint32_t joins;                 /* times connected */
    uint32_t rx_frames, tx_frames;  /* Ethernet frames passed */
    uint32_t rx_group;              /* broadcast/multicast frames decrypted */
    uint32_t mic_errors, replays;   /* frames dropped */
    uint32_t tx_errors;
} STA_STATS;

/* The radio must be up (RTW_RadioInit, RTW_RxStart, RTW_TxStart). Computes
 * the PMK from the passphrase (about 0.3 s on the PIC), then scans. */
void Sta_Join(const RTW_INFO *info, const char *ssid, const char *pass);
void Sta_Poll(void);
void Sta_Stop(void);                /* the stick is gone: STA_IDLE, no USB access */
uint8_t Sta_UsbFailed(void);        /* the last attempt ended with a USB error */

STA_STATE        Sta_State(void);
const char      *Sta_Status(void);  /* what it is doing, or why the last attempt failed */
const WIFI_NET  *Sta_Network(void); /* the network joined; rssi follows its beacons */
const STA_STATS *Sta_Stats(void);

/* Ethernet frames: destination, source, type, payload (no FCS) */
void    Sta_SetInput(void (*input)(uint8_t *frame, uint16_t len));
uint8_t Sta_Output(const uint8_t *frame, uint16_t len);     /* 0 when not connected */

#ifdef __cplusplus
}
#endif

#endif /* WIFI_H */
