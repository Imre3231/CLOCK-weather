/*******************************************************************************
 * main.c - Windows 7 style clock with weather, PIC32MZ2048EFH144 side
 *
 *   DS3231 RTC on soft I2C (SDA RE6, SCL RE7), setup on the FPGA's 320 x 240
 *   screen, the FPGA clock module at 640 x 480 with the PIC's own pictures
 *   (forecast report, side panels), a TL-WN722N v2 Wi-Fi stick on the USB
 *   host port for the time (NTP), the location and the weather.
 *
 * Wi-Fi: set WIFI_SSID and WIFI_PASSWORD below (WPA2-PSK, 2.4 GHz).
 *
 * Files
 *   main.c           configuration bits, Wi-Fi name and password, main loop
 *   board.c/h        pins, clocks, delays, SPI, I2C, buttons, 320 x 240 screen link
 *   clock.c/h        calendar, DS3231, FPGA clock link, the clock's screens and setup
 *   lang.c           English and Hungarian texts (clock.h)
 *   gfx.c/h          fonts, setup-screen drawing, 24-bit renderer of the 640 x 480 frame
 *   pages.c          weather icons, forecast pages, side panels (gfx.h)
 *   fonts24.c        fonts of the 640 x 480 pictures (tools/make_font.py)
 *   fonts_setup.c    fonts of the setup screen (tools/make_font.py)
 *   online.c/h       Wi-Fi link kept up; location, weather and time zone fetched
 *   net.c            lwIP glue: DHCP, DNS, SNTP, HTTP client (online.h)
 *   weather.c        JSON values, Open-Meteo request and answer (online.h)
 *   geo.c            Wi-Fi lookup, ip-api.com, nearest town (online.h)
 *   places_data.c    towns and country names (tools/make_places.py)
 *   tz.c             UTC to local time, EU and US summer time (online.h)
 *   usb_host.c       bare-metal USB host (wifi.h)
 *   rtl8188eu.c      RTL8188EU driver from OpenBSD urtwn/rtwn, and the scan (wifi.h)
 *   rtl8188eu_reg.h  its registers and initial values
 *   rtl8188eu_fw.c   its firmware
 *   wifi.c/h         station: join, WPA2 keys, Ethernet frames over Wi-Fi
 *   wpa_crypto.c     SHA-1, PBKDF2, AES, CCMP, TKIP (wifi.h)
 *   jsmn.h           JSON tokenizer (MIT)
 *   lwip/, lwip_port/  lwIP 2.2.0 and its settings
 ******************************************************************************/
#include <xc.h>
#include "board.h"
#include "clock.h"
#include "online.h"

/* ============================================================================
 * Configuration bits
 *
 * System clock: 24 MHz external oscillator (EC, OSC1) -> system PLL -> 200 MHz
 *     24 MHz / 3 (FPLLIDIV) x 50 (FPLLMULT) / 2 (FPLLODIV) = 200 MHz
 *     PLL input 8 MHz (range 5-10 MHz), VCO 400 MHz (allowed 350-700 MHz)
 * ========================================================================== */
/* DEVCFG3 */
#pragma config USERID    = 0xFFFF
#pragma config FMIIEN    = ON               /* Ethernet MII (unused)            */
#pragma config FETHIO    = ON               /* default Ethernet pins (unused)   */
#pragma config PGL1WAY   = ON
#pragma config PMDL1WAY  = ON
#pragma config IOL1WAY   = ON               /* PPS lock can be set only once    */
#pragma config FUSBIDIO  = OFF              /* USBID (RF3) is a port pin: host  */

/* DEVCFG2 - system PLL */
#pragma config FPLLICLK  = PLL_POSC         /* PLL input: 24 MHz oscillator     */
#pragma config FPLLIDIV  = DIV_3            /* 8 MHz into the PLL               */
#pragma config FPLLRNG   = RANGE_5_10_MHZ
#pragma config FPLLMULT  = MUL_50           /* VCO 400 MHz                      */
#pragma config FPLLODIV  = DIV_2            /* SYSCLK 200 MHz                   */
#pragma config UPLLFSEL  = FREQ_24MHZ       /* USB PLL reference: 24 MHz        */

/* DEVCFG1 - oscillators, watchdog */
#pragma config FNOSC     = SPLL             /* run from the system PLL          */
#pragma config DMTINTV   = WIN_127_128
#pragma config FSOSCEN   = ON
#pragma config IESO      = ON
#pragma config POSCMOD   = EC               /* external clock on OSC1           */
#pragma config OSCIOFNC  = OFF
#pragma config FCKSM     = CSECME
#pragma config WDTPS     = PS1048576
#pragma config WDTSPGM   = STOP
#pragma config WINDIS    = NORMAL
#pragma config FWDTEN    = OFF              /* watchdog off                     */
#pragma config FWDTWINSZ = WINSZ_25
#pragma config DMTCNT    = DMT31
#pragma config FDMTEN    = OFF              /* deadman timer off                */

/* DEVCFG0 - debug, flash */
#pragma config DEBUG     = OFF
#pragma config JTAGEN    = OFF              /* JTAG off, pins free for I/O      */
#pragma config ICESEL    = ICS_PGx1         /* PICkit on PGEC1/PGED1            */
#pragma config TRCEN     = ON
#pragma config BOOTISA   = MIPS32
#pragma config FECCCON   = OFF_UNLOCKED
#pragma config FSLEEP    = OFF
#pragma config DBGPER    = PG_ALL
#pragma config SMCLR     = MCLR_NORM
#pragma config SOSCGAIN  = GAIN_2X
#pragma config SOSCBOOST = ON
#pragma config POSCGAIN  = GAIN_2X
#pragma config POSCBOOST = ON
#pragma config EJTAGBEN  = NORMAL

/* DEVCP0 */
#pragma config CP        = OFF

/* SEQ3 */
#pragma config TSEQ      = 0xFFFF
#pragma config CSEQ      = 0xFFFF

/* ============================================================================
 * Wi-Fi network and the main loop
 * ========================================================================== */

#ifndef WIFI_SSID
#define WIFI_SSID           "DIGI-B94m"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD       "EeN7a74c"
#endif
#define HOSTNAME            "pic32-clock"

/* Runs while Delay_ms waits, e.g. while the Wi-Fi stick starts: the clock goes on */
static void idle(void)
{
    Clock_Task();
}

int main(void)
{
    System_Init();
    Board_Init();
    VGA_Init();                         /* 320 x 240 mode, waits for the FPGA */
    Clock_Init();
    Conn_Init(WIFI_SSID, WIFI_PASSWORD, HOSTNAME);
    Delay_SetIdle(idle);

    for (;;)
    {
        Clock_Task();
        Conn_Task();
        Online_Task();
    }
}
