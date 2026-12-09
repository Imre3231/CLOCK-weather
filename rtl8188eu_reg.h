/*******************************************************************************
 * rtl8188eu_reg.h - RTL8188EU registers and initial values, for rtl8188eu.c
 * and the chip model of the tests
 *
 * Names and values from OpenBSD sys/dev/ic/r92creg.h and
 * sys/dev/usb/if_urtwn.c:
 *
 * Copyright (c) 2010 Damien Bergamini <damien.bergamini@free.fr>
 * Copyright (c) 2014 Kevin Lo <kevlo@FreeBSD.org>
 * Copyright (c) 2015 Stefan Sperling <stsp@openbsd.org>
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
#ifndef RTL8188EU_REG_H
#define RTL8188EU_REG_H

#include <stdint.h>
#include "wifi.h"

/* Field access: a field F has F_M (mask) and F_S (shift) */
#define MS(val, field)          (((val) & field##_M) >> field##_S)
#define SM(field, val)          (((val) << field##_S) & field##_M)
#define RW(var, field, val)     (((var) & ~field##_M) | SM(field, val))

#define R92C_REQ_REGS           0x05u        /* vendor request: register access */

/* System configuration */
#define R92C_SYS_ISO_CTRL       0x000u
#define R92C_SYS_FUNC_EN        0x002u
#define R92C_APS_FSMCO          0x004u
#define R92C_SYS_CLKR           0x008u
#define R92C_RF_CTRL            0x01fu
#define R92C_RSV_CTRL           0x01cu
#define R92C_LPLDO_CTRL         0x023u
#define R92C_AFE_XTAL_CTRL      0x024u
#define R92C_EFUSE_CTRL         0x030u
#define R92C_GPIO_MUXCFG        0x040u
#define R92C_MAC_PINMUX_CFG     0x043u
#define R92C_LEDCFG2            0x04eu
#define R92C_MCUFWDL            0x080u
#define R92C_EFUSE_ACCESS       0x0cfu
#define R92C_SYS_CFG            0x0f0u
#define R88E_HIMR               0x0b0u
#define R88E_HISR               0x0b4u
#define R88E_HIMRE              0x0b8u

/* MAC */
#define R92C_CR                 0x100u
#define R92C_PBP                0x104u
#define R92C_TRXDMA_CTRL        0x10cu
#define R92C_TRXFF_BNDY         0x114u
#define R92C_LLT_INIT           0x1e0u
#define R92C_RQPN               0x200u
#define R92C_TDECTRL            0x208u
#define R92C_MSR                0x102u
#define R92C_INIRTS_RATE_SEL    0x480u
#define R92C_SLOT               0x51bu
#define R92C_BCN_INTERVAL       0x554u
#define R92C_BSSID              0x618u
#define R92C_WMAC_TRXPTCL_CTL   0x668u
#define R92C_TXDMA_OFFSET_CHK   0x20cu
#define R92C_RQPN_NPQ           0x214u
#define R92C_RXDMA_AGG_PG_TH    0x280u
#define R92C_FWHW_TXQ_CTRL      0x420u
#define R92C_HWSEQ_CTRL         0x423u
#define R92C_TXPKTBUF_BCNQ_BDNY 0x424u
#define R92C_TXPKTBUF_MGQ_BDNY  0x425u
#define R92C_SPEC_SIFS          0x428u
#define R92C_RL                 0x42au
#define R92C_RRSR               0x440u
#define R92C_TXPKTBUF_WMAC_LBK_BF_HD 0x45du
#define R92C_MAX_AGGR_NUM       0x4cau
#define R88E_TX_RPT_CTRL        0x4ecu
#define R92C_EDCA_VO_PARAM      0x500u
#define R92C_EDCA_VI_PARAM      0x504u
#define R92C_EDCA_BE_PARAM      0x508u
#define R92C_EDCA_BK_PARAM      0x50cu
#define R92C_BCNTCFG            0x510u
#define R92C_SIFS_CCK           0x514u
#define R92C_SIFS_OFDM          0x516u
#define R92C_TXPAUSE            0x522u
#define R92C_TBTT_PROHIBIT      0x540u
#define R92C_BCN_CTRL           0x550u
#define R92C_DRVERLYINT         0x558u
#define R92C_BCNDMATIM          0x559u
#define R92C_ACMHWCTRL          0x5c0u
#define R92C_EDCA_RANDOM_GEN    0x5ccu
#define R92C_BWOPMODE           0x603u
#define R92C_RCR                0x608u
#define R92C_RX_DRVINFO_SZ      0x60fu
#define R92C_MACID              0x610u
#define R92C_MAR                0x620u
#define R92C_MAC_SPEC_SIFS      0x63au
#define R92C_RESP_SIFS_CCK      0x63cu
#define R92C_RESP_SIFS_OFDM     0x63eu
#define R92C_ACKTO              0x640u
#define R92C_CAMCMD             0x670u
#define R92C_SECCFG             0x680u
#define R92C_RXFLTMAP0          0x6a0u
#define R92C_RXFLTMAP1          0x6a2u
#define R92C_RXFLTMAP2          0x6a4u
#define R92C_USB_SPECIAL_OPTION 0xfe55u

/* Baseband (32-bit registers) */
#define R92C_FPGA0_RFMOD        0x800u
#define R92C_HSSI_PARAM1(chain) (0x820u + (chain) * 8u)
#define R92C_HSSI_PARAM2(chain) (0x824u + (chain) * 8u)
#define R92C_LSSI_PARAM(chain)  (0x840u + (chain) * 4u)
#define R92C_FPGA0_RFIFACEOE(chain) (0x860u + (chain) * 4u)
#define R92C_FPGA0_RFIFACESW(idx)   (0x870u + (idx) * 4u)
#define R92C_LSSI_READBACK(chain)   (0x8a0u + (chain) * 4u)
#define R92C_HSPI_READBACK(chain)   (0x8b8u + (chain) * 4u)
#define R92C_FPGA1_RFMOD        0x900u
#define R92C_OFDM0_AGCCORE1(chain)  (0xc50u + (chain) * 8u)
#define R92C_OFDM0_AGCRSSITABLE 0xc78u
#define R92C_TXAGC_B_CCK11_A_CCK2_11 0x86cu
#define R92C_TXAGC_RATE18_06    0xe00u
#define R92C_TXAGC_RATE54_24    0xe04u
#define R92C_TXAGC_A_CCK1_MCS32 0xe08u
#define R92C_TXAGC_MCS03_MCS00  0xe10u
#define R92C_TXAGC_MCS07_MCS04  0xe14u
#define R92C_OFDM1_LSTF         0xd00u

/* RF (20-bit registers, through the LSSI) */
#define R92C_RF_AC              0x00u
#define R92C_RF_CHNLBW          0x18u

#define R92C_SYS_ISO_CTRL_PWC_EV12V     0x8000u

#define R92C_SYS_FUNC_EN_BBRSTB         0x0001u
#define R92C_SYS_FUNC_EN_BB_GLB_RST     0x0002u
#define R92C_SYS_FUNC_EN_USBA           0x0004u
#define R92C_SYS_FUNC_EN_USBD           0x0010u
#define R92C_SYS_FUNC_EN_CPUEN          0x0400u
#define R92C_SYS_FUNC_EN_ELDR           0x1000u
#define R92C_SYS_FUNC_EN_DIO_RF         0x2000u

#define R92C_RF_CTRL_EN                 0x01u
#define R92C_RF_CTRL_RSTB               0x02u
#define R92C_RF_CTRL_SDMRSTB            0x04u

#define R92C_AFE_XTAL_CTRL_ADDR_M       0x007ff800u
#define R92C_AFE_XTAL_CTRL_ADDR_S       11

#define R92C_GPIO_MUXCFG_ENBT           0x0020u

#define R92C_APS_FSMCO_APFM_ONMAC       0x00000100u
#define R92C_APS_FSMCO_AFSM_HSUS        0x00000800u
#define R92C_APS_FSMCO_AFSM_PCIE        0x00001000u
#define R92C_APS_FSMCO_APDM_HPDN        0x00008000u
#define R92C_APS_FSMCO_SUS_HOST         0x00020000u

#define R92C_SYS_CLKR_ANA8M             0x00000002u
#define R92C_SYS_CLKR_LOADER_EN         0x00000020u

#define R92C_RSV_CTRL_WLOCK_00          0x0002u
#define R88E_RSV_CTRL_MCU_RST           0x0800u

#define R92C_EFUSE_CTRL_DATA_M          0x000000ffu
#define R92C_EFUSE_CTRL_DATA_S          0
#define R92C_EFUSE_CTRL_ADDR_M          0x0003ff00u
#define R92C_EFUSE_CTRL_ADDR_S          8
#define R92C_EFUSE_CTRL_VALID           0x80000000u

#define R92C_EFUSE_ACCESS_OFF           0x00u
#define R92C_EFUSE_ACCESS_ON            0x69u

#define R92C_LEDCFG0_DIS                0x08u
#define R92C_LEDCFG2_EN                 0x60u

#define R92C_MCUFWDL_EN                 0x00000001u
#define R92C_MCUFWDL_RDY                0x00000002u
#define R92C_MCUFWDL_CHKSUM_RPT         0x00000004u
#define R92C_MCUFWDL_WINTINI_RDY        0x00000040u
#define R92C_MCUFWDL_RAM_DL_SEL         0x00000080u
#define R92C_MCUFWDL_PAGE_M             0x00070000u
#define R92C_MCUFWDL_PAGE_S             16
#define R92C_MCUFWDL_ROM_DLEN           0x00080000u

#define R92C_SYS_CFG_CHIP_VER_RTL_M     0x0000f000u
#define R92C_SYS_CFG_CHIP_VER_RTL_S     12
#define R92C_SYS_CFG_VENDOR_UMC         0x00080000u

#define R92C_CR_HCI_TXDMA_EN            0x00000001u
#define R92C_CR_HCI_RXDMA_EN            0x00000002u
#define R92C_CR_TXDMA_EN                0x00000004u
#define R92C_CR_RXDMA_EN                0x00000008u
#define R92C_CR_PROTOCOL_EN             0x00000010u
#define R92C_CR_SCHEDULE_EN             0x00000020u
#define R92C_CR_MACTXEN                 0x00000040u
#define R92C_CR_MACRXEN                 0x00000080u
#define R92C_CR_ENSEC                   0x00000200u
#define R92C_CR_CALTMR_EN               0x00000400u

#define R88E_HIMR_CPWM                  0x00000100u
#define R88E_HIMR_CPWM2                 0x00000200u
#define R88E_HIMR_TBDER                 0x04000000u
#define R88E_HIMR_PSTIMEOUT             0x20000000u
#define R88E_HIMRE_RXFOVW               0x00000100u
#define R88E_HIMRE_TXFOVW               0x00000200u
#define R88E_HIMRE_RXERR                0x00000400u
#define R88E_HIMRE_TXERR                0x00000800u
#define R92C_USB_SPECIAL_OPTION_INT_BULK_SEL 0x10u

#define R92C_MSR_NETTYPE_MASK           0x03u
#define R92C_MSR_NETTYPE_NOLINK         0x00u
#define R92C_MSR_NETTYPE_INFRA          0x02u
#define R92C_WMAC_TRXPTCL_CTL_SHORT     0x00020000u
#define R92C_MAX_TX_PWR                 0x3fu
#define R92C_TXAGC_A_CCK1_M             0x0000ff00u
#define R92C_TXAGC_A_CCK1_S             8
#define R92C_TXAGC_A_CCK2_M             0x0000ff00u
#define R92C_TXAGC_A_CCK2_S             8
#define R92C_TXAGC_A_CCK55_M            0x00ff0000u
#define R92C_TXAGC_A_CCK55_S            16
#define R92C_TXAGC_A_CCK11_M            0xff000000u
#define R92C_TXAGC_A_CCK11_S            24

#define R92C_PBP_PSRX_M                 0x0fu
#define R92C_PBP_PSRX_S                 0
#define R92C_PBP_PSTX_M                 0xf0u
#define R92C_PBP_PSTX_S                 4
#define R92C_PBP_128                    1

#define R92C_TRXDMA_CTRL_RXDMA_AGG_EN   0x0004u
#define R92C_TRXDMA_CTRL_QMAP_M         0xfff0u
#define R92C_TRXDMA_CTRL_QMAP_3EP       0xf5b0u
#define R92C_TRXDMA_CTRL_QMAP_HQ_NQ     0xfaf0u
#define R92C_TRXDMA_CTRL_QMAP_HQ        0xfff0u

#define R92C_LLT_INIT_DATA_M            0x000000ffu
#define R92C_LLT_INIT_DATA_S            0
#define R92C_LLT_INIT_ADDR_M            0x0000ff00u
#define R92C_LLT_INIT_ADDR_S            8
#define R92C_LLT_INIT_OP_M              0xc0000000u
#define R92C_LLT_INIT_OP_S              30
#define R92C_LLT_INIT_OP_NO_ACTIVE      0
#define R92C_LLT_INIT_OP_WRITE          1

#define R92C_RQPN_HPQ_M                 0x000000ffu
#define R92C_RQPN_HPQ_S                 0
#define R92C_RQPN_LPQ_M                 0x0000ff00u
#define R92C_RQPN_LPQ_S                 8
#define R92C_RQPN_PUBQ_M                0x00ff0000u
#define R92C_RQPN_PUBQ_S                16
#define R92C_RQPN_LD                    0x80000000u

#define R92C_TDECTRL_BLK_DESC_NUM_M     0x000000f0u
#define R92C_TDECTRL_BLK_DESC_NUM_S     4
#define R92C_TXDMA_OFFSET_CHK_DROP_DATA_EN 0x00000200u

#define R92C_FWHW_TXQ_CTRL_AMPDU_RTY_NEW 0x80u
#define R92C_RL_LRL_M                   0x003fu
#define R92C_RL_LRL_S                   0
#define R92C_RL_SRL_M                   0x3f00u
#define R92C_RL_SRL_S                   8
#define R92C_RRSR_RATE_BITMAP_M         0x000fffffu
#define R92C_RRSR_RATE_BITMAP_S         0
#define R92C_RRSR_RATE_CCK_ONLY_1M      0xffff1u
#define R88E_TX_RPT_CTRL_EN             0x01u

#define R92C_EDCA_PARAM_AIFS_M          0x000000ffu
#define R92C_EDCA_PARAM_AIFS_S          0
#define R92C_EDCA_PARAM_ECWMIN_M        0x00000f00u
#define R92C_EDCA_PARAM_ECWMIN_S        8
#define R92C_EDCA_PARAM_ECWMAX_M        0x0000f000u
#define R92C_EDCA_PARAM_ECWMAX_S        12
#define R92C_EDCA_PARAM_TXOP_M          0xffff0000u
#define R92C_EDCA_PARAM_TXOP_S          16
#define R92C_ACMHW_HWEN                 0x01u

#define R92C_TXPAUSE_AC_VO              0x01u
#define R92C_TXPAUSE_AC_VI              0x02u
#define R92C_TXPAUSE_AC_BE              0x04u
#define R92C_TXPAUSE_AC_BK              0x08u
#define R92C_TXPAUSE_ALL                0xffu

#define R92C_BCN_CTRL_DIS_TSF_UDT0      0x10u
#define R92C_DRVERLYINT_INIT_TIME       0x05u
#define R92C_BCNDMATIM_INIT_TIME        0x02u
#define R92C_BWOPMODE_20MHZ             0x04u

#define R92C_RCR_AAP                    0x00000001u
#define R92C_RCR_APM                    0x00000002u
#define R92C_RCR_AM                     0x00000004u
#define R92C_RCR_AB                     0x00000008u
#define R92C_RCR_CBSSID_DATA            0x00000040u
#define R92C_RCR_CBSSID_BCN             0x00000080u
#define R92C_RCR_AMF                    0x00002000u
#define R92C_RCR_HTC_LOC_CTRL           0x00004000u
#define R92C_RCR_APP_PHYSTS             0x10000000u
#define R92C_RCR_APP_ICV                0x20000000u
#define R92C_RCR_APP_MIC                0x40000000u

#define R92C_CAMCMD_CLR                 0x40000000u
#define R92C_CAMCMD_POLLING             0x80000000u
#define R92C_SECCFG_TXUCKEY_DEF         0x0001u
#define R92C_SECCFG_RXUCKEY_DEF         0x0002u
#define R92C_SECCFG_TXENC_ENA           0x0004u
#define R92C_SECCFG_RXENC_ENA           0x0008u
#define R92C_SECCFG_TXBCKEY_DEF         0x0040u
#define R92C_SECCFG_RXBCKEY_DEF         0x0080u

#define R92C_RFMOD_40MHZ                0x00000001u
#define R92C_RFMOD_CCK_EN               0x01000000u
#define R92C_RFMOD_OFDM_EN              0x02000000u
#define R92C_HSSI_PARAM1_PI             0x00000100u
#define R92C_HSSI_PARAM2_CCK_HIPWR      0x00000200u
#define R92C_HSSI_PARAM2_ADDR_LENGTH    0x00000400u
#define R92C_HSSI_PARAM2_DATA_LENGTH    0x00000800u
#define R92C_HSSI_PARAM2_READ_ADDR_M    0x7f800000u
#define R92C_HSSI_PARAM2_READ_ADDR_S    23
#define R92C_HSSI_PARAM2_READ_EDGE      0x80000000u
#define R88E_LSSI_PARAM_ADDR_M          0x0ff00000u
#define R88E_LSSI_PARAM_ADDR_S          20
#define R92C_LSSI_PARAM_DATA_M          0x000fffffu
#define R92C_LSSI_PARAM_DATA_S          0
#define R92C_LSSI_READBACK_DATA_M       0x000fffffu
#define R92C_LSSI_READBACK_DATA_S       0
#define R92C_OFDM0_AGCCORE1_GAIN_M      0x0000007fu
#define R92C_OFDM0_AGCCORE1_GAIN_S      0

#define R92C_RF_AC_MODE_M               0x70000u
#define R92C_RF_AC_MODE_S               16
#define R92C_RF_AC_MODE_STANDBY         1u
#define R92C_RF_CHNLBW_LCSTART          0x08000u
#define R88E_RF_CHNLBW_BW20             0x00c00u

/* Receive descriptor (struct r92c_rx_desc_usb, 24 bytes), then PHY status */
#define R92C_RX_DESC_SIZE               24
#define R92C_RXDW0_PKTLEN_M             0x00003fffu
#define R92C_RXDW0_PKTLEN_S             0
#define R92C_RXDW0_CRCERR               0x00004000u
#define R92C_RXDW0_ICVERR               0x00008000u
#define R92C_RXDW0_INFOSZ_M             0x000f0000u
#define R92C_RXDW0_INFOSZ_S             16
#define R92C_RXDW0_SHIFT_M              0x03000000u
#define R92C_RXDW0_SHIFT_S              24
#define R92C_RXDW0_PHYST                0x04000000u
#define R92C_RXDW2_PKTCNT_M             0x00ff0000u
#define R92C_RXDW2_PKTCNT_S             16
#define R92C_RXDW3_RATE_M               0x0000003fu
#define R92C_RXDW3_RATE_S               0
#define R88E_RXDW3_RPT_M                0x0000c000u
#define R88E_RXDW3_RPT_S                14
#define R88E_RXDW3_RPT_RX               0u

/* Transmit descriptor (struct r92c_tx_desc_usb, 32 bytes) */
#define R92C_TXDW0_PKTLEN_M             0x0000ffffu
#define R92C_TXDW0_PKTLEN_S             0
#define R92C_TXDW0_OFFSET_M             0x00ff0000u
#define R92C_TXDW0_OFFSET_S             16
#define R92C_TXDW0_BMCAST               0x01000000u
#define R92C_TXDW0_LSG                  0x04000000u
#define R92C_TXDW0_FSG                  0x08000000u
#define R92C_TXDW0_OWN                  0x80000000u
#define R88E_TXDW1_MACID_M              0x0000003fu
#define R88E_TXDW1_MACID_S              0
#define R92C_TXDW1_QSEL_M               0x00001f00u
#define R92C_TXDW1_QSEL_S               8
#define R92C_TXDW1_QSEL_BE              0x00u
#define R92C_TXDW1_QSEL_MGNT            0x12u
#define R92C_TXDW1_RAID_M               0x000f0000u
#define R92C_TXDW1_RAID_S               16
#define R92C_RAID_11BG                  4u
#define R92C_RAID_11B                   6u
#define R92C_MACID_BSS                  0u
#define R88E_TXDW2_AGGBK                0x00010000u
#define R92C_TXDW3_HWSEQEN              0x8000u
#define R92C_TXDW4_RTSRATE_M            0x0000001fu
#define R92C_TXDW4_RTSRATE_S            0
#define R92C_TXDW4_HWSEQ                0x00000080u
#define R92C_TXDW4_DRVRATE              0x00000100u
#define R92C_TXDW5_DATARATE_M           0x0000003fu
#define R92C_TXDW5_DATARATE_S           0

/* Firmware download window */
#define R92C_FW_START_ADDR              0x1000u
#define R92C_FW_PAGE_SIZE               4096
#define R92C_FW_HDR_SIZE                32

/* RTL8188EU transmit buffer (if_urtwn.c) */
#define R88E_HQ_NPAGES                  0u
#define R88E_LQ_NPAGES                  9u
#define R88E_NQ_NPAGES                  0u
#define R88E_TXPKTBUF_COUNT             177u
#define R88E_TX_PAGE_COUNT              168u
#define R88E_MAX_RX_DMA_SIZE            0x2400u

/* RTL8188EU logical efuse map (struct r88e_rom, USB variant) */
#define R88E_EFUSE_PHYS_SIZE            256
#define R88E_ROM_ID                     0x000u       /* 0x8129 */
#define R88E_ROM_TXPWR                  0x010u      /* CCK[6], HT40[5], HT20/OFDM differences */
#define R88E_ROM_XTAL                   0x0b9u
#define R88E_ROM_VID                    0x0d0u
#define R88E_ROM_PID                    0x0d2u
#define R88E_ROM_MACADDR                0x0d7u
#define R88E_ROM_STRING                 0x0dfu       /* 33 bytes, e.g. "Realtek" */


/* ============================================================================
 * RTL8188EU initial register values (rtl8188eu.c)
 * ========================================================================== */

typedef struct { uint16_t reg; uint8_t  val; } RTW_REG8;
typedef struct { uint16_t reg; uint32_t val; } RTW_REG32;

#define RTW_MAC_INIT_COUNT  91
#define RTW_BB_INIT_COUNT   192
#define RTW_AGC_INIT_COUNT  128
#define RTW_RF_INIT_COUNT   95

extern const RTW_REG8  rtw_mac_init[RTW_MAC_INIT_COUNT];
extern const RTW_REG32 rtw_bb_init[RTW_BB_INIT_COUNT];
extern const uint32_t  rtw_agc_init[RTW_AGC_INIT_COUNT];
extern const RTW_REG32 rtw_rf_init[RTW_RF_INIT_COUNT];

#endif /* RTL8188EU_REG_H */
