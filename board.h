/*******************************************************************************
 * board.h - the board's hardware (board.c): pins, clocks, delays, SPI, soft
 * I2C, buttons, and the link to the FPGA's 320 x 240 screen
 *
 * The pin macros need <xc.h>: the files that use them include it first.
 ******************************************************************************/
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Pin map of the PIC32MZ2048EFH144 on the FPGA VGA board
 *
 *   Signal     Pin    Dir  Function
 *   ---------  -----  ---  ------------------------------------------------
 *   SCK1       RD1    out  SPI1 clock -> FPGA          (fixed SCK1 pin)
 *   SDO1       RD3    out  SPI1 data  -> FPGA          (PPS: RPD3R = SDO1)
 *   SDI1       RD2    in   SPI1 data  <- FPGA, unused  (PPS: SDI1R = RPD2)
 *   MEMWR      RA0    out  pixel write strobe -> FPGA
 *   MODE_VGA   RG15   out  display mode -> FPGA, 0 = 320 x 240 x 16 bit,
 *                          1 = 640 x 480 x 24 bit (FPGA clock module)
 *   DREQ       RE5    in   data request <- FPGA (stream flow control)
 *   SDA        RE6    i/o  DS3231 I2C data,  open drain, 4.7k pull-up
 *   SCL        RE7    i/o  DS3231 I2C clock, open drain, 4.7k pull-up
 *   BUTTON1-2  RA2-3  in   UP, DOWN: high when pressed (pull-downs on)
 *   BUTTON3    RA4    in   ENTER: low when pressed (pull-up on)
 *   SCK2       RG6    out  SPI2 clock                  (fixed SCK2 pin)
 *   SDO2       RG8    out  SPI2 data out               (PPS: RPG8R = SDO2)
 *   SDI2       RG7    in   SPI2 data in                (PPS: SDI2R = RPG7)
 *   USBID      RF3    out  driven low by usb_host.c: the PIC is the USB host
 *   D+, D-, VBUS          dedicated USB pins: the Wi-Fi stick; VBUS is 5 V from the board
 *
 * All other pins keep their reset state (input).
 * ========================================================================== */

/* Outputs - SET/CLR/INV registers change one pin without read-modify-write */
#define MEMWR_HIGH()        (LATASET = 1u << 0)
#define MEMWR_LOW()         (LATACLR = 1u << 0)

#define MODE_VGA_HIGH()     (LATGSET = 1u << 15)
#define MODE_VGA_LOW()      (LATGCLR = 1u << 15)

/* DS3231 I2C, open drain: LAT stays 0, TRIS = 0 pulls low, TRIS = 1 releases */
#define I2C_SDA_LOW()       (TRISECLR = 1u << 6)
#define I2C_SDA_RELEASE()   (TRISESET = 1u << 6)
#define I2C_SCL_LOW()       (TRISECLR = 1u << 7)
#define I2C_SCL_RELEASE()   (TRISESET = 1u << 7)

/* Inputs */
#define DREQ_IN()           (PORTEbits.RE5)
#define I2C_SDA_IN()        (PORTEbits.RE6)
#define I2C_SCL_IN()        (PORTEbits.RE7)
#define BUTTON1_IN()        (PORTAbits.RA2)     /* UP    */
#define BUTTON2_IN()        (PORTAbits.RA3)     /* DOWN  */
#define BUTTON3_IN()        (PORTAbits.RA4)     /* ENTER */

/* Pressed levels: UP and DOWN switch to 3.3 V, ENTER switches to GND */
#define BUTTON1_PRESSED()   (BUTTON1_IN() == 1u)
#define BUTTON2_PRESSED()   (BUTTON2_IN() == 1u)
#define BUTTON3_PRESSED()   (BUTTON3_IN() == 0u)

/* Pin directions, digital mode, start levels (all outputs low) and PPS. */
void Board_Init(void);

/* ============================================================================
 * Clock frequencies and core start-up
 * ========================================================================== */

/* Clock tree: SYSCLK from the configuration bits (main.c), peripheral buses
 * at their reset divider (/2). */
#define SYS_CLK_HZ      200000000UL         /* CPU clock                        */
#define PBCLK2_HZ       (SYS_CLK_HZ / 2u)   /* 100 MHz, clocks SPI1 and SPI2    */
#define CORE_TIMER_HZ   (SYS_CLK_HZ / 2u)   /* 100 MHz, CP0 Count register      */

/* Flash wait states and prefetch for 200 MHz. Call first in main(). */
void System_Init(void);

/* ============================================================================
 * Busy-wait delays and time stamps from the core timer
 *
 * The CP0 Count register counts at 100 MHz (10 ns per tick) and wraps every
 * 42.9 s. The functions handle the wrap: Delay_Ticks() for waits up to 42 s,
 * Delay_Until() for deadlines up to 21 s ahead. Delay_GetMs() keeps counting
 * across wraps if it is called at least every 40 s.
 * ========================================================================== */

#define TICKS_PER_US    (CORE_TIMER_HZ / 1000000UL)     /* 100     */
#define TICKS_PER_MS    (CORE_TIMER_HZ / 1000UL)        /* 100 000 */

uint32_t Delay_GetTicks(void);              /* current tick count               */
void     Delay_Ticks(uint32_t ticks);       /* wait 'ticks' x 10 ns             */
void     Delay_us(uint32_t us);             /* up to 40 000 000 us              */
void     Delay_ms(uint32_t ms);
void     Delay_Until(uint32_t deadline);    /* wait until the tick count passes */
uint32_t Delay_GetMs(void);                 /* milliseconds since start-up      */

/* A function Delay_ms runs once a millisecond while it waits (and Delay_Idle
 * runs), so other work goes on during long waits; NULL for none. */
void     Delay_SetIdle(void (*fn)(void));
void     Delay_Idle(void);

/* ============================================================================
 * SPI1 and SPI2 master drivers (polled, 8-bit)
 *
 *   SPI1  link to the FPGA: frame buffer (320 x 240) and clock module (640 x 480)
 *   SPI2  general-purpose port, e.g. SD card (not used by this demo)
 *
 * Both use SPI mode 0, MSB first: SCK idles low, the PIC changes SDO on the
 * falling edge, the receiver samples on the rising edge.
 * SCK = PBCLK2 / (2 x (BRG + 1)); with PBCLK2 = 100 MHz the maximum is 50 MHz.
 * Pins and PPS are set in Board_Init().
 * ========================================================================== */

/* Start the port. SCK is the fastest rate not above sck_hz. */
void    SPI1_Init(uint32_t sck_hz);
void    SPI2_Init(uint32_t sck_hz);

/* Send one byte and return the byte received at the same time. */
uint8_t SPI1_Transfer(uint8_t data);
void    SPI1_Stream(uint8_t data, uint8_t gap);   /* byte, then gap NOPs: the FPGA's stream input */
uint8_t SPI2_Transfer(uint8_t data);

/* Receive one byte (sends 0xFF). */
uint8_t SPI2_Read(void);

/* ============================================================================
 * Bit-banged I2C master, SDA = RE6 (pin 4), SCL = RE7 (pin 5)
 *
 * About 100 kHz. Pins are set up in Board_Init(). A failed transfer runs the
 * bus recovery and is retried once.
 * ========================================================================== */

/* Frees a slave stuck mid-byte (e.g. after a PIC reset). Call once at start. */
void SoftI2C_Recover(void);

/* Register access for 7-bit device address dev; false = no ACK or bus fault */
bool SoftI2C_WriteRegs(uint8_t dev, uint8_t reg, const uint8_t *buf, uint8_t n);
bool SoftI2C_ReadRegs(uint8_t dev, uint8_t reg, uint8_t *buf, uint8_t n);

/* ============================================================================
 * Debounced UP / DOWN / ENTER (RA2 / RA3 / RA4)
 *
 * UP and DOWN repeat while held: after 0.45 s every 140 ms, after 2 s every
 * 45 ms. Pins are set up in Board_Init().
 * ========================================================================== */

typedef enum
{
    BTN_NONE = 0,
    BTN_UP,                     /* RA2: value + 1 */
    BTN_DOWN,                   /* RA3: value - 1 */
    BTN_ENTER
} BTN_EVENT;

/* At most one event per call; now_ms from Delay_GetMs(). */
BTN_EVENT Btn_Poll(uint32_t now_ms);

/* ============================================================================
 * PIC32MZ -> FPGA frame-buffer link, 320 x 240, 16-bit colour
 *
 * HOW THE DISPLAY WORKS
 *
 * The picture lives in the FPGA's frame buffer. The FPGA reads that memory
 * out to the monitor by itself, all the time; the PIC never generates video
 * timing, it only writes pixels into the memory. A written pixel appears on
 * the next refresh. There is no vsync signal, so a change can show up part
 * way down a frame.
 *
 *     PIC32MZ                          FPGA
 *     SCK1     RD1  --------------->   SPI receiver --+
 *     SDO1     RD3  --------------->                  +--> frame buffer --> monitor
 *     MEMWR    RA0  --------------->   write strobe --+
 *     MODE_VGA RG15 --------------->   0 = 320 x 240, 16-bit colour
 *
 * Memory layout: one 16-bit word per pixel, row after row.
 *
 *     address = y * 320 + x                 x = 0..319, y = 0..239
 *
 *                x = 0      x = 1             x = 319
 *     y = 0     [    0 ]   [    1 ]   ...   [   319 ]
 *     y = 1     [  320 ]   [  321 ]   ...   [   639 ]
 *       ...
 *     y = 239   [76480 ]   [76481 ]   ...   [ 76799 ]
 *
 * Pixel colour, RGB565:
 *
 *     bit  15 ......... 11  10 .......... 5  4 ........... 0
 *          red (5 bits)     green (6 bits)   blue (5 bits)
 *
 * Writing one pixel: 5 bytes on SPI1, most significant bit first, then a
 * pulse on MEMWR:
 *
 *     byte 1      byte 2      byte 3      byte 4      byte 5
 *     A[23:16]    A[15:8]     A[7:0]      C[15:8]     C[7:0]
 *     \______ address (24 bits) _____/    \_ colour (16) _/
 *
 *     SCK    __|^|_|^|_ ..... _|^|_|^|_______________________
 *     SDO    ==X A23 X A22 X ... X C1 X C0 X==================
 *     MEMWR  _____________________________/^^^^^^^^\__________
 *                                          VGA_STROBE_NS
 *
 * SPI mode 0: SCK idles low, the PIC changes SDO on the falling edge and the
 * FPGA samples it on the rising edge. There is no chip select. The MEMWR
 * pulse ends the packet and makes the FPGA write the colour to the address
 * it has just received.
 *
 * Speed (estimate): the 40 bits take 0.8 us at 50 MHz; with byte handling and
 * the MEMWR pulse a pixel takes roughly 1.5 us, so a full-screen fill takes
 * about 0.1 s.
 * ========================================================================== */

#define VGA_WIDTH           320
#define VGA_HEIGHT          240
#define VGA_PIXELS          (VGA_WIDTH * VGA_HEIGHT)    /* 76 800 */

/* Frame-buffer address of pixel (x, y) */
#define VGA_ADDRESS(x, y)   ((uint32_t)(y) * VGA_WIDTH + (uint32_t)(x))

/* Link timing - lower the clock or lengthen the pulses if pixels go missing */
#define VGA_SPI_CLOCK_HZ    50000000UL  /* SPI1 clock                             */
#define VGA_STROBE_NS       100u        /* MEMWR high time                        */
#define VGA_RECOVERY_NS     100u        /* MEMWR low time before the next packet  */
#define VGA_STARTUP_MS      1000u       /* FPGA configuration time after power-up */

/* Select the 320 x 240 x 16-bit mode, wait VGA_STARTUP_MS for the FPGA and
 * start SPI1. Call after Board_Init(). */
void VGA_Init(void);

/* Write one pixel. Addresses outside the frame buffer are ignored. */
void VGA_WritePixel(uint32_t address, uint16_t color);

/* Write 'count' consecutive pixels starting at 'address'. */
void VGA_Fill(uint32_t address, uint32_t count, uint16_t color);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_H */
