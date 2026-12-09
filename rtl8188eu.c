/*******************************************************************************
 * rtl8188eu.c - Realtek RTL8188EU(S) over the USB host (wifi.h): register
 * access, efuse, power-on, firmware, LED; initial register values; radio
 * set-up; receive and transmit paths; the passive scan
 *
 * Ported from OpenBSD's urtwn/rtwn drivers, as each section says:
 *
 * Copyright (c) 2010 Damien Bergamini <damien.bergamini@free.fr>
 * Copyright (c) 2014 Kevin Lo <kevlo@FreeBSD.org>
 * Copyright (c) 2015 Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2015-2016 Andriy Voskoboinyk <avos@FreeBSD.org>
 * Copyright (c) 2016 Nathanial Sloss <nathanialsloss@yahoo.com.au>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "wifi.h"
#include "rtl8188eu_reg.h"

/* ============================================================================
 * Realtek RTL8188EU(S) bring-up over the USB host
 *
 * Ported from OpenBSD sys/dev/usb/if_urtwn.c (urtwn_r88e_power_on,
 * urtwn_llt_init, urtwn_dma_init, urtwn_fw_loadpage) and sys/dev/ic/rtwn.c
 * (rtwn_efuse_read, rtwn_efuse_switch_power, rtwn_r88e_fw_reset,
 * rtwn_load_firmware, rtwn_set_led). Polling loops wait on the clock rather
 * than on a try count: here every register access is a USB control transfer
 * of a few milliseconds.
 * ========================================================================== */

extern const uint8_t  rtl8188eu_fw[];
extern const uint16_t rtl8188eu_fw_size;

static const char *rtw_err = "";
static char        err_buf[40];          /* messages with a value in them */

static uint8_t rtw_io_err;          /* a register transfer failed */

/* USB IDs of RTL8188EU sticks */
static const uint16_t rtw_ids[][2] =
{
    { 0x2357, 0x010c },             /* TP-Link TL-WN722N v2/v3 */
    { 0x0bda, 0x8179 },             /* Realtek's own RTL8188EUS ID */
};

uint8_t RTW_Match(uint16_t vid, uint16_t pid)
{
    uint8_t i;

    for (i = 0; i < sizeof rtw_ids / sizeof rtw_ids[0]; i++)
        if (rtw_ids[i][0] == vid && rtw_ids[i][1] == pid)
            return 1;
    return 0;
}

const char *RTW_Error(void)
{
    return rtw_err;
}

/* Sets RTW_Error(), returns 0 */
static uint8_t rtw_fail(const char *msg)
{
    rtw_err = msg;
    return 0;
}

/* ------------------------------------------------------------------ registers */

static void rd(uint16_t addr, uint8_t *buf, uint16_t len)
{
    if (!USBH_ControlIn(USBH_RT_VENDOR_IN, R92C_REQ_REGS, addr, 0, buf, len))
    {
        rtw_io_err = 1;
        memset(buf, 0xff, len);
    }
}

static void wr(uint16_t addr, const uint8_t *buf, uint16_t len)
{
    if (!USBH_ControlOut(USBH_RT_VENDOR_OUT, R92C_REQ_REGS, addr, 0, buf, len))
        rtw_io_err = 1;
}

uint8_t RTW_Read8(uint16_t addr)
{
    uint8_t b;
    rd(addr, &b, 1);
    return b;
}

uint16_t RTW_Read16(uint16_t addr)
{
    uint8_t b[2];
    rd(addr, b, 2);
    return (uint16_t)(b[0] | (b[1] << 8));
}

uint32_t RTW_Read32(uint16_t addr)
{
    uint8_t b[4];
    rd(addr, b, 4);
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

void RTW_Write8(uint16_t addr, uint8_t val)
{
    wr(addr, &val, 1);
}

void RTW_Write16(uint16_t addr, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)val, (uint8_t)(val >> 8) };
    wr(addr, b, 2);
}

void RTW_Write32(uint16_t addr, uint32_t val)
{
    uint8_t b[4] = { (uint8_t)val, (uint8_t)(val >> 8), (uint8_t)(val >> 16), (uint8_t)(val >> 24) };
    wr(addr, b, 4);
}

/* Polls until (reg & mask) == want or timeout_ms passes */
static uint8_t wait32(uint16_t addr, uint32_t mask, uint32_t want, uint32_t timeout_ms)
{
    uint32_t t0 = Delay_GetMs();

    do
    {
        if ((RTW_Read32(addr) & mask) == want)
            return 1;
        if (rtw_io_err)
            return 0;
    } while (Delay_GetMs() - t0 < timeout_ms);
    return 0;
}

/* ------------------------------------------------------------------ efuse */

static uint8_t efuse_read_1(uint16_t addr, uint8_t *ok)
{
    uint32_t reg = RTW_Read32(R92C_EFUSE_CTRL), t0;

    reg = RW(reg, R92C_EFUSE_CTRL_ADDR, addr);
    reg &= ~R92C_EFUSE_CTRL_VALID;
    RTW_Write32(R92C_EFUSE_CTRL, reg);

    t0 = Delay_GetMs();
    do
    {
        reg = RTW_Read32(R92C_EFUSE_CTRL);
        if (reg & R92C_EFUSE_CTRL_VALID)
            return (uint8_t)MS(reg, R92C_EFUSE_CTRL_DATA);
    } while (!rtw_io_err && Delay_GetMs() - t0 < 100u);
    *ok = 0;
    return 0xff;
}

static void efuse_switch_power(void)
{
    uint16_t reg;

    reg = RTW_Read16(R92C_SYS_ISO_CTRL);
    if (!(reg & R92C_SYS_ISO_CTRL_PWC_EV12V))
        RTW_Write16(R92C_SYS_ISO_CTRL, reg | R92C_SYS_ISO_CTRL_PWC_EV12V);
    reg = RTW_Read16(R92C_SYS_FUNC_EN);
    if (!(reg & R92C_SYS_FUNC_EN_ELDR))
        RTW_Write16(R92C_SYS_FUNC_EN, reg | R92C_SYS_FUNC_EN_ELDR);
    reg = RTW_Read16(R92C_SYS_CLKR);
    if ((reg & (R92C_SYS_CLKR_LOADER_EN | R92C_SYS_CLKR_ANA8M)) !=
        (R92C_SYS_CLKR_LOADER_EN | R92C_SYS_CLKR_ANA8M))
        RTW_Write16(R92C_SYS_CLKR, reg | R92C_SYS_CLKR_LOADER_EN | R92C_SYS_CLKR_ANA8M);
}

/* Builds the 512-byte logical map from the physical efuse: each record is a
 * header (offset of an 8-byte block, extended form when the low 5 bits are
 * 0x0f) and a mask of which 2-byte words follow (bit set = word absent) */
uint8_t RTW_ReadEfuse(RTW_INFO *info)
{
    uint8_t  *rom = info->rom;
    uint16_t addr = 0;
    uint8_t  reg, off, msk, tmp, ok = 1;
    uint8_t  i;

    rtw_io_err = 0;
    info->sys_cfg = RTW_Read32(R92C_SYS_CFG);

    RTW_Write8(R92C_EFUSE_ACCESS, R92C_EFUSE_ACCESS_ON);
    efuse_switch_power();

    memset(rom, 0xff, R88E_ROM_SIZE);
    while (addr < R88E_EFUSE_PHYS_SIZE && ok && !rtw_io_err)
    {
        reg = efuse_read_1(addr, &ok);
        if (reg == 0xff)
            break;                              /* end of the records */
        addr++;

        if ((reg & 0x1f) == 0x0f)               /* extended header */
        {
            tmp = (reg & 0xe0) >> 5;
            reg = efuse_read_1(addr, &ok);
            addr++;
            if ((reg & 0x0f) == 0x0f)
                continue;
            off = ((reg & 0xf0) >> 1) | tmp;
        }
        else
            off = reg >> 4;

        msk = reg & 0x0f;
        for (i = 0; i < 4; i++)
        {
            if (msk & (1u << i))
                continue;
            if (off * 8u + i * 2u + 1u < R88E_ROM_SIZE)
            {
                rom[off * 8 + i * 2]     = efuse_read_1(addr, &ok);
                rom[off * 8 + i * 2 + 1] = efuse_read_1(addr + 1, &ok);
            }
            addr += 2;
        }
    }
    RTW_Write8(R92C_EFUSE_ACCESS, R92C_EFUSE_ACCESS_OFF);

    if (rtw_io_err)
        return rtw_fail("USB error reading the efuse");
    if (!ok)
        return rtw_fail("efuse read timeout");

    info->efuse_used = addr;
    info->rom_id  = (uint16_t)(rom[R88E_ROM_ID] | (rom[R88E_ROM_ID + 1] << 8));
    info->rom_vid = (uint16_t)(rom[R88E_ROM_VID] | (rom[R88E_ROM_VID + 1] << 8));
    info->rom_pid = (uint16_t)(rom[R88E_ROM_PID] | (rom[R88E_ROM_PID + 1] << 8));
    info->xtal    = rom[R88E_ROM_XTAL];
    memcpy(info->mac, &rom[R88E_ROM_MACADDR], 6);

    if (info->rom_id != 0x8129)
    {
        snprintf(err_buf, sizeof err_buf, "efuse map ID %04X, want 8129", info->rom_id);
        return rtw_fail(err_buf);
    }
    return 1;
}

/* ------------------------------------------------------------------ power, buffers */

uint8_t RTW_PowerOn(void)
{
    uint16_t reg;

    rtw_io_err = 0;

    /* Wait for power ready bit */
    if (!wait32(R92C_APS_FSMCO, R92C_APS_FSMCO_SUS_HOST, R92C_APS_FSMCO_SUS_HOST, 500))
        return rtw_fail(rtw_io_err ? "USB error at power-on" : "timeout waiting for chip power up");

    /* Reset BB */
    RTW_Write8(R92C_SYS_FUNC_EN, RTW_Read8(R92C_SYS_FUNC_EN) &
               (uint8_t)~(R92C_SYS_FUNC_EN_BBRSTB | R92C_SYS_FUNC_EN_BB_GLB_RST));
    RTW_Write8(R92C_AFE_XTAL_CTRL + 2, RTW_Read8(R92C_AFE_XTAL_CTRL + 2) | 0x80);

    /* Disable HWPDN, disable WL suspend */
    RTW_Write16(R92C_APS_FSMCO, RTW_Read16(R92C_APS_FSMCO) & (uint16_t)~R92C_APS_FSMCO_APDM_HPDN);
    RTW_Write16(R92C_APS_FSMCO, RTW_Read16(R92C_APS_FSMCO) &
                (uint16_t)~(R92C_APS_FSMCO_AFSM_HSUS | R92C_APS_FSMCO_AFSM_PCIE));

    /* Auto enable WLAN: the chip clears APFM_ONMAC when done */
    RTW_Write16(R92C_APS_FSMCO, RTW_Read16(R92C_APS_FSMCO) | R92C_APS_FSMCO_APFM_ONMAC);
    if (!wait32(R92C_APS_FSMCO, R92C_APS_FSMCO_APFM_ONMAC, 0, 500))
        return rtw_fail(rtw_io_err ? "USB error at power-on" : "timeout waiting for MAC auto ON");

    /* Enable LDO normal mode */
    RTW_Write8(R92C_LPLDO_CTRL, RTW_Read8(R92C_LPLDO_CTRL) & (uint8_t)~0x10);

    /* Enable MAC DMA/WMAC/SCHEDULE/SEC blocks */
    RTW_Write16(R92C_CR, 0);
    reg = RTW_Read16(R92C_CR);
    reg |= R92C_CR_HCI_TXDMA_EN | R92C_CR_HCI_RXDMA_EN | R92C_CR_TXDMA_EN | R92C_CR_RXDMA_EN |
           R92C_CR_PROTOCOL_EN | R92C_CR_SCHEDULE_EN | R92C_CR_ENSEC | R92C_CR_CALTMR_EN;
    RTW_Write16(R92C_CR, reg);

    return rtw_io_err ? rtw_fail("USB error at power-on") : 1;
}

static uint8_t llt_write(uint32_t addr, uint32_t data)
{
    RTW_Write32(R92C_LLT_INIT, SM(R92C_LLT_INIT_OP, R92C_LLT_INIT_OP_WRITE) |
                SM(R92C_LLT_INIT_ADDR, addr) | SM(R92C_LLT_INIT_DATA, data));
    return wait32(R92C_LLT_INIT, R92C_LLT_INIT_OP_M,
                  SM(R92C_LLT_INIT_OP, R92C_LLT_INIT_OP_NO_ACTIVE), 100);
}

/* Link list of transmit buffer pages: [0, page_count] reserved, the rest a ring */
static uint8_t llt_init(uint32_t page_count)
{
    uint32_t i;

    for (i = 0; i < page_count; i++)
        if (!llt_write(i, i + 1))
            return 0;
    if (!llt_write(i, 0xff))                    /* end of list */
        return 0;
    for (++i; i < R88E_TXPKTBUF_COUNT - 1; i++)
        if (!llt_write(i, i + 1))
            return 0;
    return llt_write(i, page_count + 1);        /* last page back to the ring start */
}

uint8_t RTW_DmaInit(uint8_t ntx)
{
    const uint8_t boundary = R88E_TX_PAGE_COUNT + 1;
    uint32_t pagecnt = R88E_TX_PAGE_COUNT;
    uint8_t  hashq = 0, hasnq = 0, haslq = 0;
    uint16_t reg;

    rtw_io_err = 0;
    if (ntx < 1 || ntx > 3)
        return rtw_fail("stick has no usable bulk OUT endpoints");

    if (!llt_init(pagecnt))
        return rtw_fail(rtw_io_err ? "USB error in LLT set-up" : "LLT write timeout");

    /* Transmit queues to USB endpoints */
    switch (ntx)
    {
    case 3:
        haslq = 1;
        pagecnt -= R88E_LQ_NPAGES;
        /* fall through */
    case 2:
        hasnq = 1;
        pagecnt -= R88E_NQ_NPAGES;
        /* fall through */
    default:
        hashq = 1;
        pagecnt -= R88E_HQ_NPAGES;
        break;
    }

    /* Pages for the normal, public, high and low priority queues */
    RTW_Write8(R92C_RQPN_NPQ, hasnq ? R88E_NQ_NPAGES : 0u);
    RTW_Write32(R92C_RQPN, SM(R92C_RQPN_PUBQ, pagecnt) |
                SM(R92C_RQPN_HPQ, hashq ? R88E_HQ_NPAGES : 0u) |
                SM(R92C_RQPN_LPQ, haslq ? R88E_LQ_NPAGES : 0u) | R92C_RQPN_LD);

    RTW_Write8(R92C_TXPKTBUF_BCNQ_BDNY, boundary);
    RTW_Write8(R92C_TXPKTBUF_MGQ_BDNY, boundary);
    RTW_Write8(R92C_TXPKTBUF_WMAC_LBK_BF_HD, boundary);
    RTW_Write8(R92C_TRXFF_BNDY, boundary);
    RTW_Write8(R92C_TDECTRL + 1, boundary);

    /* Queue to USB pipe mapping */
    reg = RTW_Read16(R92C_TRXDMA_CTRL) & (uint16_t)~R92C_TRXDMA_CTRL_QMAP_M;
    if (haslq)
        reg |= R92C_TRXDMA_CTRL_QMAP_3EP;
    else if (hasnq)
        reg |= R92C_TRXDMA_CTRL_QMAP_HQ_NQ;
    else
        reg |= R92C_TRXDMA_CTRL_QMAP_HQ;
    RTW_Write16(R92C_TRXDMA_CTRL, reg);

    /* Receive buffer boundary and 128-byte transmit/receive pages */
    RTW_Write16(R92C_TRXFF_BNDY + 2, R88E_MAX_RX_DMA_SIZE - 1);
    RTW_Write8(R92C_PBP, SM(R92C_PBP_PSRX, R92C_PBP_128) | SM(R92C_PBP_PSTX, R92C_PBP_128));

    /* Receive descriptors carry 4 x 8 bytes of PHY status (rtwn_init) */
    RTW_Write8(R92C_RX_DRVINFO_SZ, 4);

    return rtw_io_err ? rtw_fail("USB error in buffer set-up") : 1;
}

/* ------------------------------------------------------------------ firmware */

static void fw_reset(void)
{
    /* Reset MCU IO wrapper */
    RTW_Write8(R92C_RSV_CTRL, RTW_Read8(R92C_RSV_CTRL) & (uint8_t)~R92C_RSV_CTRL_WLOCK_00);
    RTW_Write16(R92C_RSV_CTRL, RTW_Read16(R92C_RSV_CTRL) & (uint16_t)~R88E_RSV_CTRL_MCU_RST);
    RTW_Write16(R92C_SYS_FUNC_EN, RTW_Read16(R92C_SYS_FUNC_EN) & (uint16_t)~R92C_SYS_FUNC_EN_CPUEN);

    /* Enable MCU IO wrapper */
    RTW_Write8(R92C_RSV_CTRL, RTW_Read8(R92C_RSV_CTRL) & (uint8_t)~R92C_RSV_CTRL_WLOCK_00);
    RTW_Write16(R92C_RSV_CTRL, RTW_Read16(R92C_RSV_CTRL) | R88E_RSV_CTRL_MCU_RST);
    RTW_Write16(R92C_SYS_FUNC_EN, RTW_Read16(R92C_SYS_FUNC_EN) | R92C_SYS_FUNC_EN_CPUEN);
}

/* One 4 KB page into the download window: 196-byte writes, then 4, then 1 */
static uint8_t fw_loadpage(int page, const uint8_t *buf, int len)
{
    uint32_t reg = RTW_Read32(R92C_MCUFWDL);
    uint16_t off = R92C_FW_START_ADDR;
    int      mlen;

    RTW_Write32(R92C_MCUFWDL, RW(reg, R92C_MCUFWDL_PAGE, (uint32_t)page));
    while (len > 0 && !rtw_io_err)
    {
        mlen = (len > 196) ? 196 : (len > 4) ? 4 : 1;
        wr(off, buf, (uint16_t)mlen);
        off = (uint16_t)(off + mlen);
        buf += mlen;
        len -= mlen;
    }
    return !rtw_io_err;
}

uint8_t RTW_LoadFirmware(RTW_INFO *info, void (*progress)(uint16_t done, uint16_t total))
{
    const uint8_t *ptr = rtl8188eu_fw;
    int      len = rtl8188eu_fw_size, page, mlen;
    uint16_t sig = (uint16_t)(ptr[0] | (ptr[1] << 8));
    uint32_t reg;

    rtw_io_err = 0;
    if ((sig >> 4) != 0x88e)
        return rtw_fail("firmware image is not for the RTL8188E");
    info->fw_version    = (uint16_t)(ptr[4] | (ptr[5] << 8));
    info->fw_subversion = (uint16_t)(ptr[6] | (ptr[7] << 8));
    ptr += R92C_FW_HDR_SIZE;
    len -= R92C_FW_HDR_SIZE;

    if (RTW_Read8(R92C_MCUFWDL) & R92C_MCUFWDL_RAM_DL_SEL)
    {
        RTW_Write8(R92C_MCUFWDL, 0);
        fw_reset();
    }

    /* Enable FW download, reset the FWDL checksum */
    RTW_Write8(R92C_MCUFWDL, RTW_Read8(R92C_MCUFWDL) | R92C_MCUFWDL_EN);
    RTW_Write32(R92C_MCUFWDL, RTW_Read32(R92C_MCUFWDL) & ~R92C_MCUFWDL_ROM_DLEN);
    RTW_Write8(R92C_MCUFWDL, RTW_Read8(R92C_MCUFWDL) | R92C_MCUFWDL_CHKSUM_RPT);
    Delay_us(50);

    for (page = 0; len > 0; page++)
    {
        mlen = (len > R92C_FW_PAGE_SIZE) ? R92C_FW_PAGE_SIZE : len;
        if (!fw_loadpage(page, ptr, mlen))
            return rtw_fail("USB error loading the firmware");
        ptr += mlen;
        len -= mlen;
        if (progress)
            progress((uint16_t)(rtl8188eu_fw_size - R92C_FW_HDR_SIZE - len),
                     (uint16_t)(rtl8188eu_fw_size - R92C_FW_HDR_SIZE));
    }

    /* The chip sets CHKSUM_RPT when the image checks out */
    if (!wait32(R92C_MCUFWDL, R92C_MCUFWDL_CHKSUM_RPT, R92C_MCUFWDL_CHKSUM_RPT, 500))
        return rtw_fail(rtw_io_err ? "USB error after the download" : "firmware checksum timeout");

    /* Disable FW download, start the 8051 */
    RTW_Write8(R92C_MCUFWDL, RTW_Read8(R92C_MCUFWDL) & (uint8_t)~R92C_MCUFWDL_EN);
    RTW_Write8(R92C_MCUFWDL + 1, 0);
    reg = RTW_Read32(R92C_MCUFWDL);
    RTW_Write32(R92C_MCUFWDL, (reg & ~R92C_MCUFWDL_WINTINI_RDY) | R92C_MCUFWDL_RDY);
    fw_reset();

    if (!wait32(R92C_MCUFWDL, R92C_MCUFWDL_WINTINI_RDY, R92C_MCUFWDL_WINTINI_RDY, 1000))
        return rtw_fail(rtw_io_err ? "USB error starting the firmware" : "firmware did not start");
    return 1;
}

/* ------------------------------------------------------------------ LED */

void RTW_SetLed(uint8_t on)
{
    uint8_t reg = RTW_Read8(R92C_LEDCFG2) & 0xf0;

    RTW_Write8(R92C_LEDCFG2, reg | R92C_LEDCFG2_EN);
    if (!on)
    {
        reg = RTW_Read8(R92C_LEDCFG2) & 0x90;
        RTW_Write8(R92C_LEDCFG2, reg | R92C_LEDCFG0_DIS);
        RTW_Write8(R92C_MAC_PINMUX_CFG, RTW_Read8(R92C_MAC_PINMUX_CFG) & 0xfe);
    }
}

/* ============================================================================
 * RTL8188EU MAC, baseband, AGC and RF initial values
 *
 * Unchanged from OpenBSD sys/dev/ic/r92creg.h (rtl8188eu_mac, rtl8188eu_bb_*,
 * rtl8188eu_agc_vals, rtl8188eu_rf_*), regrouped as register/value pairs.
 * ========================================================================== */

/* MAC registers, byte writes */
const RTW_REG8 rtw_mac_init[RTW_MAC_INIT_COUNT] =
{
    { 0x026, 0x41 }, { 0x027, 0x35 }, { 0x040, 0x00 }, { 0x428, 0x0a },
    { 0x429, 0x10 }, { 0x430, 0x00 }, { 0x431, 0x01 }, { 0x432, 0x02 },
    { 0x433, 0x04 }, { 0x434, 0x05 }, { 0x435, 0x06 }, { 0x436, 0x07 },
    { 0x437, 0x08 }, { 0x438, 0x00 }, { 0x439, 0x00 }, { 0x43a, 0x01 },
    { 0x43b, 0x02 }, { 0x43c, 0x04 }, { 0x43d, 0x05 }, { 0x43e, 0x06 },
    { 0x43f, 0x07 }, { 0x440, 0x5d }, { 0x441, 0x01 }, { 0x442, 0x00 },
    { 0x444, 0x15 }, { 0x445, 0xf0 }, { 0x446, 0x0f }, { 0x447, 0x00 },
    { 0x458, 0x41 }, { 0x459, 0xa8 }, { 0x45a, 0x72 }, { 0x45b, 0xb9 },
    { 0x460, 0x66 }, { 0x461, 0x66 }, { 0x480, 0x08 }, { 0x4c8, 0xff },
    { 0x4c9, 0x08 }, { 0x4cc, 0xff }, { 0x4cd, 0xff }, { 0x4ce, 0x01 },
    { 0x4d3, 0x01 }, { 0x500, 0x26 }, { 0x501, 0xa2 }, { 0x502, 0x2f },
    { 0x503, 0x00 }, { 0x504, 0x28 }, { 0x505, 0xa3 }, { 0x506, 0x5e },
    { 0x507, 0x00 }, { 0x508, 0x2b }, { 0x509, 0xa4 }, { 0x50a, 0x5e },
    { 0x50b, 0x00 }, { 0x50c, 0x4f }, { 0x50d, 0xa4 }, { 0x50e, 0x00 },
    { 0x50f, 0x00 }, { 0x512, 0x1c }, { 0x514, 0x0a }, { 0x516, 0x0a },
    { 0x525, 0x4f }, { 0x550, 0x10 }, { 0x551, 0x10 }, { 0x559, 0x02 },
    { 0x55d, 0xff }, { 0x605, 0x30 }, { 0x608, 0x0e }, { 0x609, 0x2a },
    { 0x620, 0xff }, { 0x621, 0xff }, { 0x622, 0xff }, { 0x623, 0xff },
    { 0x624, 0xff }, { 0x625, 0xff }, { 0x626, 0xff }, { 0x627, 0xff },
    { 0x652, 0x20 }, { 0x63c, 0x0a }, { 0x63d, 0x0a }, { 0x63e, 0x0e },
    { 0x63f, 0x0e }, { 0x640, 0x40 }, { 0x66e, 0x05 }, { 0x700, 0x21 },
    { 0x701, 0x43 }, { 0x702, 0x65 }, { 0x703, 0x87 }, { 0x708, 0x21 },
    { 0x709, 0x43 }, { 0x70a, 0x65 }, { 0x70b, 0x87 }
};

/* Baseband registers, 32-bit writes */
const RTW_REG32 rtw_bb_init[RTW_BB_INIT_COUNT] =
{
    { 0x800, 0x80040000 }, { 0x804, 0x00000003 }, { 0x808, 0x0000fc00 },
    { 0x80c, 0x0000000a }, { 0x810, 0x10001331 }, { 0x814, 0x020c3d10 },
    { 0x818, 0x02200385 }, { 0x81c, 0x00000000 }, { 0x820, 0x01000100 },
    { 0x824, 0x00390204 }, { 0x828, 0x00000000 }, { 0x82c, 0x00000000 },
    { 0x830, 0x00000000 }, { 0x834, 0x00000000 }, { 0x838, 0x00000000 },
    { 0x83c, 0x00000000 }, { 0x840, 0x00010000 }, { 0x844, 0x00000000 },
    { 0x848, 0x00000000 }, { 0x84c, 0x00000000 }, { 0x850, 0x00000000 },
    { 0x854, 0x00000000 }, { 0x858, 0x569a11a9 }, { 0x85c, 0x01000014 },
    { 0x860, 0x66f60110 }, { 0x864, 0x061f0649 }, { 0x868, 0x00000000 },
    { 0x86c, 0x27272700 }, { 0x870, 0x07000760 }, { 0x874, 0x25004000 },
    { 0x878, 0x00000808 }, { 0x87c, 0x00000000 }, { 0x880, 0xb0000c1c },
    { 0x884, 0x00000001 }, { 0x888, 0x00000000 }, { 0x88c, 0xccc000c0 },
    { 0x890, 0x00000800 }, { 0x894, 0xfffffffe }, { 0x898, 0x40302010 },
    { 0x89c, 0x00706050 }, { 0x900, 0x00000000 }, { 0x904, 0x00000023 },
    { 0x908, 0x00000000 }, { 0x90c, 0x81121111 }, { 0x910, 0x00000002 },
    { 0x914, 0x00000201 }, { 0xa00, 0x00d047c8 }, { 0xa04, 0x80ff000c },
    { 0xa08, 0x8c838300 }, { 0xa0c, 0x2e7f120f }, { 0xa10, 0x9500bb78 },
    { 0xa14, 0x1114d028 }, { 0xa18, 0x00881117 }, { 0xa1c, 0x89140f00 },
    { 0xa20, 0x1a1b0000 }, { 0xa24, 0x090e1317 }, { 0xa28, 0x00000204 },
    { 0xa2c, 0x00d30000 }, { 0xa70, 0x101fbf00 }, { 0xa74, 0x00000007 },
    { 0xa78, 0x00000900 }, { 0xa7c, 0x225b0606 }, { 0xa80, 0x218075b1 },
    { 0xb2c, 0x80000000 }, { 0xc00, 0x48071d40 }, { 0xc04, 0x03a05611 },
    { 0xc08, 0x000000e4 }, { 0xc0c, 0x6c6c6c6c }, { 0xc10, 0x08800000 },
    { 0xc14, 0x40000100 }, { 0xc18, 0x08800000 }, { 0xc1c, 0x40000100 },
    { 0xc20, 0x00000000 }, { 0xc24, 0x00000000 }, { 0xc28, 0x00000000 },
    { 0xc2c, 0x00000000 }, { 0xc30, 0x69e9ac47 }, { 0xc34, 0x469652af },
    { 0xc38, 0x49795994 }, { 0xc3c, 0x0a97971c }, { 0xc40, 0x1f7c403f },
    { 0xc44, 0x000100b7 }, { 0xc48, 0xec020107 }, { 0xc4c, 0x007f037f },
    { 0xc50, 0x69553420 }, { 0xc54, 0x43bc0094 }, { 0xc58, 0x00013169 },
    { 0xc5c, 0x00250492 }, { 0xc60, 0x00000000 }, { 0xc64, 0x7112848b },
    { 0xc68, 0x47c00bff }, { 0xc6c, 0x00000036 }, { 0xc70, 0x2c7f000d },
    { 0xc74, 0x020610db }, { 0xc78, 0x0000001f }, { 0xc7c, 0x00b91612 },
    { 0xc80, 0x390000e4 }, { 0xc84, 0x20f60000 }, { 0xc88, 0x40000100 },
    { 0xc8c, 0x20200000 }, { 0xc90, 0x00091521 }, { 0xc94, 0x00000000 },
    { 0xc98, 0x00121820 }, { 0xc9c, 0x00007f7f }, { 0xca0, 0x00000000 },
    { 0xca4, 0x000300a0 }, { 0xca8, 0x00000000 }, { 0xcac, 0x00000000 },
    { 0xcb0, 0x00000000 }, { 0xcb4, 0x00000000 }, { 0xcb8, 0x00000000 },
    { 0xcbc, 0x28000000 }, { 0xcc0, 0x00000000 }, { 0xcc4, 0x00000000 },
    { 0xcc8, 0x00000000 }, { 0xccc, 0x00000000 }, { 0xcd0, 0x00000000 },
    { 0xcd4, 0x00000000 }, { 0xcd8, 0x64b22427 }, { 0xcdc, 0x00766932 },
    { 0xce0, 0x00222222 }, { 0xce4, 0x00000000 }, { 0xce8, 0x37644302 },
    { 0xcec, 0x2f97d40c }, { 0xd00, 0x00000740 }, { 0xd04, 0x00020401 },
    { 0xd08, 0x0000907f }, { 0xd0c, 0x20010201 }, { 0xd10, 0xa0633333 },
    { 0xd14, 0x3333bc43 }, { 0xd18, 0x7a8f5b6f }, { 0xd2c, 0xcc979975 },
    { 0xd30, 0x00000000 }, { 0xd34, 0x80608000 }, { 0xd38, 0x00000000 },
    { 0xd3c, 0x00127353 }, { 0xd40, 0x00000000 }, { 0xd44, 0x00000000 },
    { 0xd48, 0x00000000 }, { 0xd4c, 0x00000000 }, { 0xd50, 0x6437140a },
    { 0xd54, 0x00000000 }, { 0xd58, 0x00000282 }, { 0xd5c, 0x30032064 },
    { 0xd60, 0x4653de68 }, { 0xd64, 0x04518a3c }, { 0xd68, 0x00002101 },
    { 0xd6c, 0x2a201c16 }, { 0xd70, 0x1812362e }, { 0xd74, 0x322c2220 },
    { 0xd78, 0x000e3c24 }, { 0xe00, 0x2d2d2d2d }, { 0xe04, 0x2d2d2d2d },
    { 0xe08, 0x0390272d }, { 0xe10, 0x2d2d2d2d }, { 0xe14, 0x2d2d2d2d },
    { 0xe18, 0x2d2d2d2d }, { 0xe1c, 0x2d2d2d2d }, { 0xe28, 0x00000000 },
    { 0xe30, 0x1000dc1f }, { 0xe34, 0x10008c1f }, { 0xe38, 0x02140102 },
    { 0xe3c, 0x681604c2 }, { 0xe40, 0x01007c00 }, { 0xe44, 0x01004800 },
    { 0xe48, 0xfb000000 }, { 0xe4c, 0x000028d1 }, { 0xe50, 0x1000dc1f },
    { 0xe54, 0x10008c1f }, { 0xe58, 0x02140102 }, { 0xe5c, 0x28160d05 },
    { 0xe60, 0x00000008 }, { 0xe68, 0x001b25a4 }, { 0xe6c, 0x00c00014 },
    { 0xe70, 0x00c00014 }, { 0xe74, 0x01000014 }, { 0xe78, 0x01000014 },
    { 0xe7c, 0x01000014 }, { 0xe80, 0x01000014 }, { 0xe84, 0x00c00014 },
    { 0xe88, 0x01000014 }, { 0xe8c, 0x00c00014 }, { 0xed0, 0x00c00014 },
    { 0xed4, 0x00c00014 }, { 0xed8, 0x00c00014 }, { 0xedc, 0x00000014 },
    { 0xee0, 0x00000014 }, { 0xee8, 0x21555448 }, { 0xeec, 0x01c00014 },
    { 0xf14, 0x00000003 }, { 0xf4c, 0x00000000 }, { 0xf00, 0x00000300 }
};

/* AGC table, written one entry at a time to OFDM0_AGCRSSITABLE */
const uint32_t rtw_agc_init[RTW_AGC_INIT_COUNT] =
{
    0xfb000001, 0xfb010001, 0xfb020001, 0xfb030001, 0xfb040001,
    0xfb050001, 0xfa060001, 0xf9070001, 0xf8080001, 0xf7090001,
    0xf60a0001, 0xf50b0001, 0xf40c0001, 0xf30d0001, 0xf20e0001,
    0xf10f0001, 0xf0100001, 0xef110001, 0xee120001, 0xed130001,
    0xec140001, 0xeb150001, 0xea160001, 0xe9170001, 0xe8180001,
    0xe7190001, 0xe61a0001, 0xe51b0001, 0xe41c0001, 0xe31d0001,
    0xe21e0001, 0xe11f0001, 0x8a200001, 0x89210001, 0x88220001,
    0x87230001, 0x86240001, 0x85250001, 0x84260001, 0x83270001,
    0x82280001, 0x6b290001, 0x6a2a0001, 0x692b0001, 0x682c0001,
    0x672d0001, 0x662e0001, 0x652f0001, 0x64300001, 0x63310001,
    0x62320001, 0x61330001, 0x46340001, 0x45350001, 0x44360001,
    0x43370001, 0x42380001, 0x41390001, 0x403a0001, 0x403b0001,
    0x403c0001, 0x403d0001, 0x403e0001, 0x403f0001, 0xfb400001,
    0xfb410001, 0xfb420001, 0xfb430001, 0xfb440001, 0xfb450001,
    0xfb460001, 0xfb470001, 0xfb480001, 0xfa490001, 0xf94a0001,
    0xf84b0001, 0xf74c0001, 0xf64d0001, 0xf54e0001, 0xf44f0001,
    0xf3500001, 0xf2510001, 0xf1520001, 0xf0530001, 0xef540001,
    0xee550001, 0xed560001, 0xec570001, 0xeb580001, 0xea590001,
    0xe95a0001, 0xe85b0001, 0xe75c0001, 0xe65d0001, 0xe55e0001,
    0xe45f0001, 0xe3600001, 0xe2610001, 0xc3620001, 0xc2630001,
    0xc1640001, 0x8b650001, 0x8a660001, 0x89670001, 0x88680001,
    0x87690001, 0x866a0001, 0x856b0001, 0x846c0001, 0x676d0001,
    0x666e0001, 0x656f0001, 0x64700001, 0x63710001, 0x62720001,
    0x61730001, 0x60740001, 0x46750001, 0x45760001, 0x44770001,
    0x43780001, 0x42790001, 0x417a0001, 0x407b0001, 0x407c0001,
    0x407d0001, 0x407e0001, 0x407f0001
};

/* RF registers (20 bits) of chain 0; register 0xfe is a 50 ms pause */
const RTW_REG32 rtw_rf_init[RTW_RF_INIT_COUNT] =
{
    { 0x00, 0x30000 }, { 0x08, 0x84000 }, { 0x18, 0x00407 }, { 0x19, 0x00012 },
    { 0x1e, 0x80009 }, { 0x1f, 0x00880 }, { 0x2f, 0x1a060 }, { 0x3f, 0x00000 },
    { 0x42, 0x060c0 }, { 0x57, 0xd0000 }, { 0x58, 0xbe180 }, { 0x67, 0x01552 },
    { 0x83, 0x00000 }, { 0xb0, 0xff8fc }, { 0xb1, 0x54400 }, { 0xb2, 0xccc19 },
    { 0xb4, 0x43003 }, { 0xb6, 0x4953e }, { 0xb7, 0x1c718 }, { 0xb8, 0x060ff },
    { 0xb9, 0x80001 }, { 0xba, 0x40000 }, { 0xbb, 0x00400 }, { 0xbf, 0xc0000 },
    { 0xc2, 0x02400 }, { 0xc3, 0x00009 }, { 0xc4, 0x40c91 }, { 0xc5, 0x99999 },
    { 0xc6, 0x000a3 }, { 0xc7, 0x88820 }, { 0xc8, 0x76c06 }, { 0xc9, 0x00000 },
    { 0xca, 0x80000 }, { 0xdf, 0x00180 }, { 0xef, 0x001a0 }, { 0x51, 0x6b27d },
    { 0x52, 0x7e49d }, { 0x53, 0x00073 }, { 0x56, 0x51ff3 }, { 0x35, 0x00086 },
    { 0x35, 0x00186 }, { 0x35, 0x00286 }, { 0x36, 0x01c25 }, { 0x36, 0x09c25 },
    { 0x36, 0x11c25 }, { 0x36, 0x19c25 }, { 0xb6, 0x48538 }, { 0x18, 0x00c07 },
    { 0x5a, 0x4bd00 }, { 0x19, 0x739d0 }, { 0x34, 0x0adf3 }, { 0x34, 0x09df0 },
    { 0x34, 0x08ded }, { 0x34, 0x07dea }, { 0x34, 0x06de7 }, { 0x34, 0x054ee },
    { 0x34, 0x044eb }, { 0x34, 0x034e8 }, { 0x34, 0x0246b }, { 0x34, 0x01468 },
    { 0x34, 0x0006d }, { 0x00, 0x30159 }, { 0x84, 0x68200 }, { 0x86, 0x000ce },
    { 0x87, 0x48a00 }, { 0x8e, 0x65540 }, { 0x8f, 0x88000 }, { 0xef, 0x020a0 },
    { 0x3b, 0xf02b0 }, { 0x3b, 0xef7b0 }, { 0x3b, 0xd4fb0 }, { 0x3b, 0xcf060 },
    { 0x3b, 0xb0090 }, { 0x3b, 0xa0080 }, { 0x3b, 0x90080 }, { 0x3b, 0x8f780 },
    { 0x3b, 0x722b0 }, { 0x3b, 0x6f7b0 }, { 0x3b, 0x54fb0 }, { 0x3b, 0x4f060 },
    { 0x3b, 0x30090 }, { 0x3b, 0x20080 }, { 0x3b, 0x10080 }, { 0x3b, 0x0f780 },
    { 0xef, 0x000a0 }, { 0x00, 0x10159 }, { 0x18, 0x0f407 }, { 0xfe, 0x00000 },
    { 0xfe, 0x00000 }, { 0x1f, 0x80003 }, { 0xfe, 0x00000 }, { 0xfe, 0x00000 },
    { 0x1e, 0x00001 }, { 0x1f, 0x80000 }, { 0x00, 0x33e60 }
};

/* ============================================================================
 * RTL8188EU radio set-up: MAC, baseband and RF
 * initialisation, LC calibration, channel and scan settings
 *
 * The order is rtwn_init() of OpenBSD sys/dev/ic/rtwn.c for a USB RTL8188E,
 * after the firmware load: MAC registers, urtwn_mac_init, urtwn_bb_init,
 * rtwn_rf_init, LC calibration, channel. Then the transmit power from the
 * efuse (rtwn_r88e_get_txpower, rtwn_write_txpower) and the link settings
 * of the RUN state (rtwn_newstate, rtwn_r88e_ra_init). Not here: IQ
 * calibration. LC calibration waits 100 ms as FreeBSD's r92c_lc_calib does.
 * ========================================================================== */

static uint32_t rf_chnlbw;                      /* RF CHNLBW after the RF init */

/* ------------------------------------------------------------------ BB / RF access */

static uint32_t bb_read(uint16_t addr)
{
    return RTW_Read32(addr);
}

static void bb_write(uint16_t addr, uint32_t val)
{
    RTW_Write32(addr, val);
}

void RTW_RfWrite(uint8_t addr, uint32_t val)
{
    bb_write(R92C_LSSI_PARAM(0), SM(R88E_LSSI_PARAM_ADDR, (uint32_t)addr) | SM(R92C_LSSI_PARAM_DATA, val));
    Delay_us(1);
}

uint32_t RTW_RfRead(uint8_t addr)
{
    uint32_t reg = bb_read(R92C_HSSI_PARAM2(0)), val;

    bb_write(R92C_HSSI_PARAM2(0), reg & ~R92C_HSSI_PARAM2_READ_EDGE);
    Delay_ms(1);
    bb_write(R92C_HSSI_PARAM2(0), RW(reg, R92C_HSSI_PARAM2_READ_ADDR, (uint32_t)addr) | R92C_HSSI_PARAM2_READ_EDGE);
    Delay_ms(1);

    if (bb_read(R92C_HSSI_PARAM1(0)) & R92C_HSSI_PARAM1_PI)
        val = bb_read(R92C_HSPI_READBACK(0));
    else
        val = bb_read(R92C_LSSI_READBACK(0));
    return MS(val, R92C_LSSI_READBACK_DATA);
}

/* ------------------------------------------------------------------ MAC */

/* SIFS and the 802.11g EDCA parameters, long slot (rtwn_edca_init) */
static void edca_init(void)
{
    static const struct { uint16_t reg; uint8_t ecwmin, ecwmax, aifsn, txop; } ac[4] =
    {
        { R92C_EDCA_BE_PARAM, 4, 10, 3,  0 },
        { R92C_EDCA_BK_PARAM, 4, 10, 7,  0 },
        { R92C_EDCA_VI_PARAM, 3,  4, 2, 94 },
        { R92C_EDCA_VO_PARAM, 2,  3, 2, 47 },
    };
    uint8_t i;

    RTW_Write16(R92C_SPEC_SIFS, 0x100a);
    RTW_Write16(R92C_MAC_SPEC_SIFS, 0x100a);
    RTW_Write16(R92C_SIFS_CCK, 0x100a);
    RTW_Write16(R92C_SIFS_OFDM, 0x100a);
    RTW_Write16(R92C_RESP_SIFS_CCK, 0x100a);
    RTW_Write16(R92C_RESP_SIFS_OFDM, 0x100a);

    for (i = 0; i < 4u; i++)                    /* AIFS = AIFSN x 20 us slot + 10 us SIFS */
        RTW_Write32(ac[i].reg, SM(R92C_EDCA_PARAM_TXOP, (uint32_t)ac[i].txop) |
                    SM(R92C_EDCA_PARAM_ECWMIN, (uint32_t)ac[i].ecwmin) |
                    SM(R92C_EDCA_PARAM_ECWMAX, (uint32_t)ac[i].ecwmax) |
                    SM(R92C_EDCA_PARAM_AIFS, ac[i].aifsn * 20u + 10u));
    RTW_Write8(R92C_ACMHWCTRL, R92C_ACMHW_HWEN);
    RTW_Write32(R92C_EDCA_RANDOM_GEN, Delay_GetTicks());
}

/* rtwn_init, from the interrupt set-up to the beacon parameters */
static void mac_setup(const uint8_t mac[6])
{
    uint8_t i;

    /* Interrupt reports come through the bulk IN pipe */
    RTW_Write32(R88E_HISR, 0xffffffffu);
    RTW_Write32(R88E_HIMR, R88E_HIMR_CPWM | R88E_HIMR_CPWM2 | R88E_HIMR_TBDER | R88E_HIMR_PSTIMEOUT);
    RTW_Write32(R88E_HIMRE, R88E_HIMRE_RXFOVW | R88E_HIMRE_TXFOVW | R88E_HIMRE_RXERR | R88E_HIMRE_TXERR);
    RTW_Write8(R92C_USB_SPECIAL_OPTION,
               (uint8_t)(RTW_Read8(R92C_USB_SPECIAL_OPTION) | R92C_USB_SPECIAL_OPTION_INT_BULK_SEL));

    for (i = 0; i < 6u; i++)
        RTW_Write8((uint16_t)(R92C_MACID + i), mac[i]);
    RTW_Write8(R92C_MSR, (uint8_t)((RTW_Read8(R92C_MSR) & ~R92C_MSR_NETTYPE_MASK) | R92C_MSR_NETTYPE_NOLINK));

    /* Receive filter (rtwn_rxfilter_init) */
    RTW_Write32(R92C_RCR, R92C_RCR_AAP | R92C_RCR_APM | R92C_RCR_AM | R92C_RCR_AB | R92C_RCR_APP_ICV |
                R92C_RCR_AMF | R92C_RCR_HTC_LOC_CTRL | R92C_RCR_APP_MIC | R92C_RCR_APP_PHYSTS);
    RTW_Write32(R92C_MAR, 0xffffffffu);         /* all multicast frames */
    RTW_Write32(R92C_MAR + 4u, 0xffffffffu);
    RTW_Write16(R92C_RXFLTMAP0, 0xffff);        /* all management frames */
    RTW_Write16(R92C_RXFLTMAP1, 0x0000);        /* no control frames */
    RTW_Write16(R92C_RXFLTMAP2, 0xffff);        /* all data frames */

    RTW_Write32(R92C_RRSR, RW(RTW_Read32(R92C_RRSR), R92C_RRSR_RATE_BITMAP, R92C_RRSR_RATE_CCK_ONLY_1M));
    RTW_Write16(R92C_RL, SM(R92C_RL_SRL, 0x30u) | SM(R92C_RL_LRL, 0x30u));
    edca_init();
    RTW_Write8(R92C_FWHW_TXQ_CTRL, (uint8_t)(RTW_Read8(R92C_FWHW_TXQ_CTRL) | R92C_FWHW_TXQ_CTRL_AMPDU_RTY_NEW));
    RTW_Write8(R92C_ACKTO, 0x40);

    /* USB aggregation (urtwn_aggr_init): one descriptor per transmit, receive aggregation on */
    RTW_Write32(R92C_TDECTRL, RW(RTW_Read32(R92C_TDECTRL), R92C_TDECTRL_BLK_DESC_NUM, 1u));
    RTW_Write8(R92C_TRXDMA_CTRL, (uint8_t)(RTW_Read8(R92C_TRXDMA_CTRL) | R92C_TRXDMA_CTRL_RXDMA_AGG_EN));
    RTW_Write8(R92C_RXDMA_AGG_PG_TH, 48);
    RTW_Write8(R92C_RXDMA_AGG_PG_TH + 1u, 4);
    RTW_Write32(R92C_TXDMA_OFFSET_CHK, RTW_Read32(R92C_TXDMA_OFFSET_CHK) | R92C_TXDMA_OFFSET_CHK_DROP_DATA_EN);

    /* Beacon parameters */
    RTW_Write16(R92C_BCN_CTRL, (R92C_BCN_CTRL_DIS_TSF_UDT0 << 8) | R92C_BCN_CTRL_DIS_TSF_UDT0);
    RTW_Write16(R92C_TBTT_PROHIBIT, 0x6404);
    RTW_Write8(R92C_DRVERLYINT, R92C_DRVERLYINT_INIT_TIME);
    RTW_Write8(R92C_BCNDMATIM, R92C_BCNDMATIM_INIT_TIME);
    RTW_Write16(R92C_BCNTCFG, 0x660f);
}

/* urtwn_mac_init */
static void mac_init(void)
{
    uint16_t i;

    for (i = 0; i < RTW_MAC_INIT_COUNT; i++)
        RTW_Write8(rtw_mac_init[i].reg, rtw_mac_init[i].val);
    RTW_Write8(R92C_MAX_AGGR_NUM, 0x07);
}

/* ------------------------------------------------------------------ baseband, RF */

/* urtwn_bb_init; returns 1 if the CCK high-power flag is set */
static uint8_t bb_init(uint8_t xtal)
{
    uint16_t i;

    RTW_Write16(R92C_SYS_FUNC_EN, (uint16_t)(RTW_Read16(R92C_SYS_FUNC_EN) | R92C_SYS_FUNC_EN_BBRSTB |
                                             R92C_SYS_FUNC_EN_BB_GLB_RST | R92C_SYS_FUNC_EN_DIO_RF));
    RTW_Write8(R92C_RF_CTRL, R92C_RF_CTRL_EN | R92C_RF_CTRL_RSTB | R92C_RF_CTRL_SDMRSTB);
    RTW_Write8(R92C_SYS_FUNC_EN, R92C_SYS_FUNC_EN_USBA | R92C_SYS_FUNC_EN_USBD |
                                 R92C_SYS_FUNC_EN_BB_GLB_RST | R92C_SYS_FUNC_EN_BBRSTB);

    for (i = 0; i < RTW_BB_INIT_COUNT; i++)
    {
        bb_write(rtw_bb_init[i].reg, rtw_bb_init[i].val);
        Delay_us(1);
    }
    for (i = 0; i < RTW_AGC_INIT_COUNT; i++)
    {
        bb_write(R92C_OFDM0_AGCRSSITABLE, rtw_agc_init[i]);
        Delay_us(1);
    }
    bb_write(R92C_OFDM0_AGCCORE1(0), 0x69553422u);
    Delay_us(1);
    bb_write(R92C_OFDM0_AGCCORE1(0), 0x69553420u);
    Delay_us(1);

    /* Crystal load from the efuse; 0xff (not set) gets Realtek's default 0x20 */
    xtal = (xtal == 0xffu) ? 0x20u : (uint8_t)(xtal & 0x3fu);
    bb_write(R92C_AFE_XTAL_CTRL, RW(bb_read(R92C_AFE_XTAL_CTRL), R92C_AFE_XTAL_CTRL_ADDR,
                                    (uint32_t)xtal | ((uint32_t)xtal << 6)));

    return (bb_read(R92C_HSSI_PARAM2(0)) & R92C_HSSI_PARAM2_CCK_HIPWR) != 0u;
}

/* rtwn_rf_init for the one chain of the RTL8188E */
static void rf_init(void)
{
    uint32_t reg, type;
    uint16_t i;

    type = bb_read(R92C_FPGA0_RFIFACESW(0)) & 0x10u;        /* RF_ENV control type */

    reg = bb_read(R92C_FPGA0_RFIFACEOE(0));                 /* RF_ENV enable */
    bb_write(R92C_FPGA0_RFIFACEOE(0), reg | 0x100000u);
    Delay_us(50);
    reg = bb_read(R92C_FPGA0_RFIFACEOE(0));                 /* RF_ENV output high */
    bb_write(R92C_FPGA0_RFIFACEOE(0), reg | 0x10u);
    Delay_us(50);
    reg = bb_read(R92C_HSSI_PARAM2(0));                     /* RF address and data lengths */
    bb_write(R92C_HSSI_PARAM2(0), reg & ~R92C_HSSI_PARAM2_ADDR_LENGTH);
    Delay_us(50);
    reg = bb_read(R92C_HSSI_PARAM2(0));
    bb_write(R92C_HSSI_PARAM2(0), reg & ~R92C_HSSI_PARAM2_DATA_LENGTH);
    Delay_us(50);

    for (i = 0; i < RTW_RF_INIT_COUNT; i++)
    {
        if (rtw_rf_init[i].reg == 0xfeu)
        {
            Delay_ms(50);
            continue;
        }
        RTW_RfWrite((uint8_t)rtw_rf_init[i].reg, rtw_rf_init[i].val);
        Delay_us(5);
    }

    reg = bb_read(R92C_FPGA0_RFIFACESW(0));                 /* restore the control type */
    reg &= ~0x10u | type;
    bb_write(R92C_FPGA0_RFIFACESW(0), reg);

    rf_chnlbw = RTW_RfRead(R92C_RF_CHNLBW);
}

/* 20 MHz channel 1..14 (rtwn_set_chan without the transmit power) */
static void set_channel(uint8_t chan)
{
    RTW_Write8(R92C_BWOPMODE, (uint8_t)(RTW_Read8(R92C_BWOPMODE) | R92C_BWOPMODE_20MHZ));
    bb_write(R92C_FPGA0_RFMOD, bb_read(R92C_FPGA0_RFMOD) & ~R92C_RFMOD_40MHZ);
    bb_write(R92C_FPGA1_RFMOD, bb_read(R92C_FPGA1_RFMOD) & ~R92C_RFMOD_40MHZ);
    RTW_RfWrite(R92C_RF_CHNLBW, (rf_chnlbw & ~0xfffu) | chan | R88E_RF_CHNLBW_BW20);
}

/* rtwn_lc_calib */
static void lc_calib(void)
{
    uint32_t rf_ac = 0;
    uint8_t  txmode = RTW_Read8(R92C_OFDM1_LSTF + 3u);

    if (txmode & 0x70u)
    {
        RTW_Write8(R92C_OFDM1_LSTF + 3u, (uint8_t)(txmode & ~0x70u));   /* continuous transmit off */
        rf_ac = RTW_RfRead(R92C_RF_AC);
        RTW_RfWrite(R92C_RF_AC, RW(rf_ac, R92C_RF_AC_MODE, R92C_RF_AC_MODE_STANDBY));
    }
    else
        RTW_Write8(R92C_TXPAUSE, R92C_TXPAUSE_ALL);

    RTW_RfWrite(R92C_RF_CHNLBW, RTW_RfRead(R92C_RF_CHNLBW) | R92C_RF_CHNLBW_LCSTART);
    Delay_ms(100);

    if (txmode & 0x70u)
    {
        RTW_Write8(R92C_OFDM1_LSTF + 3u, txmode);
        RTW_RfWrite(R92C_RF_AC, rf_ac);
    }
    else
        RTW_Write8(R92C_TXPAUSE, 0x00);
}

/* ------------------------------------------------------------------ API */

uint8_t RTW_RadioInit(RTW_INFO *info)
{
    rtw_io_err = 0;

    mac_setup(info->mac);
    mac_init();
    info->cck_hipwr = bb_init(info->xtal);
    rf_init();
    info->rf_chnlbw = rf_chnlbw;

    RTW_Write16(R92C_CR, (uint16_t)(RTW_Read16(R92C_CR) | R92C_CR_MACTXEN | R92C_CR_MACRXEN));
    bb_write(R92C_FPGA0_RFMOD, bb_read(R92C_FPGA0_RFMOD) | R92C_RFMOD_CCK_EN);
    bb_write(R92C_FPGA0_RFMOD, bb_read(R92C_FPGA0_RFMOD) | R92C_RFMOD_OFDM_EN);

    RTW_Write32(R92C_CAMCMD, R92C_CAMCMD_POLLING | R92C_CAMCMD_CLR);        /* empty key table */
    RTW_Write16(R92C_SECCFG, 0x0000);           /* no hardware crypto: CCMP is done in software */
    RTW_Write8(R92C_HWSEQ_CTRL, 0xff);                                       /* hardware sequence numbers */

    lc_calib();
    RTW_Write8(R92C_GPIO_MUXCFG, (uint8_t)(RTW_Read8(R92C_GPIO_MUXCFG) & ~R92C_GPIO_MUXCFG_ENBT));
    set_channel(1);
    RTW_Write8(R88E_TX_RPT_CTRL, (uint8_t)(RTW_Read8(R88E_TX_RPT_CTRL) | R88E_TX_RPT_CTRL_EN));

    if (rtw_io_err)
        return rtw_fail("USB error in the radio set-up");
    if (rf_chnlbw == 0u || rf_chnlbw == 0xfffffu)
        return rtw_fail("RF register read-back failed");
    return 1;
}

uint8_t RTW_SetChannel(uint8_t chan)
{
    rtw_io_err = 0;
    set_channel(chan);
    return rtw_io_err ? rtw_fail("USB error setting the channel") : 1;
}

/* Scan state of rtwn_newstate: beacons from any BSSID, scan gain, AC queues
 * paused; data frames are not passed up while scanning */
uint8_t RTW_ScanMode(void)
{
    rtw_io_err = 0;
    RTW_Write32(R92C_RCR, RTW_Read32(R92C_RCR) & ~(R92C_RCR_CBSSID_DATA | R92C_RCR_CBSSID_BCN));
    RTW_Write16(R92C_RXFLTMAP2, 0x0000);
    bb_write(R92C_OFDM0_AGCCORE1(0), RW(bb_read(R92C_OFDM0_AGCCORE1(0)), R92C_OFDM0_AGCCORE1_GAIN, 0x20u));
    RTW_Write8(R92C_TXPAUSE, (uint8_t)(RTW_Read8(R92C_TXPAUSE) | R92C_TXPAUSE_AC_VO | R92C_TXPAUSE_AC_VI |
                                       R92C_TXPAUSE_AC_BE | R92C_TXPAUSE_AC_BK));
    return rtw_io_err ? rtw_fail("USB error entering the scan mode") : 1;
}

/* ------------------------------------------------------------------ transmit power, link */

static uint8_t pwr_limit(uint8_t p)
{
    return (p > R92C_MAX_TX_PWR) ? (uint8_t)R92C_MAX_TX_PWR : p;
}

static uint8_t sign4(uint8_t v)                 /* 4-bit two's complement to 8 bits */
{
    return (v & 0x08u) ? (uint8_t)(v | 0xf0u) : v;
}

/* Per-rate power from the efuse: CCK by channel group (CCK2 9 steps lower),
 * OFDM = HT40 + the OFDM difference, HT20 MCS = HT40 + the HT20 difference */
uint8_t RTW_SetTxPower(const RTW_INFO *info, uint8_t chan)
{
    const uint8_t *pw = &info->rom[R88E_ROM_TXPWR];    /* CCK[6], HT40[5], differences */
    uint8_t group = (chan <= 2u) ? 0u : (chan <= 5u) ? 1u : (chan <= 8u) ? 2u :
                    (chan <= 11u) ? 3u : (chan <= 13u) ? 4u : 5u;
    uint8_t cck = pwr_limit(pw[group]);
    uint8_t cck2 = (pw[group] >= 9u) ? pwr_limit((uint8_t)(pw[group] - 9u)) : (uint8_t)R92C_MAX_TX_PWR;
    uint8_t ht = pw[6u + ((group == 5u) ? 4u : group)];
    uint8_t ofdm = pwr_limit((uint8_t)(ht + sign4(pw[11] & 0x0fu)));
    uint8_t mcs = pwr_limit((uint8_t)(ht + sign4((uint8_t)(pw[11] >> 4))));
    uint32_t o4 = ofdm * 0x01010101u, m4 = mcs * 0x01010101u;

    rtw_io_err = 0;
    bb_write(R92C_TXAGC_A_CCK1_MCS32, RW(bb_read(R92C_TXAGC_A_CCK1_MCS32), R92C_TXAGC_A_CCK1, (uint32_t)cck));
    bb_write(R92C_TXAGC_B_CCK11_A_CCK2_11,
             (bb_read(R92C_TXAGC_B_CCK11_A_CCK2_11) & 0x000000ffu) | SM(R92C_TXAGC_A_CCK2, (uint32_t)cck2) |
             SM(R92C_TXAGC_A_CCK55, (uint32_t)cck) | SM(R92C_TXAGC_A_CCK11, (uint32_t)cck));
    bb_write(R92C_TXAGC_RATE18_06, o4);
    bb_write(R92C_TXAGC_RATE54_24, o4);
    bb_write(R92C_TXAGC_MCS03_MCS00, m4);
    bb_write(R92C_TXAGC_MCS07_MCS04, m4);
    return rtw_io_err ? rtw_fail("USB error setting the transmit power") : 1;
}

void RTW_SetGain(uint8_t gain)
{
    bb_write(R92C_OFDM0_AGCCORE1(0), RW(bb_read(R92C_OFDM0_AGCCORE1(0)), R92C_OFDM0_AGCCORE1_GAIN, (uint32_t)gain));
}

void RTW_RxData(uint8_t on)
{
    RTW_Write16(R92C_RXFLTMAP2, on ? 0xffffu : 0x0000u);
}

/* Associated: infrastructure mode, BSSID, response rates, slot and preamble
 * from the capability, data frames on, queues running, only our BSS */
uint8_t RTW_SetLink(const uint8_t bssid[6], uint16_t beacon_int, uint16_t rates, uint8_t max_basic,
                    uint16_t capinfo)
{
    rtw_io_err = 0;
    RTW_Write8(R92C_MSR, (uint8_t)((RTW_Read8(R92C_MSR) & ~R92C_MSR_NETTYPE_MASK) | R92C_MSR_NETTYPE_INFRA));
    RTW_Write32(R92C_BSSID, (uint32_t)bssid[0] | ((uint32_t)bssid[1] << 8) | ((uint32_t)bssid[2] << 16) |
                            ((uint32_t)bssid[3] << 24));
    RTW_Write16(R92C_BSSID + 4u, (uint16_t)(bssid[4] | (bssid[5] << 8)));
    RTW_Write8(R92C_INIRTS_RATE_SEL, max_basic);
    RTW_Write32(R92C_RRSR, RW(RTW_Read32(R92C_RRSR), R92C_RRSR_RATE_BITMAP, (uint32_t)rates));
    RTW_Write8(R92C_SLOT, (capinfo & 0x0400u) ? 9u : 20u);
    if (capinfo & 0x0020u)
        RTW_Write32(R92C_WMAC_TRXPTCL_CTL, RTW_Read32(R92C_WMAC_TRXPTCL_CTL) | R92C_WMAC_TRXPTCL_CTL_SHORT);
    else
        RTW_Write32(R92C_WMAC_TRXPTCL_CTL, RTW_Read32(R92C_WMAC_TRXPTCL_CTL) & ~R92C_WMAC_TRXPTCL_CTL_SHORT);
    RTW_Write16(R92C_RXFLTMAP2, 0xffff);
    RTW_Write8(R92C_TXPAUSE, 0x00);
    RTW_Write16(R92C_BCN_INTERVAL, beacon_int);
    RTW_Write32(R92C_RCR, RTW_Read32(R92C_RCR) | R92C_RCR_CBSSID_DATA | R92C_RCR_CBSSID_BCN);
    return rtw_io_err ? rtw_fail("USB error in the link settings") : 1;
}

/* Back to no link: any BSSID, as before a scan */
uint8_t RTW_ClearLink(void)
{
    rtw_io_err = 0;
    RTW_Write8(R92C_MSR, (uint8_t)(RTW_Read8(R92C_MSR) & ~R92C_MSR_NETTYPE_MASK));
    RTW_Write32(R92C_RCR, RTW_Read32(R92C_RCR) & ~(R92C_RCR_CBSSID_DATA | R92C_RCR_CBSSID_BCN));
    return rtw_io_err ? rtw_fail("USB error clearing the link") : 1;
}

/* ============================================================================
 * RTL8188EU receive path: bulk IN transfers, receive
 * descriptors and the PHY status (RSSI)
 *
 * A bulk IN transfer holds one or more frames (receive aggregation). Each is a
 * 24-byte descriptor, INFOSZ x 8 bytes of PHY status, then the 802.11 frame;
 * the next one starts at the following 128-byte boundary (urtwn_rxeof and
 * urtwn_rx_frame of OpenBSD, rtwn_rxeof of FreeBSD). Descriptors marked as a
 * transmit or interrupt report are skipped. RSSI: OFDM as OpenBSD's
 * rtwn_r88e_get_rssi, CCK as FreeBSD's r88e_get_rssi_cck.
 * ========================================================================== */

#define RX_BUF_SIZE     16384u          /* as OpenBSD's URTWN_RXBUFSZ */
#define RX_ALIGN        128u
#define RX_MIN_FRAME    10u             /* shortest 802.11 frame (ACK) */

static uint8_t      rxbuf[RX_BUF_SIZE];
static RTW_RX_STATS stats;
static uint8_t      cck_hipwr;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* PHY status byte 4: OFDM signal quality; byte 5: CCK LNA gain index (bits
 * 5..7) and VGA gain (bits 0..4) */
static int8_t rssi_dbm(uint8_t rate, const uint8_t *phy)
{
    static const int8_t lna_dbm[8] = { 20, 14, 10, -4, -16, -22, -38, -40 };
    uint8_t lna, vga;
    int16_t rssi;

    if (rate > 3u)
        return (int8_t)(((phy[4] >> 1) & 0x7f) - 110);

    lna = (uint8_t)(phy[5] >> 5);
    vga = (uint8_t)(phy[5] & 0x1fu);
    if (lna == 7u && vga > 27u)
        return -94;
    rssi = (int16_t)(lna_dbm[lna] - 2 * vga);
    if (lna == 2u && cck_hipwr)
        rssi -= 6;
    return (int8_t)rssi;
}

uint8_t RTW_RxStart(const RTW_INFO *info, uint8_t ep_addr, uint16_t mps)
{
    cck_hipwr = info->cck_hipwr;
    memset(&stats, 0, sizeof stats);
    if (!USBH_BulkInOpen(ep_addr, mps))
        return rtw_fail("bulk IN pipe set-up failed");
    return 1;
}

int16_t RTW_RxPoll(void (*fn)(const RTW_FRAME *f))
{
    uint8_t *p = rxbuf;
    int32_t  len = USBH_BulkInPoll(rxbuf, sizeof rxbuf);
    uint32_t dw0, dw3, pktlen, infosz, shift, totlen;
    int16_t  n = 0;
    RTW_FRAME f;

    if (len == USBH_BULK_ERROR)
    {
        rtw_fail(USBH_LastError());
        return -1;
    }
    if (len == USBH_BULK_OVERFLOW)
    {
        stats.dropped++;
        return 0;
    }
    if (len <= 0)
        return 0;
    if (stats.transfers++ == 0u)
        memcpy(stats.head, rxbuf, ((uint32_t)len < sizeof stats.head) ? (uint32_t)len : sizeof stats.head);

    while (len >= R92C_RX_DESC_SIZE)
    {
        dw0 = le32(p);
        dw3 = le32(p + 12);
        pktlen = MS(dw0, R92C_RXDW0_PKTLEN);
        if (pktlen == 0u)
            break;
        infosz = MS(dw0, R92C_RXDW0_INFOSZ) * 8u;
        shift  = MS(dw0, R92C_RXDW0_SHIFT);
        totlen = R92C_RX_DESC_SIZE + infosz + pktlen;
        if (totlen + shift > (uint32_t)len)
        {
            stats.bad++;                        /* cut short */
            break;
        }

        if (MS(dw3, R88E_RXDW3_RPT) == R88E_RXDW3_RPT_RX)
        {
            if ((dw0 & (R92C_RXDW0_CRCERR | R92C_RXDW0_ICVERR)) || pktlen < RX_MIN_FRAME)
                stats.bad++;
            else
            {
                f.rate = (uint8_t)MS(dw3, R92C_RXDW3_RATE);
                f.rssi = (infosz != 0u && (dw0 & R92C_RXDW0_PHYST)) ?
                         rssi_dbm(f.rate, p + R92C_RX_DESC_SIZE) : -128;
                f.data = p + R92C_RX_DESC_SIZE + infosz + shift;
                f.len  = (uint16_t)pktlen;
                stats.frames++;
                n++;
                if (fn)
                    fn(&f);
            }
        }

        totlen = (totlen + RX_ALIGN - 1u) & ~(RX_ALIGN - 1u);
        if (totlen >= (uint32_t)len)
            break;
        p += totlen;
        len -= (int32_t)totlen;
    }
    return n;
}

const RTW_RX_STATS *RTW_RxStats(void)
{
    return &stats;
}

/* ============================================================================
 * RTL8188EU transmit path: 32-byte TX descriptor in front of
 * the 802.11 frame, sent on a bulk OUT pipe
 *
 * As urtwn_tx and urtwn_tx_fill_desc of OpenBSD for the RTL8188E: management,
 * broadcast and multicast frames at CCK 1 Mbit/s on the management queue;
 * unicast data on the BE queue at a fixed rate set by the driver; sequence
 * numbers from the hardware; the descriptor checksum is the XOR of its
 * first sixteen 16-bit words. Frames come here already encrypted (CCMP is
 * done in software), so the descriptor's cipher field stays 0. Pipes as
 * urtwn's ac2idx: management and VO on the first bulk OUT, BE data on the
 * second when there are two.
 * ========================================================================== */

#define TX_DESC_SIZE    32u
#define TX_MAX_FRAME    2400u

static uint8_t txbuf[TX_DESC_SIZE + TX_MAX_FRAME];
static uint8_t pipes, data_rate = RTW_RATE_OFDM12;
static uint32_t tx_frames;

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

uint8_t RTW_TxStart(const uint8_t *ep_addr, const uint16_t *mps, uint8_t n)
{
    uint8_t i;

    pipes = (n > 2u) ? 2u : n;
    for (i = 0; i < pipes; i++)
        if (!USBH_BulkOutOpen(i, ep_addr[i], mps[i]))
            return rtw_fail("bulk OUT pipe set-up failed");
    return pipes ? 1 : rtw_fail("no bulk OUT pipe");
}

void RTW_TxRate(uint8_t rate)
{
    data_rate = rate;
}

uint8_t RTW_Tx(const uint8_t *frame, uint16_t len)
{
    uint8_t *d = txbuf;
    uint8_t  type = (uint8_t)((frame[0] >> 2) & 3u), mcast = (uint8_t)(frame[4] & 1u), pipe = 0;
    uint16_t sum = 0, i;

    if (len < 24u || len > TX_MAX_FRAME || pipes == 0u)
        return rtw_fail("frame too long, or no bulk OUT pipe");

    memset(d, 0, TX_DESC_SIZE);
    put32(d, SM(R92C_TXDW0_PKTLEN, len) | SM(R92C_TXDW0_OFFSET, TX_DESC_SIZE) |
             R92C_TXDW0_OWN | R92C_TXDW0_FSG | R92C_TXDW0_LSG | (mcast ? R92C_TXDW0_BMCAST : 0u));
    if (type == 2u && !mcast)                   /* unicast data */
    {
        put32(d + 4, SM(R88E_TXDW1_MACID, R92C_MACID_BSS) | SM(R92C_TXDW1_QSEL, R92C_TXDW1_QSEL_BE) |
                     SM(R92C_TXDW1_RAID, R92C_RAID_11BG));
        put32(d + 8, R88E_TXDW2_AGGBK);
        put32(d + 16, R92C_TXDW4_DRVRATE | SM(R92C_TXDW4_RTSRATE, RTW_RATE_OFDM24) | R92C_TXDW4_HWSEQ);
        put32(d + 20, 0x0001ff00u | SM(R92C_TXDW5_DATARATE, data_rate));
        pipe = (pipes > 1u) ? 1u : 0u;
    }
    else                                        /* management, broadcast, multicast: CCK 1 */
    {
        put32(d + 4, SM(R92C_TXDW1_QSEL, R92C_TXDW1_QSEL_MGNT) | SM(R92C_TXDW1_RAID, R92C_RAID_11B));
        put32(d + 16, R92C_TXDW4_DRVRATE | R92C_TXDW4_HWSEQ);
        put32(d + 20, SM(R92C_TXDW5_DATARATE, RTW_RATE_CCK1));
        if (type == 2u && pipes > 1u)
            pipe = 1;
    }
    d[14] = 0x00;                               /* txdseq: hardware sequence numbers */
    d[15] = (uint8_t)(R92C_TXDW3_HWSEQEN >> 8);

    for (i = 0; i < 16u; i++)
        sum ^= (uint16_t)(d[2 * i] | (d[2 * i + 1] << 8));
    d[28] = (uint8_t)sum;
    d[29] = (uint8_t)(sum >> 8);

    memcpy(d + TX_DESC_SIZE, frame, len);
    if (!USBH_BulkOut(pipe, txbuf, (uint16_t)(TX_DESC_SIZE + len)))
        return rtw_fail(USBH_LastError());
    tx_frames++;
    return 1;
}

uint32_t RTW_TxCount(void)
{
    return tx_frames;
}

/* ============================================================================
 * Passive scan: beacons and probe responses heard on each
 * channel give the networks (BSSID, SSID, channel, security, signal)
 *
 * IEEE 802.11 management frame: 24-byte header (BSSID at byte 16), then
 * timestamp 8, beacon interval 2, capability 2, then the information
 * elements. Security comes from the RSN element's AKM suites (00-0F-AC-n),
 * else the WPA element (00-50-F2-1), else the capability's privacy bit (WEP).
 * ========================================================================== */

#define HDR_LEN         24u
#define FIXED_LEN       12u             /* timestamp, beacon interval, capability */
#define CAPINFO_OFF     (HDR_LEN + 10u)
#define BSSID_OFF       16u
#define FC0_BEACON      0x80u           /* frame control byte 0: management, subtype 8 */
#define FC0_PROBE_RESP  0x50u           /* management, subtype 5 */
#define CAP_PRIVACY     0x0010u

#define IE_SSID         0u
#define IE_RATES        1u
#define IE_DS_PARAMS    3u
#define IE_RSN          48u
#define IE_EXT_RATES    50u
#define IE_VENDOR       221u

static WIFI_NET nets[WIFI_MAX_NETS];
static uint8_t  count, cur_chan, last_chan;
static uint16_t dwell;

/* U+00C0..U+017F without the accent */
static const char latin_fold[] =
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
    "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* RSN element: version 2, group cipher 4, pairwise count 2 + 4 each,
 * AKM count 2 + 4 each. Fills the group cipher and the CCMP flag of n. */
static uint8_t rsn_security(const uint8_t *ie, uint32_t len, WIFI_NET *net)
{
    uint32_t off = 6, n, i;
    uint8_t  psk = 0, sae = 0, eap = 0;

    if (len >= 6u && ie[2] == 0x00u && ie[3] == 0x0fu && ie[4] == 0xacu)
        net->rsn_group = ie[5];
    if (len < off + 2u)
        return WIFI_SEC_WPA2;
    n = le16(ie + off);
    for (i = 0; i < n && off + 6u + 4u * i <= len; i++)
        if (ie[off + 2u + 4u * i + 3u] == 4u)   /* 00-0F-AC-4: CCMP */
            net->rsn_ccmp = 1;
    off += 2u + 4u * n;
    if (len < off + 2u)
        return WIFI_SEC_WPA2;
    n = le16(ie + off);
    off += 2u;

    for (i = 0; i < n && off + 4u <= len; i++, off += 4u)
    {
        if (ie[off] != 0x00u || ie[off + 1] != 0x0fu || ie[off + 2] != 0xacu)
            continue;
        switch (ie[off + 3])
        {
        case 2: case 4: case 6:                         /* PSK, FT-PSK, PSK-SHA256 */
            psk = 1;
            break;
        case 8: case 9: case 18: case 24: case 25:      /* SAE, FT-SAE, OWE, SAE-EXT-KEY */
            sae = 1;
            break;
        case 1: case 3: case 5: case 11: case 12: case 13:  /* 802.1X */
            eap = 1;
            break;
        default:
            break;
        }
    }
    if (psk)
        return sae ? WIFI_SEC_WPA2_WPA3 : WIFI_SEC_WPA2;
    if (sae)
        return WIFI_SEC_WPA3;
    return eap ? WIFI_SEC_ENTERPRISE : WIFI_SEC_WPA2;
}

/* The entry of a BSSID; a new one, or when full the weakest if this frame
 * is stronger. NULL if there is no room. */
static WIFI_NET *entry(const uint8_t *bssid, int8_t rssi)
{
    WIFI_NET *n;
    uint8_t   i, weakest = 0;

    for (i = 0; i < count; i++)
        if (!memcmp(nets[i].bssid, bssid, 6))
            return &nets[i];

    if (count < WIFI_MAX_NETS)
        n = &nets[count++];
    else
    {
        for (i = 1; i < count; i++)
            if (nets[i].rssi < nets[weakest].rssi)
                weakest = i;
        if (rssi <= nets[weakest].rssi)
            return 0;
        n = &nets[weakest];
    }
    memset(n, 0, sizeof *n);
    memcpy(n->bssid, bssid, 6);
    n->rssi = -128;
    return n;
}

static uint8_t all_zero(const uint8_t *p, uint8_t len)
{
    while (len--)
        if (*p++)
            return 0;
    return 1;
}

const uint8_t Wifi_RateOctet[12] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };

void Wifi_Rates(const uint8_t *ie, uint8_t len, uint16_t *rates, uint16_t *basic)
{
    uint8_t i, j;

    for (i = 0; i < len; i++)
        for (j = 0; j < 12u; j++)
            if ((ie[i] & 0x7fu) == Wifi_RateOctet[j])
            {
                *rates |= (uint16_t)(1u << j);
                if (ie[i] & 0x80u)
                    *basic |= (uint16_t)(1u << j);
            }
}

static void on_frame(const RTW_FRAME *f)
{
    const uint8_t *p = f->data, *ssid = 0, *ie;
    uint32_t  len = f->len, off;
    uint8_t   ssid_len = 0, chan = 0, rsn = 0, has_rsn = 0, wpa = 0, ie_len = 0;
    WIFI_NET  info, *n;

    if (len < HDR_LEN + FIXED_LEN || (p[0] != FC0_BEACON && p[0] != FC0_PROBE_RESP))
        return;

    memset(&info, 0, sizeof info);
    for (off = HDR_LEN + FIXED_LEN; off + 2u <= len; off += 2u + ie_len)
    {
        ie_len = p[off + 1];
        ie = &p[off + 2];
        if (off + 2u + ie_len > len)
            break;
        switch (p[off])
        {
        case IE_SSID:
            if (ie_len <= WIFI_SSID_MAX && !all_zero(ie, ie_len))
            {
                ssid = ie;
                ssid_len = ie_len;
            }
            break;
        case IE_RATES:
        case IE_EXT_RATES:
            Wifi_Rates(ie, ie_len, &info.rates, &info.basic);
            break;
        case IE_DS_PARAMS:
            if (ie_len >= 1u)
                chan = ie[0];
            break;
        case IE_RSN:
            rsn = rsn_security(ie, ie_len, &info);
            has_rsn = 1;
            break;
        case IE_VENDOR:
            if (ie_len >= 4u && ie[0] == 0x00u && ie[1] == 0x50u && ie[2] == 0xf2u && ie[3] == 0x01u)
                wpa = 1;
            break;
        default:
            break;
        }
    }

    if (!(n = entry(&p[BSSID_OFF], f->rssi)))
        return;
    n->beacon_int = le16(&p[HDR_LEN + 8u]);
    n->capinfo = le16(&p[CAPINFO_OFF]);
    n->rates = info.rates;
    n->basic = info.basic;
    for (n->max_basic = 11; n->max_basic && !(info.basic & (1u << n->max_basic)); n->max_basic--)
        ;
    n->rsn_group = info.rsn_group;
    n->rsn_ccmp = info.rsn_ccmp;
    if (ssid_len)                               /* a hidden network may answer a probe with it */
    {
        memcpy(n->ssid, ssid, ssid_len);
        n->ssid_len = ssid_len;
    }
    if (chan)
        n->channel = chan;
    else if (!n->channel)
        n->channel = cur_chan;
    n->security = has_rsn ? rsn : wpa ? (uint8_t)WIFI_SEC_WPA :
                  (le16(&p[CAPINFO_OFF]) & CAP_PRIVACY) ? (uint8_t)WIFI_SEC_WEP : (uint8_t)WIFI_SEC_OPEN;
    if (f->rssi > n->rssi)
        n->rssi = f->rssi;
    if (n->frames < 0xffffu)
        n->frames++;
}

static void sort_list(void)
{
    WIFI_NET t;
    uint8_t  i, j;

    for (i = 1; i < count; i++)                 /* strongest first */
    {
        t = nets[i];
        for (j = i; j > 0u && nets[j - 1u].rssi < t.rssi; j--)
            nets[j] = nets[j - 1u];
        nets[j] = t;
    }
}

uint8_t Wifi_ScanBegin(uint8_t first, uint8_t last, uint16_t dwell_ms)
{
    count = 0;
    cur_chan = first;
    last_chan = last;
    dwell = dwell_ms;
    return RTW_ScanMode();
}

int8_t Wifi_ScanStep(void)
{
    uint32_t t0;

    if (cur_chan > last_chan)
        return 0;
    if (!RTW_SetChannel(cur_chan))
        return -1;
    for (t0 = Delay_GetMs(); Delay_GetMs() - t0 < dwell; )
        if (RTW_RxPoll(on_frame) < 0)
            return -1;
    if (++cur_chan <= last_chan)
        return 1;
    sort_list();
    return 0;
}

uint8_t Wifi_ScanChannel(void)
{
    return cur_chan;
}

uint8_t Wifi_Scan(uint8_t first, uint8_t last, uint16_t dwell_ms,
                  void (*progress)(uint8_t chan, uint8_t nets))
{
    int8_t r;

    if (!Wifi_ScanBegin(first, last, dwell_ms))
        return 0;
    do
    {
        if (progress)
            progress(cur_chan, count);
        r = Wifi_ScanStep();
    } while (r > 0);
    return r == 0;
}

uint8_t Wifi_Count(void)
{
    return count;
}

const WIFI_NET *Wifi_Get(uint8_t i)
{
    return (i < count) ? &nets[i] : 0;
}

void Wifi_SsidText(const WIFI_NET *n, char *out, uint8_t size)
{
    static const char hidden[] = "(hidden)";
    uint8_t  i = 0, k = 0, b;
    uint16_t cp;

    if (size == 0u)
        return;
    if (n->ssid_len == 0u)
    {
        for (; hidden[k] && k + 1u < size; k++)
            out[k] = hidden[k];
        out[k] = 0;
        return;
    }

    while (i < n->ssid_len && k + 1u < size)
    {
        b = n->ssid[i++];
        if (b >= 0x20u && b < 0x7fu)
            out[k++] = (char)b;
        else if (b >= 0xc2u && b <= 0xdfu && i < n->ssid_len && (n->ssid[i] & 0xc0u) == 0x80u)
        {
            cp = (uint16_t)(((b & 0x1fu) << 6) | (n->ssid[i++] & 0x3fu));          /* UTF-8, 2 bytes */
            out[k++] = (cp >= 0xc0u && cp < 0x180u) ? latin_fold[cp - 0xc0u] : '?';
        }
        else if (b >= 0xe0u && b <= 0xf4u)                                         /* UTF-8, 3-4 bytes */
        {
            while (i < n->ssid_len && (n->ssid[i] & 0xc0u) == 0x80u)
                i++;
            out[k++] = '?';
        }
        else
            out[k++] = (b >= 0xc0u) ? latin_fold[b - 0xc0u] : '?';                /* Latin-1 */
    }
    out[k] = 0;
}

const char *Wifi_SecurityName(uint8_t security)
{
    static const char *const names[] = { "open", "WEP", "WPA", "WPA2", "WPA2/3", "WPA3", "WPA2-E" };

    return (security < sizeof names / sizeof names[0]) ? names[security] : "?";
}
