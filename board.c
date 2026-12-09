/*******************************************************************************
 * board.c - the board's hardware (board.h): pin set-up, flash wait states,
 * core-timer delays, SPI1 and SPI2, bit-banged I2C, buttons, and the link to
 * the FPGA's 320 x 240 screen
 ******************************************************************************/
#include <xc.h>
#include <stdbool.h>
#include "board.h"

/* ============================================================================
 * Pin set-up (see the pin map in board.h)
 * ========================================================================== */

/* Pin masks per port */
#define PA_MEMWR        (1u << 0)
#define PA_UP_DOWN      ((1u << 2) | (1u << 3))
#define PA_ENTER        (1u << 4)
#define PD_SCK1         (1u << 1)
#define PD_SDI1         (1u << 2)
#define PD_SDO1         (1u << 3)
#define PE_DREQ         (1u << 5)
#define PE_I2C          ((1u << 6) | (1u << 7))
#define PG_SCK2         (1u << 6)
#define PG_SDI2         (1u << 7)
#define PG_SDO2         (1u << 8)
#define PG_MODE_VGA     (1u << 15)

void Board_Init(void)
{
    /* Digital mode for the analog-capable pins in use */
    ANSELACLR = PA_MEMWR | PA_UP_DOWN | PA_ENTER;
    ANSELECLR = PE_DREQ | PE_I2C;
    ANSELGCLR = PG_SCK2 | PG_SDI2 | PG_SDO2 | PG_MODE_VGA;

    /* Output levels before the drivers are switched on: all low
     * (MEMWR idle, MODE_VGA = 320 x 240 mode, I2C lines low when driven) */
    LATACLR = PA_MEMWR;
    LATDCLR = PD_SCK1 | PD_SDO1;
    LATECLR = PE_I2C;
    LATGCLR = PG_SCK2 | PG_SDO2 | PG_MODE_VGA;

    /* Outputs */
    TRISACLR = PA_MEMWR;
    TRISDCLR = PD_SCK1 | PD_SDO1;
    TRISGCLR = PG_SCK2 | PG_SDO2 | PG_MODE_VGA;

    /* Inputs; the I2C lines start released */
    TRISASET = PA_UP_DOWN | PA_ENTER;
    TRISDSET = PD_SDI1;
    TRISESET = PE_DREQ | PE_I2C;
    TRISGSET = PG_SDI2;

    /* Weak pulls: UP/DOWN switch to 3.3 V, ENTER to GND; I2C pull-up backup */
    CNPDASET = PA_UP_DOWN;
    CNPUASET = PA_ENTER;
    CNPUESET = PE_I2C;

    /* Peripheral Pin Select (writable: IOLOCK is clear after reset) */
    RPD3R = 0b0101;             /* RD3  <- SDO1 */
    SDI1R = 0b0000;             /* SDI1 <- RD2  */
    RPG8R = 0b0110;             /* RG8  <- SDO2 */
    SDI2R = 0b0001;             /* SDI2 <- RG7  */
}

/* ============================================================================
 * Core start-up
 * ========================================================================== */

void System_Init(void)
{
    PRECONbits.PFMWS  = 2;      /* 2 flash wait states: needed above 120 MHz  */
    PRECONbits.PREFEN = 3;      /* prefetch for all addresses                 */
}

/* ============================================================================
 * Busy-wait delays and time stamps from the core timer
 * ========================================================================== */

uint32_t Delay_GetTicks(void)
{
    return _CP0_GET_COUNT();
}

void Delay_Ticks(uint32_t ticks)
{
    uint32_t start = _CP0_GET_COUNT();

    while ((uint32_t)(_CP0_GET_COUNT() - start) < ticks)
    {
    }
}

void Delay_us(uint32_t us)
{
    Delay_Ticks(us * TICKS_PER_US);
}

static void (*idle)(void);

void Delay_SetIdle(void (*fn)(void))
{
    idle = fn;
}

void Delay_Idle(void)
{
    if (idle)
    {
        idle();
    }
}

void Delay_ms(uint32_t ms)
{
    while (ms--)
    {
        Delay_Ticks(TICKS_PER_MS);
        Delay_Idle();
    }
}

void Delay_Until(uint32_t deadline)
{
    while ((int32_t)(_CP0_GET_COUNT() - deadline) < 0)
    {
    }
}

uint32_t Delay_GetMs(void)
{
    static uint32_t last, rest, ms;
    uint32_t now = _CP0_GET_COUNT();

    rest += now - last;
    last  = now;
    ms   += rest / TICKS_PER_MS;
    rest %= TICKS_PER_MS;
    return ms;
}

/* ============================================================================
 * SPI1 and SPI2 master drivers (polled, 8-bit, mode 0)
 * ========================================================================== */

#define SPI_BRG_MAX     0x1FFFu         /* SPIxBRG is 13 bits wide */

/* BRG value for the fastest SCK that does not exceed sck_hz */
static uint32_t SPI_BrgFor(uint32_t sck_hz)
{
    uint32_t div;

    if (sck_hz == 0u)
    {
        return SPI_BRG_MAX;
    }
    div = (PBCLK2_HZ + 2u * sck_hz - 1u) / (2u * sck_hz);   /* round up */
    if (div > 0u)
    {
        div--;
    }
    return (div > SPI_BRG_MAX) ? SPI_BRG_MAX : div;
}

/* ---------------------------------------------------------------------------
 * SPI1 - FPGA link
 * ------------------------------------------------------------------------- */

void SPI1_Init(uint32_t sck_hz)
{
    SPI1CON  = 0;                   /* off; 8-bit, standard buffer, PBCLK2      */
    SPI1CON2 = 0;
    (void)SPI1BUF;                  /* empty the receive buffer                 */
    SPI1STATbits.SPIROV = 0;
    SPI1BRG = SPI_BrgFor(sck_hz);

    SPI1CON2bits.IGNROV = 1;        /* missed reads do not stop the transmitter */
    SPI1CONbits.MSTEN   = 1;        /* master                                   */
    SPI1CONbits.CKP     = 0;        /* SCK idles low                            */
    SPI1CONbits.CKE     = 1;        /* SDO changes on the falling SCK edge      */
    SPI1CONbits.SMP     = 0;        /* SDI sampled in the middle of the bit     */
    SPI1CONbits.ON      = 1;
}

uint8_t SPI1_Transfer(uint8_t data)
{
    SPI1BUF = data;
    while (!SPI1STATbits.SPIRBF)    /* set when all 8 bits are shifted         */
    {
    }
    return (uint8_t)SPI1BUF;
}

/* The FPGA's stream input misses bytes that follow each other too closely:
 * after each byte a gap of 'gap' NOPs, as the music player's stream code does */
void SPI1_Stream(uint8_t data, uint8_t gap)
{
    volatile uint8_t dummy;

    SPI1BUF = data;
    while (!SPI1STATbits.SPIRBF)
    {
    }
    dummy = (uint8_t)SPI1BUF;
    (void)dummy;
    while (gap--)
    {
        __asm__ volatile ("nop");
    }
}

/* ---------------------------------------------------------------------------
 * SPI2 - general purpose
 * ------------------------------------------------------------------------- */

void SPI2_Init(uint32_t sck_hz)
{
    SPI2CON  = 0;
    SPI2CON2 = 0;
    (void)SPI2BUF;
    SPI2STATbits.SPIROV = 0;
    SPI2BRG = SPI_BrgFor(sck_hz);

    SPI2CONbits.MSTEN = 1;
    SPI2CONbits.CKP   = 0;
    SPI2CONbits.CKE   = 1;
    SPI2CONbits.SMP   = 0;
    SPI2CONbits.ON    = 1;
}

uint8_t SPI2_Transfer(uint8_t data)
{
    SPI2BUF = data;
    while (!SPI2STATbits.SPIRBF)
    {
    }
    return (uint8_t)SPI2BUF;
}

uint8_t SPI2_Read(void)
{
    return SPI2_Transfer(0xFF);
}

/* ============================================================================
 * Bit-banged I2C master, SDA = RE6 (pin 4), SCL = RE7 (pin 5)
 *
 * Open drain by TRIS (board.h): LAT stays 0, TRIS = 0 pulls a line low,
 * TRIS = 1 releases it to the pull-up. PORTE reads the real line level.
 * ========================================================================== */

#define HALF_BIT_US     5u          /* ~100 kHz SCL */
#define STRETCH_MAX_US  1000u       /* longest SCL low time accepted from a slave */

static bool fault;                  /* SCL stuck low during the current transfer */

static void half_bit(void)
{
    Delay_us(HALF_BIT_US);
}

/* Releases SCL and waits until it is really high (rise time, clock stretching) */
static void scl_release(void)
{
    uint32_t waited = 0;

    I2C_SCL_RELEASE();
    while (!I2C_SCL_IN())
    {
        if (++waited > STRETCH_MAX_US)
        {
            fault = true;
            return;
        }
        Delay_us(1);
    }
}

void SoftI2C_Recover(void)
{
    uint8_t i;

    I2C_SDA_RELEASE();
    scl_release();
    half_bit();
    for (i = 0; i < 9u && !I2C_SDA_IN(); i++)   /* clock out the byte a slave still sends */
    {
        I2C_SCL_LOW();
        half_bit();
        scl_release();
        half_bit();
    }
    I2C_SDA_LOW();                  /* START then STOP with SCL high resets all slaves */
    half_bit();
    I2C_SDA_RELEASE();
    half_bit();
}

/* START from an idle bus; false if a slave holds SDA low */
static bool start(void)
{
    fault = false;
    I2C_SDA_RELEASE();
    scl_release();
    half_bit();
    if (fault || !I2C_SDA_IN())
    {
        return false;
    }
    I2C_SDA_LOW();
    half_bit();
    I2C_SCL_LOW();
    half_bit();
    return true;
}

/* Repeated START; SCL is low on entry */
static void restart(void)
{
    I2C_SDA_RELEASE();
    half_bit();
    scl_release();
    half_bit();
    I2C_SDA_LOW();
    half_bit();
    I2C_SCL_LOW();
    half_bit();
}

/* STOP; SCL is low on entry */
static void stop(void)
{
    I2C_SDA_LOW();
    half_bit();
    scl_release();
    half_bit();
    I2C_SDA_RELEASE();
    half_bit();
}

/* Sends one byte; true if the slave acknowledged */
static bool write_byte(uint8_t byte)
{
    uint8_t mask;
    bool    ack;

    for (mask = 0x80u; mask; mask >>= 1)
    {
        if (byte & mask)
        {
            I2C_SDA_RELEASE();
        }
        else
        {
            I2C_SDA_LOW();
        }
        half_bit();
        scl_release();
        half_bit();
        I2C_SCL_LOW();
    }
    I2C_SDA_RELEASE();              /* slave drives the ACK bit */
    half_bit();
    scl_release();
    half_bit();
    ack = !I2C_SDA_IN();
    I2C_SCL_LOW();
    return ack && !fault;
}

/* Receives one byte; ack = true for every byte except the last */
static uint8_t read_byte(bool ack)
{
    uint8_t byte = 0;
    uint8_t i;

    I2C_SDA_RELEASE();
    for (i = 0; i < 8u; i++)
    {
        half_bit();
        scl_release();
        half_bit();
        byte = (uint8_t)((byte << 1) | (I2C_SDA_IN() ? 1u : 0u));
        I2C_SCL_LOW();
    }
    if (ack)
    {
        I2C_SDA_LOW();
    }
    half_bit();
    scl_release();
    half_bit();
    I2C_SCL_LOW();
    I2C_SDA_RELEASE();
    return byte;
}

static bool write_regs(uint8_t dev, uint8_t reg, const uint8_t *buf, uint8_t n)
{
    bool    ok = start() && write_byte((uint8_t)(dev << 1)) && write_byte(reg);
    uint8_t i;

    for (i = 0; ok && i < n; i++)
    {
        ok = write_byte(buf[i]);
    }
    stop();
    return ok && !fault;
}

static bool read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint8_t n)
{
    bool    ok = start() && write_byte((uint8_t)(dev << 1)) && write_byte(reg);
    uint8_t i;

    if (ok)
    {
        restart();
        ok = write_byte((uint8_t)((dev << 1) | 1u));
    }
    for (i = 0; ok && i < n; i++)
    {
        buf[i] = read_byte(i + 1u < n);
    }
    stop();
    return ok && !fault;
}

bool SoftI2C_WriteRegs(uint8_t dev, uint8_t reg, const uint8_t *buf, uint8_t n)
{
    if (write_regs(dev, reg, buf, n))
    {
        return true;
    }
    SoftI2C_Recover();
    return write_regs(dev, reg, buf, n);
}

bool SoftI2C_ReadRegs(uint8_t dev, uint8_t reg, uint8_t *buf, uint8_t n)
{
    if (read_regs(dev, reg, buf, n))
    {
        return true;
    }
    SoftI2C_Recover();
    return read_regs(dev, reg, buf, n);
}

/* ============================================================================
 * Debounced UP / DOWN / ENTER (RA2 / RA3 / RA4)
 * ========================================================================== */

#define DEBOUNCE_MS      20u
#define REPEAT_DELAY_MS  450u       /* hold time before auto-repeat */
#define REPEAT_SLOW_MS   140u
#define REPEAT_FAST_MS   45u
#define FAST_AFTER_MS    2000u      /* held this long: fast repeat */

typedef struct
{
    BTN_EVENT event;
    bool      repeat;               /* auto-repeat while held */
    bool      raw;                  /* last sample, true = pressed */
    bool      down;                 /* debounced state */
    uint32_t  raw_ms;               /* time of the last raw change */
    uint32_t  down_ms;              /* time of the debounced press */
    uint32_t  next_ms;              /* next auto-repeat */
} BUTTON;

static BUTTON button[3] =
{
    { BTN_UP,    true,  false, false, 0, 0, 0 },    /* BUTTON1, RA2 */
    { BTN_DOWN,  true,  false, false, 0, 0, 0 },    /* BUTTON2, RA3 */
    { BTN_ENTER, false, false, false, 0, 0, 0 },    /* BUTTON3, RA4 */
};

BTN_EVENT Btn_Poll(uint32_t now)
{
    bool    pressed[3];
    uint8_t i;

    pressed[0] = BUTTON1_PRESSED();
    pressed[1] = BUTTON2_PRESSED();
    pressed[2] = BUTTON3_PRESSED();

    for (i = 0; i < 3u; i++)
    {
        BUTTON *b = &button[i];

        if (pressed[i] != b->raw)
        {
            b->raw    = pressed[i];
            b->raw_ms = now;
        }
        if (b->raw != b->down && now - b->raw_ms >= DEBOUNCE_MS)
        {
            b->down = b->raw;
            if (b->down)
            {
                b->down_ms = now;
                b->next_ms = now + REPEAT_DELAY_MS;
                return b->event;
            }
        }
        else if (b->down && b->raw && b->repeat && (int32_t)(now - b->next_ms) >= 0)
        {                           /* still held: not a release seen after a long page draw */
            b->next_ms = now + (now - b->down_ms >= FAST_AFTER_MS ? REPEAT_FAST_MS : REPEAT_SLOW_MS);
            return b->event;
        }
    }
    return BTN_NONE;
}

/* ============================================================================
 * PIC32MZ -> FPGA frame-buffer link, 320 x 240 (protocol in board.h)
 * ========================================================================== */

#define NS_TO_TICKS(ns)     (((ns) * TICKS_PER_US + 999u) / 1000u)  /* round up */

void VGA_Init(void)
{
    MEMWR_LOW();
    MODE_VGA_LOW();                         /* 320 x 240, RGB565             */
    Delay_ms(VGA_STARTUP_MS);               /* pixels sent earlier are lost  */
    SPI1_Init(VGA_SPI_CLOCK_HZ);
}

void VGA_WritePixel(uint32_t address, uint16_t color)
{
    if (address >= (uint32_t)VGA_PIXELS)
    {
        return;
    }

    SPI1_Transfer((uint8_t)(address >> 16));
    SPI1_Transfer((uint8_t)(address >> 8));
    SPI1_Transfer((uint8_t)address);
    SPI1_Transfer((uint8_t)(color >> 8));
    SPI1_Transfer((uint8_t)color);

    MEMWR_HIGH();                           /* FPGA stores the pixel */
    Delay_Ticks(NS_TO_TICKS(VGA_STROBE_NS));
    MEMWR_LOW();
    Delay_Ticks(NS_TO_TICKS(VGA_RECOVERY_NS));
}

void VGA_Fill(uint32_t address, uint32_t count, uint16_t color)
{
    while (count--)
    {
        VGA_WritePixel(address++, color);
    }
}
