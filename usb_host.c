/*******************************************************************************
 * usb_host.c - bare-metal USB host for one device on the PIC32MZ USBHS port
 *
 * Register handling, reset, EP0 sequences and the bulk pipe set-up are the
 * music player's USB_MSC_BARE.h, proven with pendrives on the EFM100.
 * EP0 low control byte (host mode), bits 16..23 of USBE0CSR0:
 *   0x01 RXPKTRDY  0x02 TXPKTRDY  0x04 RXSTALL  0x08 SETUPPKT
 *   0x10 ERROR     0x20 REQPKT    0x40 STATPKT  0x80 NAKTMOUT
 * Bulk IN uses hardware endpoint 1 (receive side, indexed registers). It is
 * polled without waiting and stays requested between polls, so the device
 * can send whenever it has data while EP0 transfers go on. The two bulk OUT
 * pipes use the transmit sides of hardware endpoints 2 and 3.
 ******************************************************************************/
#include <xc.h>
#include <string.h>
#include "wifi.h"
#include "board.h"

#define CSR0_HSEN           (1u << 13)
#define CSR0_HSMODE         (1u << 12)
#define CSR0_RESET          (1u << 11)
#define CSR0_EP0IF          (1u << 16)
#define CSR2_CONNIF         (1u << 20)

#define OTG_FSDEV           (1u << 6)
#define OTG_LSDEV           (1u << 5)
#define OTG_HOSTMODE        (1u << 2)
#define OTG_HOSTREQ         (1u << 1)
#define OTG_SESSION         (1u << 0)

#define EP0_RXPKTRDY        0x01u
#define EP0_TXPKTRDY        0x02u
#define EP0_RXSTALL         0x04u
#define EP0_SETUPPKT        0x08u
#define EP0_ERROR           0x10u
#define EP0_REQPKT          0x20u
#define EP0_STATPKT         0x40u
#define EP0_NAKTMOUT        0x80u
#define EP0_HI_DISPING      0x08u       /* bit 27: no PING on EP0 at high speed */
#define EP0_RXCNT_MASK      0x7Fu

#define EP0_TIMEOUT_MS      1200u

#define RX_RXPKTRDY         (1u << 16)  /* USBIENCSR1, receive side (host mode) */
#define RX_ERROR            (1u << 18)
#define RX_DERRNAKT         (1u << 19)
#define RX_FLUSH            (1u << 20)
#define RX_REQPKT           (1u << 21)
#define RX_RXSTALL          (1u << 22)
#define RX_COUNT_MASK       0x3FFFu     /* USBIENCSR2 */

#define TX_TXPKTRDY         (1u << 16)  /* USBIENCSR0, transmit side (host mode) */
#define TX_FIFONE           (1u << 17)
#define TX_ERROR            (1u << 18)
#define TX_FLUSH            (1u << 19)
#define TX_RXSTALL          (1u << 21)
#define TX_NAKTMOUT         (1u << 23)
#define TX_TIMEOUT_MS       100u

#define BULK_HW_EP          1u          /* hardware endpoint of the bulk IN pipe */
#define OUT_HW_EP           2u          /* bulk OUT pipe n: hardware endpoint 2 + n */
#define FIFO_SIZE_8         0u          /* FIFO size codes: 8 << code bytes */
#define FIFO_SIZE_512       6u
#define FIFO_TX_ADDR        8u          /* FIFO RAM in 8-byte units: EP0 0..63, */
#define FIFO_RX_ADDR        72u         /* EP1 TX 64..575, EP1 RX 576..1087, */
#define FIFO_OUT_ADDR       136u        /* EP2 TX 1088..1599, EP3 TX 1600..2111, */
#define FIFO_SPARE_ADDR     264u        /* unused 8-byte RX FIFOs of EP2/EP3 from 2112 */

#define REQ_SET_ADDRESS     5u
#define REQ_GET_DESCRIPTOR  6u
#define REQ_SET_CONFIG      9u
#define DT_DEVICE           1u
#define DT_CONFIG           2u
#define DEV_ADDRESS         1u

typedef struct
{
    uint8_t  request_type;
    uint8_t  request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} SETUP;

typedef enum { E_NONE, E_STALL, E_ERROR, E_NAK, E_TIMEOUT, E_OTHER } ERRCODE;

static struct
{
    uint8_t     address;
    uint8_t     speed;
    uint8_t     ep0_mps;
    const char *err;
    ERRCODE     code;
    uint32_t    ep0csr, usbcsr0, usbcsr2, usbotg;
    void      (*trace)(const char *msg);
} uh;

static struct
{
    uint8_t  open, overflow;
    uint16_t mps;
    uint32_t got;                       /* bytes of the transfer so far */
} bin;

static uint16_t bout_mps[2];            /* 0: pipe not open */

/* ------------------------------------------------------------------ helpers */

static void trace(const char *msg)
{
    if (uh.trace)
        uh.trace(msg);
}

static volatile uint8_t *ep0_lo(void) { return ((volatile uint8_t *)&USBE0CSR0) + 2; }
static volatile uint8_t *ep0_hi(void) { return ((volatile uint8_t *)&USBE0CSR0) + 3; }

static void snapshot(void)
{
    uh.ep0csr  = ((uint32_t)*ep0_hi() << 24) | ((uint32_t)*ep0_lo() << 16);
    uh.usbcsr0 = USBCSR0;
    uh.usbcsr2 = USBCSR2;
    uh.usbotg  = USBOTG;
}

static void fail(ERRCODE code, const char *msg)
{
    uh.code = code;
    uh.err = msg;
    snapshot();
}

static void fifo_write(volatile uint32_t *f32, const uint8_t *src, uint16_t len)
{
    volatile uint8_t *f8 = (volatile uint8_t *)f32;
    uint16_t i = 0;

    for (; i + 4u <= len; i += 4u)
        *f32 = (uint32_t)src[i] | ((uint32_t)src[i + 1] << 8) |
               ((uint32_t)src[i + 2] << 16) | ((uint32_t)src[i + 3] << 24);
    for (; i < len; i++)
        *f8 = src[i];
}

/* Reads len bytes from a FIFO; with dst NULL they are dropped */
static void fifo_read(volatile uint32_t *f32, uint8_t *dst, uint16_t len)
{
    volatile uint8_t *f8 = (volatile uint8_t *)f32;
    uint16_t i = 0;
    uint32_t w;

    for (; i + 4u <= len; i += 4u)
    {
        w = *f32;
        if (dst)
        {
            dst[i]     = (uint8_t)w;
            dst[i + 1] = (uint8_t)(w >> 8);
            dst[i + 2] = (uint8_t)(w >> 16);
            dst[i + 3] = (uint8_t)(w >> 24);
        }
    }
    for (; i < len; i++)
    {
        w = *(f8 + (i & 3u));
        if (dst)
            dst[i] = (uint8_t)w;
    }
}

/* ------------------------------------------------------------------ EP0 */

static void ep0_issue(uint8_t lo_bits)
{
    *ep0_lo() = lo_bits;
}

static void ep0_clear_irq(void)
{
    USBCSR0bits.EP0IF = 0;
}

static void ep0_clear_faults(void)
{
    uint8_t lo  = *ep0_lo();
    uint8_t clr = lo & (EP0_NAKTMOUT | EP0_RXSTALL | EP0_ERROR);

    if (clr)
    {
        *ep0_lo() = clr;
        Delay_ms(1);
    }
    ep0_clear_irq();
}

/* Waits for the EP0 interrupt; a stall, error or NAK time-out ends the wait */
static uint8_t ep0_wait(const char *timeout_msg)
{
    uint32_t ms;

    for (ms = 0; ms < EP0_TIMEOUT_MS; ms++)
    {
        uint8_t lo = *ep0_lo();

        if (lo & EP0_RXSTALL)
        {
            *ep0_lo() = EP0_RXSTALL;    /* clear now, or every later wait sees it */
            ep0_clear_irq();
            Delay_ms(2);
            fail(E_STALL, "EP0 STALL");
            return 0;
        }
        if (lo & EP0_ERROR)
        {
            *ep0_lo() = EP0_ERROR;
            ep0_clear_irq();
            Delay_ms(2);
            fail(E_ERROR, "EP0 ERROR");
            return 0;
        }
        if (lo & EP0_NAKTMOUT)
        {
            *ep0_lo() = EP0_NAKTMOUT;
            ep0_clear_irq();
            Delay_ms(2);
            fail(E_NAK, "EP0 NAK TIMEOUT");
            return 0;
        }
        if (USBCSR0 & CSR0_EP0IF)
        {
            USBCSR0bits.EP0IF = 0;
            return 1;
        }
        Delay_ms(1);
    }
    fail(E_TIMEOUT, timeout_msg);
    return 0;
}

static void ep0_prepare(void)
{
    USBCSR3bits.ENDPOINT = 0;
    USBFIFOA = 0;
    USBCSR0bits.EP0IF = 0;

    USBE0CSR0bits.TXMAXP = uh.ep0_mps;
    USBE0CSR2bits.SPEED  = uh.speed;
    USBE0CSR2bits.NAKLIM = 15;
    USBE0TXA = uh.address & 0x7Fu;
    USBE0RXA = uh.address & 0x7Fu;

    ep0_clear_faults();
    *ep0_hi() = (uh.speed == USBH_SPEED_HS) ? EP0_HI_DISPING : 0u;
    Delay_ms(2);
}

static uint8_t ep0_setup(const SETUP *s)
{
    uint8_t pkt[8];

    pkt[0] = s->request_type;
    pkt[1] = s->request;
    pkt[2] = (uint8_t)s->value;
    pkt[3] = (uint8_t)(s->value >> 8);
    pkt[4] = (uint8_t)s->index;
    pkt[5] = (uint8_t)(s->index >> 8);
    pkt[6] = (uint8_t)s->length;
    pkt[7] = (uint8_t)(s->length >> 8);

    ep0_prepare();
    fifo_write(&USBFIFO0, pkt, 8);
    ep0_clear_irq();
    ep0_issue(EP0_SETUPPKT | EP0_TXPKTRDY);
    return ep0_wait("EP0 SETUP TIMEOUT");
}

/* Returns the bytes received, or 0xFFFF on failure */
static uint16_t ctrl_in(const SETUP *s, uint8_t *dst)
{
    uint16_t total = 0, cnt;
    uint8_t  first = 1;
    uint8_t  first_bits = EP0_REQPKT | EP0_STATPKT;

    if (!ep0_setup(s))
        return 0xFFFFu;

    while (total < s->length)
    {
        ep0_clear_faults();
        ep0_issue(first ? first_bits : EP0_REQPKT);
        first = 0;

        if (!ep0_wait("EP0 IN TIMEOUT"))
        {
            /* Some devices answer the first IN only to a plain REQPKT */
            if (total == 0 && first_bits != EP0_REQPKT && uh.code == E_ERROR)
            {
                if (!ep0_setup(s))
                    return 0xFFFFu;
                first = 1;
                first_bits = EP0_REQPKT;
                continue;
            }
            return 0xFFFFu;
        }

        cnt = (uint16_t)(USBIE0CSR2 & EP0_RXCNT_MASK);
        if (cnt > s->length - total)
            cnt = s->length - total;
        fifo_read(&USBFIFO0, &dst[total], cnt);
        total += cnt;

        USBE0CSR0bits.RXRDYC = 1;
        Delay_ms(1);

        if (cnt < uh.ep0_mps)
            break;                      /* short packet: the device is done */
    }

    ep0_clear_faults();
    ep0_issue(EP0_STATPKT | EP0_TXPKTRDY);  /* status stage: zero-length OUT */
    if (!ep0_wait("EP0 STATUS TIMEOUT"))
        return 0xFFFFu;
    ep0_issue(0);
    return total;
}

static uint8_t ctrl_out(const SETUP *s, const uint8_t *src)
{
    uint16_t done = 0, n;

    if (!ep0_setup(s))
        return 0;

    while (done < s->length)
    {
        n = s->length - done;
        if (n > uh.ep0_mps)
            n = uh.ep0_mps;
        ep0_clear_faults();
        fifo_write(&USBFIFO0, &src[done], n);
        ep0_issue(EP0_TXPKTRDY);
        if (!ep0_wait("EP0 OUT TIMEOUT"))
            return 0;
        done += n;
    }

    ep0_clear_irq();
    ep0_issue(EP0_STATPKT | EP0_REQPKT);    /* status stage: zero-length IN */
    if (!ep0_wait("EP0 STATUS TIMEOUT"))
        return 0;
    ep0_issue(0);
    return 1;
}

/* ------------------------------------------------------------------ bus */

static void phy_reset(void)
{
    volatile uint8_t *rst = ((volatile uint8_t *)&USBE0CSR0) + 0x7Fu;  /* USBEOFRST + 3 */

    *rst = 0x03u;
    Delay_ms(10);
    *rst = 0x00u;
    Delay_ms(10);
}

static uint8_t connected(void)
{
    return ((USBOTG & (OTG_FSDEV | OTG_LSDEV)) != 0u) || ((USBCSR0 & CSR0_HSMODE) != 0u);
}

static void restart_session(uint32_t off_ms, uint32_t on_ms)
{
    USBOTG &= ~(OTG_SESSION | OTG_HOSTREQ);
    Delay_ms(off_ms);
    phy_reset();
    Delay_ms(10);
    USBOTG |= OTG_SESSION | OTG_HOSTREQ;
    Delay_ms(on_ms);
}

static void hw_init(void)
{
    bin.open = 0;
    bout_mps[0] = bout_mps[1] = 0;
    uh.address = 0;
    uh.ep0_mps = 8;
    uh.err = "NONE";
    uh.code = E_NONE;

    CFGCONbits.USBSSEN = 0;
    CNPDFbits.CNPDF3 = 1;               /* USBID (RF3) low: A-device, host */
    TRISFbits.TRISF3 = 0;
    LATFbits.LATF3 = 0;

    USBCRCONbits.USBIE = 1;
    *((volatile uint8_t *)&USBEOFRST + 3) = 0x03u;     /* controller and PHY reset */
    Delay_ms(100);
    *((volatile uint8_t *)&USBEOFRST + 3) = 0x00u;
    Delay_ms(20);

    USBCSR2bits.SESSRQIE = 1;
    USBCSR2bits.CONNIE = 1;
    USBCSR2bits.RESETIE = 1;
    USBCSR2bits.DISCONIE = 1;
    USBCSR2bits.VBUSERRIE = 0;

    USBCRCONbits.VBUSMONEN = 0;         /* VBUS comes from the board, always on */
    USBCRCONbits.ASVALMONEN = 0;
    USBCRCONbits.BSVALMONEN = 0;
    USBCRCONbits.SENDMONEN = 0;
    USBCRCONbits.USBIDOVEN = 1;
    USBCRCONbits.PHYIDEN = 1;
    USBCRCONbits.USBIDVAL = 0;

    USBOTGbits.HOSTMODE = 1;
    USBCSR0bits.HSEN = 1;
    (void)USBCSR0;
    (void)USBCSR1;
    (void)USBCSR2;

    USBOTG &= ~(OTG_SESSION | OTG_HOSTREQ);
    Delay_ms(20);
    USBOTG |= OTG_SESSION | OTG_HOSTREQ;
    Delay_ms(80);
}

/* Waits for a device and resets it, high speed if it chirps */
static uint8_t attach_and_reset(void)
{
    uint32_t t;
    uint8_t  try_;

    for (t = 0; t < 5000u && !connected(); t++)
        Delay_ms(1);
    if (!connected())
    {
        fail(E_OTHER, "NO USB DEVICE");
        return 0;
    }
    trace("device attached");

    for (try_ = 0; try_ < 6u; try_++)
    {
        ep0_clear_faults();
        USBCSR0bits.HSEN = 1;
        Delay_ms(2);
        USBCSR0 |= CSR0_RESET;
        Delay_ms(65);
        USBCSR0 &= ~CSR0_RESET;
        Delay_ms(5);

        for (t = 0; t < 400u; t++)
        {
            if (USBCSR0 & CSR0_HSMODE)
            {
                uh.speed = USBH_SPEED_HS;
                uh.ep0_mps = 64;
                trace("high speed");
                ep0_prepare();
                Delay_ms(40);
                return 1;
            }
            Delay_ms(1);
        }

        trace("no HS chirp, new session");
        restart_session(40, 140);
        for (t = 0; t < 800u && !connected(); t++)
            Delay_ms(1);
        if (!connected())
        {
            fail(E_OTHER, "NO USB DEVICE");
            return 0;
        }
    }

    if (USBOTG & OTG_LSDEV)
    {
        uh.speed = USBH_SPEED_LS;
        uh.ep0_mps = 8;
        trace("low speed");
    }
    else
    {
        uh.speed = USBH_SPEED_FS;
        uh.ep0_mps = 64;
        trace("full speed");
    }
    ep0_prepare();
    Delay_ms((uh.speed == USBH_SPEED_HS) ? 40 : 150);
    return 1;
}

/* ------------------------------------------------------------------ enumeration */

static uint8_t get_descriptor(uint8_t type, uint8_t *dst, uint16_t len)
{
    SETUP s = { 0x80u, REQ_GET_DESCRIPTOR, (uint16_t)(type << 8), 0, len };
    uint8_t retry;

    for (retry = 0; retry < 4u; retry++)
    {
        if (ctrl_in(&s, dst) != 0xFFFFu)
            return 1;
        if (retry == 1u)
        {
            USBCSR0 |= CSR0_RESET;
            Delay_ms(80);
            USBCSR0 &= ~CSR0_RESET;
            Delay_ms(120);
        }
        ep0_prepare();
        Delay_ms(40);
    }
    return 0;
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* Bulk endpoints of the first interface, alternate setting 0 */
static void parse_config(const uint8_t *cfg, uint16_t total, USBH_DEVICE *d)
{
    uint16_t i = 0;
    uint8_t  in_first_if = 0, seen_if = 0;

    d->config_value  = cfg[5];
    d->max_power_2ma = cfg[8];

    while (i + 2u <= total)
    {
        uint8_t len = cfg[i], type = cfg[i + 1];

        if (len == 0 || i + len > total)
            break;
        if (type == 4u && len >= 9u)            /* interface */
        {
            in_first_if = !seen_if && cfg[i + 3] == 0u;
            if (in_first_if)
                d->if_class = cfg[i + 5];
            seen_if = 1;
        }
        else if (type == 5u && len >= 7u && in_first_if && (cfg[i + 3] & 3u) == 2u)
        {
            uint8_t  ep  = cfg[i + 2];
            uint16_t mps = le16(&cfg[i + 4]);

            if ((ep & 0x80u) && d->n_bulk_in < USBH_MAX_BULK)
            {
                d->bulk_in[d->n_bulk_in] = ep;
                d->bulk_in_mps[d->n_bulk_in++] = mps;
            }
            else if (!(ep & 0x80u) && d->n_bulk_out < USBH_MAX_BULK)
            {
                d->bulk_out[d->n_bulk_out] = ep;
                d->bulk_out_mps[d->n_bulk_out++] = mps;
            }
        }
        i += len;
    }
}

static uint8_t enumerate(USBH_DEVICE *d)
{
    uint8_t  dev[18], cfg[256];
    uint16_t total;
    SETUP    s;

    memset(dev, 0, sizeof dev);
    if (uh.speed == USBH_SPEED_HS)
    {
        if (!get_descriptor(DT_DEVICE, dev, 18))
            return 0;
    }
    else
    {
        if (!get_descriptor(DT_DEVICE, dev, 8))
            return 0;
        if (dev[7] == 8u || dev[7] == 16u || dev[7] == 32u || dev[7] == 64u)
            uh.ep0_mps = dev[7];
        ep0_prepare();
        if (!get_descriptor(DT_DEVICE, dev, 18))
            return 0;
    }
    trace("device descriptor");

    s.request_type = 0x00u;
    s.request = REQ_SET_ADDRESS;
    s.value = DEV_ADDRESS;
    s.index = 0;
    s.length = 0;
    if (!ctrl_out(&s, 0))
        return 0;
    Delay_ms(20);
    uh.address = DEV_ADDRESS;
    ep0_prepare();
    trace("address set");

    if (!get_descriptor(DT_CONFIG, cfg, 9))
        return 0;
    total = le16(&cfg[2]);
    if (total > sizeof cfg)
        total = sizeof cfg;
    if (!get_descriptor(DT_CONFIG, cfg, total))
        return 0;

    memset(d, 0, sizeof *d);
    d->vid        = le16(&dev[8]);
    d->pid        = le16(&dev[10]);
    d->bcd_device = le16(&dev[12]);
    d->dev_class  = dev[4];
    d->speed      = uh.speed;
    parse_config(cfg, total, d);

    s.request = REQ_SET_CONFIG;
    s.value = d->config_value;
    if (!ctrl_out(&s, 0))
    {
        fail(E_OTHER, "SET CONFIGURATION FAILED");
        return 0;
    }
    Delay_ms(100);
    trace("configured");
    return 1;
}

/* ------------------------------------------------------------------ API */

void USBH_SetTrace(void (*fn)(const char *msg))
{
    uh.trace = fn;
}

uint8_t USBH_Connect(USBH_DEVICE *dev)
{
    uint8_t attempt;

    for (attempt = 0; attempt < 3u; attempt++)
    {
        hw_init();
        if (!attach_and_reset())
            return 0;                   /* nothing on the port */
        if (enumerate(dev))
            return 1;

        trace("enumeration failed, retrying");
        USBOTGbits.SESSION = 0;
        Delay_ms(100);
        phy_reset();
        Delay_ms(1000);
    }
    return 0;
}

uint8_t USBH_IsConnected(void)
{
    return connected();
}

uint8_t USBH_ControlIn(uint8_t request_type, uint8_t request, uint16_t value,
                       uint16_t index, uint8_t *data, uint16_t len)
{
    SETUP s = { request_type, request, value, index, len };
    return ctrl_in(&s, data) == len;
}

uint8_t USBH_ControlOut(uint8_t request_type, uint8_t request, uint16_t value,
                        uint16_t index, const uint8_t *data, uint16_t len)
{
    SETUP s = { request_type, request, value, index, len };
    return ctrl_out(&s, data);
}

uint8_t USBH_BulkInOpen(uint8_t ep_addr, uint16_t mps)
{
    if (uh.address == 0u || mps == 0u || mps > 512u)
        return 0;

    USBCSR3bits.ENDPOINT = BULK_HW_EP;
    USBOTGbits.TXFIFOSZ = FIFO_SIZE_512;
    USBOTGbits.RXFIFOSZ = FIFO_SIZE_512;
    USBFIFOA = ((uint32_t)FIFO_RX_ADDR << 16) | FIFO_TX_ADDR;

    USBIENCSR0bits.MODE = 0;            /* receive side */
    USBIENCSR1bits.RXMAXP = mps;
    USBIENCSR1bits.CLRDT = 1;
    USBIENCSR3bits.RXINTERV = 1;        /* no NAK limit: the request waits for data */
    USBIENCSR3bits.SPEED = uh.speed;
    USBIENCSR3bits.PROTOCOL = 2;        /* bulk */
    USBIENCSR3bits.TEP = ep_addr & 0x0Fu;
    USBE1RXAbits.RXFADDR = uh.address & 0x7Fu;
    USBE1RXAbits.RXHUBADD = 0;
    USBE1RXAbits.RXHUBPRT = 0;

    USBIENCSR1 &= ~(RX_RXSTALL | RX_ERROR | RX_DERRNAKT | RX_REQPKT);
    if (USBIENCSR1 & RX_RXPKTRDY)
        USBIENCSR1 |= RX_FLUSH;         /* a packet left from an earlier session */
    USBCSR3bits.ENDPOINT = 0;

    bin.mps = mps;
    bin.got = 0;
    bin.overflow = 0;
    bin.open = 1;
    return 1;
}

int32_t USBH_BulkInPoll(uint8_t *buf, uint32_t size)
{
    uint32_t csr;
    uint16_t cnt;
    int32_t  ret = 0;

    if (!bin.open)
        return USBH_BULK_ERROR;

    USBCSR3bits.ENDPOINT = BULK_HW_EP;
    csr = USBIENCSR1;

    if (csr & (RX_RXSTALL | RX_ERROR))
    {
        USBIENCSR1 &= ~(RX_RXSTALL | RX_ERROR | RX_REQPKT);
        if (csr & RX_RXSTALL)
            fail(E_STALL, "BULK IN STALL");
        else
            fail(E_ERROR, "BULK IN ERROR");
        bin.got = 0;
        bin.overflow = 0;
        ret = USBH_BULK_ERROR;
    }
    else if (csr & RX_RXPKTRDY)
    {
        cnt = (uint16_t)(USBIENCSR2 & RX_COUNT_MASK);
        if (bin.got + cnt <= size)
            fifo_read(&USBFIFO1, &buf[bin.got], cnt);
        else
        {
            fifo_read(&USBFIFO1, 0, cnt);
            bin.overflow = 1;
        }
        bin.got += cnt;
        USBIENCSR1 &= ~RX_RXPKTRDY;

        if (cnt < bin.mps)              /* short packet: the transfer is complete */
        {
            ret = bin.overflow ? USBH_BULK_OVERFLOW : (int32_t)bin.got;
            bin.got = 0;
            bin.overflow = 0;
        }
        USBIENCSR1 |= RX_REQPKT;        /* next packet */
    }
    else if (csr & RX_DERRNAKT)         /* NAK limit reached: ask again */
    {
        USBIENCSR1 &= ~RX_DERRNAKT;
        USBIENCSR1 |= RX_REQPKT;
    }
    else if (!(csr & RX_REQPKT))
        USBIENCSR1 |= RX_REQPKT;

    USBCSR3bits.ENDPOINT = 0;
    return ret;
}

uint8_t USBH_BulkOutOpen(uint8_t pipe, uint8_t ep_addr, uint16_t mps)
{
    if (uh.address == 0u || pipe > 1u || mps == 0u || mps > 512u)
        return 0;

    USBCSR3bits.ENDPOINT = OUT_HW_EP + pipe;
    USBOTGbits.TXFIFOSZ = FIFO_SIZE_512;
    USBOTGbits.RXFIFOSZ = FIFO_SIZE_8;
    USBFIFOA = ((uint32_t)(FIFO_SPARE_ADDR + pipe) << 16) | (FIFO_OUT_ADDR + 64u * pipe);

    USBIENCSR0bits.MODE = 1;            /* transmit side */
    USBIENCSR0bits.TXMAXP = mps;
    USBIENCSR0bits.CLRDT = 1;
    USBIENCSR2bits.TXINTERV = 1;        /* no NAK limit */
    USBIENCSR2bits.SPEED = uh.speed;
    USBIENCSR2bits.PROTOCOL = 2;        /* bulk */
    USBIENCSR2bits.TEP = ep_addr & 0x0Fu;
    if (pipe == 0u)
    {
        USBE2TXAbits.TXFADDR = uh.address & 0x7Fu;
        USBE2TXAbits.TXHUBADD = 0;
        USBE2TXAbits.TXHUBPRT = 0;
    }
    else
    {
        USBE3TXAbits.TXFADDR = uh.address & 0x7Fu;
        USBE3TXAbits.TXHUBADD = 0;
        USBE3TXAbits.TXHUBPRT = 0;
    }
    USBIENCSR0 &= ~(TX_NAKTMOUT | TX_RXSTALL | TX_ERROR);
    if (USBIENCSR0 & TX_FIFONE)
        USBIENCSR0 |= TX_FLUSH;
    USBCSR3bits.ENDPOINT = 0;

    bout_mps[pipe] = mps;
    return 1;
}

/* One packet from the FIFO; waits until the device has taken it */
static uint8_t out_packet(volatile uint32_t *fifo, const uint8_t *src, uint16_t n)
{
    uint32_t t0 = Delay_GetMs(), csr;

    fifo_write(fifo, src, n);
    USBIENCSR0 |= TX_TXPKTRDY;
    for (;;)
    {
        csr = USBIENCSR0;
        if (csr & TX_RXSTALL)
        {
            USBIENCSR0 &= ~TX_RXSTALL;
            fail(E_STALL, "BULK OUT STALL");
            return 0;
        }
        if (csr & TX_ERROR)
        {
            USBIENCSR0 &= ~TX_ERROR;
            fail(E_ERROR, "BULK OUT ERROR");
            return 0;
        }
        if (!(csr & TX_TXPKTRDY))
            return 1;
        if (Delay_GetMs() - t0 > TX_TIMEOUT_MS)
        {
            USBIENCSR0 &= ~TX_TXPKTRDY;
            USBIENCSR0 |= TX_FLUSH;
            fail(E_TIMEOUT, "BULK OUT TIMEOUT");
            return 0;
        }
    }
}

uint8_t USBH_BulkOut(uint8_t pipe, const uint8_t *data, uint16_t len)
{
    volatile uint32_t *fifo = (pipe == 0u) ? &USBFIFO2 : &USBFIFO3;
    uint16_t mps, off = 0, n;
    uint8_t  ok = 1;

    if (pipe > 1u || (mps = bout_mps[pipe]) == 0u)
        return 0;

    USBCSR3bits.ENDPOINT = OUT_HW_EP + pipe;
    while (ok && off < len)
    {
        n = (uint16_t)((len - off < mps) ? len - off : mps);
        ok = out_packet(fifo, &data[off], n);
        off = (uint16_t)(off + n);
    }
    if (ok && (len % mps) == 0u)        /* a zero-length packet ends a full-size transfer */
        ok = out_packet(fifo, data, 0);
    USBCSR3bits.ENDPOINT = 0;
    return ok;
}

const char *USBH_LastError(void)
{
    return uh.err;
}

void USBH_LastRegs(uint32_t *ep0csr, uint32_t *usbcsr0, uint32_t *usbcsr2, uint32_t *usbotg)
{
    *ep0csr  = uh.ep0csr;
    *usbcsr0 = uh.usbcsr0;
    *usbcsr2 = uh.usbcsr2;
    *usbotg  = uh.usbotg;
}
