/*******************************************************************************
 * clock.c - the Windows 7 clock (clock.h): calendar, DS3231, the link to the
 * FPGA's clock module, and the application
 ******************************************************************************/
#include <xc.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "clock.h"
#include "gfx.h"
#include "online.h"

/* ============================================================================
 * Gregorian date helpers for 2000..2099
 * ========================================================================== */

uint8_t Cal_DaysInMonth(uint8_t year, uint8_t month)
{
    static const uint8_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    if (month == 2u && (year & 3u) == 0u)   /* every 4th year is leap in 2000..2099 */
    {
        return 29;
    }
    return days[(month + 11u) % 12u];
}

/* Sakamoto's method */
uint8_t Cal_Weekday(uint8_t year, uint8_t month, uint8_t day)
{
    static const uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    uint32_t y = 2000u + year - (month < 3u ? 1u : 0u);

    return (uint8_t)((y + y / 4u - y / 100u + y / 400u + t[(month + 11u) % 12u] + day) % 7u);
}

bool Cal_IsValid(const CLK_DATETIME *t)
{
    return t->year < 100u && t->month >= 1u && t->month <= 12u &&
           t->day >= 1u && t->day <= Cal_DaysInMonth(t->year, t->month) &&
           t->hour < 24u && t->minute < 60u && t->second < 60u;
}

void Cal_ClampDay(CLK_DATETIME *t)
{
    uint8_t last = Cal_DaysInMonth(t->year, t->month);

    if (t->day > last)
    {
        t->day = last;
    }
}

void Cal_AddSecond(CLK_DATETIME *t)
{
    if (++t->second < 60u) return;
    t->second = 0;
    if (++t->minute < 60u) return;
    t->minute = 0;
    if (++t->hour < 24u) return;
    t->hour = 0;
    if (++t->day <= Cal_DaysInMonth(t->year, t->month)) return;
    t->day = 1;
    if (++t->month <= 12u) return;
    t->month = 1;
    t->year  = (uint8_t)((t->year + 1u) % 100u);
}

/* ============================================================================
 * DS3231 RTC on the soft I2C bus (address 0x68)
 * ========================================================================== */

#define DS3231_ADDR     0x68u
#define REG_TIME        0x00u   /* seconds .. year, 7 registers */
#define REG_ALARM1      0x07u   /* 4 + 3 alarm registers, reused for the settings */
#define REG_CONTROL     0x0Eu
#define REG_STATUS      0x0Fu

#define CONTROL_INIT    0x1Cu   /* oscillator on, INTCN = 1, alarm interrupts off */
#define STATUS_OSF      0x80u   /* oscillator stopped: time is not valid */
#define STATUS_EN32K    0x08u

#define SET_MAGIC       0xCAu
#define SET_MAGIC_V4    0xC9u   /* the same layout, saved when automatic was the default */
#define SET_MAGIC_V2    0xC8u   /* alarm 2 only: magic, flags, ~flags */
#define SET_MAGIC_V1    0xC7u   /* the same, saved when Sunday was the default */
#define SET_WIDE        0x01u
#define SET_HOUR12      0x02u
#define SET_MONDAY      0x04u
#define SET_HU          0x08u
#define SET_MANUAL      0x10u

static uint8_t bcd2bin(uint8_t b) { return (uint8_t)((b >> 4) * 10u + (b & 0x0Fu)); }
static uint8_t bin2bcd(uint8_t v) { return (uint8_t)(((v / 10u) << 4) | (v % 10u)); }

bool DS3231_Init(void)
{
    uint8_t control = CONTROL_INIT;

    return SoftI2C_WriteRegs(DS3231_ADDR, REG_CONTROL, &control, 1);
}

bool DS3231_ReadTime(CLK_DATETIME *t)
{
    uint8_t r[7];

    if (!SoftI2C_ReadRegs(DS3231_ADDR, REG_TIME, r, 7))
    {
        return false;
    }
    t->second = bcd2bin(r[0] & 0x7Fu);
    t->minute = bcd2bin(r[1] & 0x7Fu);
    if (r[2] & 0x40u)                           /* 12-hour mode, set by other software */
    {
        t->hour = (uint8_t)(bcd2bin(r[2] & 0x1Fu) % 12u + ((r[2] & 0x20u) ? 12u : 0u));
    }
    else
    {
        t->hour = bcd2bin(r[2] & 0x3Fu);
    }
    t->day   = bcd2bin(r[4] & 0x3Fu);
    t->month = bcd2bin(r[5] & 0x1Fu);           /* century bit ignored */
    t->year  = bcd2bin(r[6]);
    return Cal_IsValid(t);
}

bool DS3231_SetTime(const CLK_DATETIME *t)
{
    uint8_t r[7];
    uint8_t status;

    r[0] = bin2bcd(t->second);
    r[1] = bin2bcd(t->minute);
    r[2] = bin2bcd(t->hour);                    /* 24-hour mode */
    r[3] = (uint8_t)(Cal_Weekday(t->year, t->month, t->day) + 1u);   /* 1 = Sunday */
    r[4] = bin2bcd(t->day);
    r[5] = bin2bcd(t->month);
    r[6] = bin2bcd(t->year);

    if (!SoftI2C_WriteRegs(DS3231_ADDR, REG_TIME, r, 7) ||
        !SoftI2C_ReadRegs(DS3231_ADDR, REG_STATUS, &status, 1))
    {
        return false;
    }
    status &= STATUS_EN32K;                     /* clear OSF and the alarm flags */
    return SoftI2C_WriteRegs(DS3231_ADDR, REG_STATUS, &status, 1);
}

bool DS3231_TimeLost(bool *lost)
{
    uint8_t status;

    if (!SoftI2C_ReadRegs(DS3231_ADDR, REG_STATUS, &status, 1))
    {
        return false;
    }
    *lost = (status & STATUS_OSF) != 0u;
    return true;
}

static uint8_t sum(const uint8_t *r, uint8_t n)
{
    uint8_t s = 0;

    while (n--)
    {
        s = (uint8_t)(s + *r++);
    }
    return s;
}

bool DS3231_LoadSettings(CLK_SETTINGS *s)
{
    uint8_t r[7];                               /* 0x07 .. 0x0D */

    s->wide   = CLK_DEFAULT_WIDE != 0;
    s->hour12 = CLK_DEFAULT_HOUR12 != 0;
    s->monday = CLK_DEFAULT_MONDAY != 0;
    s->hu     = CLK_DEFAULT_HU != 0;
    s->manual = CLK_DEFAULT_MANUAL != 0;
    s->lat    = CLK_DEFAULT_LAT;
    s->lon    = CLK_DEFAULT_LON;

    if (!SoftI2C_ReadRegs(DS3231_ADDR, REG_ALARM1, r, 7))
    {
        return false;
    }
    if ((r[4] == SET_MAGIC || r[4] == SET_MAGIC_V4) && sum(r, 7) == 0xFFu)
    {
        int16_t lat = (int16_t)(r[0] << 8 | r[1]), lon = (int16_t)(r[2] << 8 | r[3]);

        s->wide   = (r[5] & SET_WIDE) != 0u;
        s->hour12 = (r[5] & SET_HOUR12) != 0u;
        s->monday = (r[5] & SET_MONDAY) != 0u;
        s->hu     = (r[5] & SET_HU) != 0u;
        s->manual = (r[5] & SET_MANUAL) != 0u;
        if (lat >= -9000 && lat <= 9000 && lon >= -18000 && lon <= 18000)
        {
            s->lat = lat;
            s->lon = lon;
        }
        if (r[4] == SET_MAGIC_V4 && !s->manual && CLK_DEFAULT_MANUAL)  /* to the default place */
        {
            s->manual = true;
            s->lat    = CLK_DEFAULT_LAT;
            s->lon    = CLK_DEFAULT_LON;
        }
    }
    else if ((r[4] == SET_MAGIC_V2 || r[4] == SET_MAGIC_V1) && r[6] == (uint8_t)~r[5])
    {
        s->wide   = (r[5] & SET_WIDE) != 0u;
        s->hour12 = (r[5] & SET_HOUR12) != 0u;
        if (r[4] == SET_MAGIC_V2)       /* the first build's settings: the week start stays Monday */
        {
            s->monday = (r[5] & SET_MONDAY) != 0u;
        }
    }
    return true;
}

bool DS3231_SaveSettings(const CLK_SETTINGS *s)
{
    uint8_t r[7];

    r[0] = (uint8_t)((uint16_t)s->lat >> 8);
    r[1] = (uint8_t)s->lat;
    r[2] = (uint8_t)((uint16_t)s->lon >> 8);
    r[3] = (uint8_t)s->lon;
    r[4] = SET_MAGIC;
    r[5] = (uint8_t)((s->wide ? SET_WIDE : 0u) | (s->hour12 ? SET_HOUR12 : 0u) | (s->monday ? SET_MONDAY : 0u) |
                     (s->hu ? SET_HU : 0u) | (s->manual ? SET_MANUAL : 0u));
    r[6] = (uint8_t)(0xFFu - sum(r, 6));
    return SoftI2C_WriteRegs(DS3231_ADDR, REG_ALARM1, r, 7);
}

/* ============================================================================
 * PIC32 -> FPGA clock module: MODE_VGA, time packets, rectangles
 * ========================================================================== */

static const uint8_t sync[4] = { 0xA5, 0x5A, 0xC3, 0x3C };
static uint8_t       seq;

/* Each mode has its own SPI1 clock: the 320 x 240 pixel writes run at
 * VGA_SPI_CLOCK_HZ, the stream into the FPGA's clock module slower */
void ClkLink_Screen(CLK_SCREEN screen)
{
    if (screen == CLK_SCREEN_640)
    {
        SPI1_Init(CLK_LINK_SPI_HZ);
        MODE_VGA_HIGH();
    }
    else
    {
        SPI1_Init(VGA_SPI_CLOCK_HZ);
        MODE_VGA_LOW();
    }
}

void ClkLink_Build(uint8_t *p, const CLK_DATETIME *t, const CLK_SETTINGS *s, bool run)
{
    uint8_t prev_month = (uint8_t)(t->month == 1u ? 12u : t->month - 1u);
    uint8_t prev_year  = (uint8_t)(t->month == 1u ? (t->year + 99u) % 100u : t->year);
    uint8_t week_start = s->monday ? 1u : 0u;
    uint8_t lead       = (uint8_t)((Cal_Weekday(t->year, t->month, 1) + 7u - week_start) % 7u);
    uint8_t sum        = 0;
    uint8_t i;

#if CLK_CAL_FULL_LEAD_ROW
    if (lead == 0u)
    {
        lead = 7;
    }
#endif
    for (i = 0; i < 4u; i++)
    {
        p[i] = sync[i];
    }
    p[4]  = (uint8_t)((run ? CLK_PKT_FLAG_RUN : 0u) | (s->wide ? CLK_PKT_FLAG_WIDE : 0u) |
                      (s->hour12 ? CLK_PKT_FLAG_H12 : 0u) | (s->monday ? CLK_PKT_FLAG_MONDAY : 0u) |
                      (s->hu ? CLK_PKT_FLAG_HU : 0u));
    p[5]  = t->hour;
    p[6]  = t->minute;
    p[7]  = t->second;
    p[8]  = t->day;
    p[9]  = t->month;
    p[10] = t->year;
    p[11] = Cal_Weekday(t->year, t->month, t->day);
    p[12] = lead;
    p[13] = Cal_DaysInMonth(t->year, t->month);
    p[14] = Cal_DaysInMonth(prev_year, prev_month);
    p[15] = seq++;
    for (i = 4; i < CLK_PKT_LEN - 1; i++)
    {
        sum = (uint8_t)(sum + p[i]);
    }
    p[16] = (uint8_t)(0u - sum);
}

/* One stream byte: waits while DREQ is low (false after timeout_ms), then the
 * byte and the gap the FPGA's stream input needs */
static bool put(uint8_t b, uint32_t timeout_ms)
{
    uint32_t start;

    if (!DREQ_IN())
    {
        start = Delay_GetMs();
        while (!DREQ_IN())
        {
            if (Delay_GetMs() - start >= timeout_ms)
            {
                return false;
            }
        }
    }
    SPI1_Stream(b, CLK_LINK_GAP_NOPS);
    return true;
}

bool ClkLink_Send(const CLK_DATETIME *t, const CLK_SETTINGS *s, bool run)
{
    uint8_t p[CLK_PKT_LEN];
    uint8_t i;

    ClkLink_Build(p, t, s, run);
    for (i = 0; i < CLK_PKT_LEN; i++)
    {
        if (!put(p[i], CLK_DREQ_TIMEOUT_MS))
        {
            return false;               /* a cut packet: the FPGA drops it by its check */
        }
    }
    return true;
}

bool ClkLink_Rect(int x, int y, int w, int h, const uint32_t *px, int stride)
{
    uint8_t hd[13] = { 0xA5, 0x5A, 0xC3, 0x3B };
    uint8_t sum = 0, i;
    int     r, c;

    hd[4]  = (uint8_t)(x >> 8); hd[5]  = (uint8_t)x;
    hd[6]  = (uint8_t)(y >> 8); hd[7]  = (uint8_t)y;
    hd[8]  = (uint8_t)(w >> 8); hd[9]  = (uint8_t)w;
    hd[10] = (uint8_t)(h >> 8); hd[11] = (uint8_t)h;
    for (i = 4; i < 12u; i++)
    {
        sum = (uint8_t)(sum + hd[i]);
    }
    hd[12] = (uint8_t)(0u - sum);
    for (i = 0; i < sizeof hd; i++)
    {
        if (!put(hd[i], CLK_RECT_TIMEOUT_MS))
        {
            return false;
        }
    }
    for (r = 0; r < h; r++)
    {
        const uint32_t *p = px + r * stride;

        for (c = 0; c < w; c++)         /* the FPGA gives a cut rectangle up after 0.1 s */
        {
            if (!put((uint8_t)(p[c] >> 16), CLK_RECT_TIMEOUT_MS) ||
                !put((uint8_t)(p[c] >> 8), CLK_RECT_TIMEOUT_MS) ||
                !put((uint8_t)p[c], CLK_RECT_TIMEOUT_MS))
            {
                return false;
            }
        }
    }
    return true;
}

/* ============================================================================
 * Windows 7 style clock: the FPGA clock, forecast report, setup
 *
 * Run:     the DS3231 is read every CLK_RTC_POLL_MS; each new second goes to
 *          the FPGA as a time packet. After each full redraw of the clock the
 *          PIC adds its side panels (pages.c); they are drawn again when the
 *          weather or the connection changes, the countdown to the next
 *          report every second. UP/DOWN: the forecast report now. ENTER: setup.
 * Report:  the temperature page for CLK_REPORT_TEMP_S, the precipitation
 *          page for CLK_REPORT_RAIN_S, then the clock for CLK_REPORT_EVERY_S,
 *          counted in RTC seconds. UP/DOWN skips to the next page.
 * Time:    once the network time is known, the DS3231 follows it in the
 *          location's local time (tz.c), summer time included.
 * Setup:   on the PIC's 320 x 240 screen. ENTER steps through the fields,
 *          UP/DOWN change the selected one. The edited time keeps running.
 *          Beside Location: the town nearest to the coordinates set by hand,
 *          or the place found automatically; the hint line says how.
 * No RTC:  error screen, retried every second.
 * ========================================================================== */

/* Colours of the setup screen: Windows 7 look */
#define COL_BG          RGB565(0xF4, 0xF7, 0xFC)
#define COL_TITLE_TOP   RGB565(0x6A, 0x9C, 0xDA)
#define COL_TITLE_BOT   RGB565(0x2D, 0x62, 0xAC)
#define COL_TITLE_FG    RGB565(0xFF, 0xFF, 0xFF)
#define COL_LABEL       RGB565(0x4C, 0x4C, 0x4C)
#define COL_VALUE       RGB565(0x10, 0x10, 0x10)
#define COL_DIM         RGB565(0x8C, 0x8C, 0x8C)
#define COL_SEL_BG      RGB565(0xDC, 0xEB, 0xFC)
#define COL_SEL_EDGE    RGB565(0x5B, 0x96, 0xDC)
#define COL_LINE        RGB565(0xD2, 0xDB, 0xE8)
#define COL_HINT        RGB565(0x6E, 0x6E, 0x6E)
#define COL_WARN        RGB565(0xC4, 0x1E, 0x1E)

/* Setup layout, 320 x 240 */
#define TITLE_H         24
#define TITLE_X         10
#define VERSION_X       260         /* the version, right aligned up to 320 - TITLE_X */
#define ROW_TOP         27
#define ROW_PITCH       19
#define ROW_H           18
#define LABEL_X         8
#define VALUE_X         104
#define PAD             3           /* text inset inside a value box */
#define SEP_W           10          /* ':' '-' '.' between number boxes */
#define LINE_Y          219
#define HINT_Y          221
#define HINT_H          19

typedef enum { ST_BOOT, ST_RUN, ST_PAGE, ST_SETUP, ST_NO_RTC } STATE;

typedef enum
{
    F_HOUR, F_MINUTE, F_SECOND,
    F_YEAR, F_MONTH, F_DAY,
    F_FORMAT, F_WEEK, F_SCREEN, F_LANG, F_PLACE,
    F_LAT, F_LAT_FRAC, F_LAT_NS,
    F_LON, F_LON_FRAC, F_LON_EW,
    F_EXIT,
    F_COUNT
} FIELD;

enum { ROW_TIME, ROW_DATE, ROW_FORMAT, ROW_WEEK, ROW_SCREEN, ROW_LANG, ROW_PLACE, ROW_LAT, ROW_LON,
       ROW_EXIT, ROW_COUNT };

static const TEXT row_label[ROW_COUNT] =
{
    T_S_TIME, T_S_DATE, T_S_CLOCK, T_S_WEEK, T_S_MONITOR, T_S_LANGUAGE, T_S_LOCATION, T_S_LATITUDE,
    T_S_LONGITUDE, T_S_EXIT
};

static const uint8_t field_row[F_COUNT] =
{
    ROW_TIME, ROW_TIME, ROW_TIME, ROW_DATE, ROW_DATE, ROW_DATE,
    ROW_FORMAT, ROW_WEEK, ROW_SCREEN, ROW_LANG, ROW_PLACE,
    ROW_LAT, ROW_LAT, ROW_LAT, ROW_LON, ROW_LON, ROW_LON,
    ROW_EXIT
};

typedef struct { int x, y, w; } BOX;

static STATE        state = ST_BOOT;
static CLK_SETTINGS settings;
static CLK_DATETIME shown;              /* last time read from the RTC */
static uint32_t     shown_ms;           /* when its second started */
static uint32_t     poll_ms;
static uint8_t      rtc_errors;
static bool         refresh;            /* resend the time packet on the next poll */
static bool         busy;               /* inside Clock_Task */

/* side panels and report */
static bool         panels_due;         /* both panels: after a full redraw of the clock */
static uint32_t     wx_shown;           /* Online_WeatherCount() of the weather panel */
static uint32_t     info_key, info_ms;  /* what the info panel shows, and when it was sent */
static int8_t       info_bars;
static uint8_t      page;               /* 0 temperature, 1 precipitation */
static uint32_t     page_ms;
static bool         reported;           /* a report since start-up */
static uint32_t     seconds;            /* RTC seconds seen in run and page modes */
static uint32_t     report_at;          /* the value of 'seconds' when the next report is due */
static int16_t      next_shown;         /* the countdown on the info panel */
static PAGE_CTX     ctx;

/* time from the network */
static uint32_t     sync_ms;            /* last RTC set from it */
static bool         synced;

/* setup */
static CLK_DATETIME edit;               /* setup copy, keeps running */
static uint32_t     edit_ms;            /* start of its current second */
static CLK_SETTINGS edit_set;
static bool         edit_save;
static bool         time_changed;
static bool         lost_wait;          /* entered because the time was lost, no key yet */
static FIELD        field;
static uint32_t     key_ms;
static uint32_t     place_key;          /* what the text beside the Location field shows */

static void setup_enter(uint32_t now, bool lost);
static void error_enter(uint32_t now);
static void run_enter(uint32_t now);
static void report_end(uint32_t now);

/* ---------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------- */

static char *put2(char *p, uint8_t v)
{
    p[0] = (char)('0' + v / 10u);
    p[1] = (char)('0' + v % 10u);
    p[2] = '\0';
    return p + 2;
}

static bool same_time(const CLK_DATETIME *a, const CLK_DATETIME *b)
{
    return a->second == b->second && a->minute == b->minute && a->hour == b->hour &&
           a->day == b->day && a->month == b->month && a->year == b->year;
}

static uint8_t step(uint8_t v, int dir, uint8_t lo, uint8_t hi)
{
    if (dir > 0)
    {
        return v >= hi ? lo : (uint8_t)(v + 1u);
    }
    return v <= lo ? hi : (uint8_t)(v - 1u);
}

/* Firmware build time: a sensible start when the RTC has lost its time */
static CLK_DATETIME build_time(void)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char       *d = __DATE__;     /* "Dec  5 2026" */
    const char       *t = __TIME__;     /* "00:12:34" */
    CLK_DATETIME      b;
    uint8_t           m;

    b.month = 1;
    for (m = 0; m < 12u; m++)
    {
        if (d[0] == months[3 * m] && d[1] == months[3 * m + 1] && d[2] == months[3 * m + 2])
        {
            b.month = (uint8_t)(m + 1u);
        }
    }
    b.day    = (uint8_t)((d[4] == ' ' ? 0 : d[4] - '0') * 10 + d[5] - '0');
    b.year   = (uint8_t)((d[9] - '0') * 10 + d[10] - '0');
    b.hour   = (uint8_t)((t[0] - '0') * 10 + t[1] - '0');
    b.minute = (uint8_t)((t[3] - '0') * 10 + t[4] - '0');
    b.second = (uint8_t)((t[6] - '0') * 10 + t[7] - '0');
    return b;
}

static uint8_t weekday_mon0(const CLK_DATETIME *t)
{
    return (uint8_t)((Cal_Weekday(t->year, t->month, t->day) + 6u) % 7u);
}

/* ---------------------------------------------------------------------------
 * Local time from the network
 * ------------------------------------------------------------------------- */

/* UTC offset to use at 'utc': the location's time zone, or else the one the
 * RTC keeps now, to the quarter hour (then only its drift is corrected) */
static int32_t offset_at(uint32_t utc)
{
    int32_t d;

    if (Tz_Valid())
    {
        return Tz_Offset(utc);
    }
    d = (int32_t)(Tz_Seconds(&shown) - utc);
    return (d >= 0 ? d + 450 : d - 450) / 900 * 900;
}

static void local_hm(uint32_t utc, uint8_t *h, uint8_t *m)
{
    CLK_DATETIME t;

    Tz_Civil(utc, offset_at(utc), &t, 0);
    *h = t.hour;
    *m = t.minute;
}

/* Sets the RTC from the network time at the start of a UTC second; true if done */
static bool rtc_from_net(void)
{
    uint32_t utc, start = Delay_GetMs();
    uint16_t ms;
    CLK_DATETIME t;

    if (!Net_UtcMs(&utc, &ms))
    {
        return false;
    }
    while (Net_UtcMs(&utc, &ms) && ms > 5u && Delay_GetMs() - start < 1100u)
    {
    }
    Tz_Civil(utc, offset_at(utc), &t, 0);
    if (!DS3231_SetTime(&t))
    {
        return false;
    }
    shown    = t;
    shown_ms = Delay_GetMs();
    refresh  = true;
    return true;
}

/* At a new RTC second: is it more than CLK_TIME_SYNC_MS off the network time?
 * Drift is corrected at most once a minute; a jump (summer time) at once. */
static void sync_check(uint32_t now)
{
    uint32_t utc;
    uint16_t ms;
    int64_t  d;

    if (!Net_UtcMs(&utc, &ms))
    {
        return;
    }
    d = (int64_t)Tz_Seconds(&shown) * 1000 + (int64_t)(now - shown_ms) -
        (((int64_t)utc + offset_at(utc)) * 1000 + ms);
    if (d < 0)
    {
        d = -d;
    }
    if (d < CLK_TIME_SYNC_MS || (d < 60000 && synced && now - sync_ms < 60000u))
    {
        return;
    }
    sync_ms = now;
    synced  = true;
    if (rtc_from_net())
    {
        poll_ms = Delay_GetMs();
    }
}

/* ---------------------------------------------------------------------------
 * Pictures for the FPGA: side panels and report pages
 * ------------------------------------------------------------------------- */

/* Seconds to the next report: 0 when it is due, -1 while there is no weather */
static int16_t next_report(void)
{
    if (!Online_Weather())
    {
        return -1;
    }
    if (!reported || (int32_t)(seconds - report_at) >= 0)
    {
        return 0;
    }
    return (int16_t)(report_at - seconds);
}

static void make_ctx(void)
{
    uint32_t utc = Net_Time();
    CONN_STATE cs = Conn_State();

    memset(&ctx, 0, sizeof ctx);
    ctx.wx        = Online_Weather();
    ctx.geo       = Online_Geo();
    ctx.tz_name   = Tz_Valid() ? Tz_Name() : "";
    ctx.tz_offset = (Tz_Valid() && utc) ? Tz_Offset(utc) : 0;
    ctx.now       = shown;
    ctx.weekday   = weekday_mon0(&shown);
    ctx.hour12    = settings.hour12;
    ctx.next_s    = next_report();
    ctx.every_s   = CLK_REPORT_EVERY_S;

    ctx.conn.link    = (cs == CONN_ONLINE) ? LINK_UP : (cs >= CONN_JOINING) ? LINK_BUSY : LINK_DOWN;
    ctx.conn.status  = Lang_Text(Conn_Status());
    ctx.conn.ssid    = Conn_Ssid();
    ctx.conn.rssi    = Conn_Rssi();
    ctx.conn.channel = Conn_Channel();
    ctx.conn.ip      = Conn_Address();
    if (Net_SyncTime())
    {
        ctx.conn.ntp_ok = true;
        local_hm(Net_SyncTime(), &ctx.conn.ntp_hour, &ctx.conn.ntp_minute);
    }
    if (ctx.wx && Online_WeatherUtc())
    {
        ctx.conn.wx_ok = true;
        local_hm(Online_WeatherUtc(), &ctx.conn.wx_hour, &ctx.conn.wx_minute);
    }
}

/* Everything the info panel shows except the signal level, as one number */
static uint32_t info_hash(void)
{
    const uint8_t *p = (const uint8_t *)&ctx.conn;
    const GEO     *g = ctx.geo;
    uint32_t       h = 2166136261u;
    size_t         i;

    h = (h ^ (uint32_t)ctx.conn.link) * 16777619u;
    h = (h ^ (uint32_t)(uintptr_t)ctx.conn.status) * 16777619u;
    h = (h ^ ctx.conn.channel) * 16777619u;
    h = (h ^ ctx.conn.ip) * 16777619u;
    h = (h ^ (uint32_t)(ctx.conn.ntp_ok << 16 | ctx.conn.ntp_hour << 8 | ctx.conn.ntp_minute)) * 16777619u;
    h = (h ^ (uint32_t)(ctx.conn.wx_ok << 16 | ctx.conn.wx_hour << 8 | ctx.conn.wx_minute)) * 16777619u;
    h = (h ^ (uint32_t)ctx.tz_offset) * 16777619u;
    for (i = 0; ctx.tz_name[i]; i++)
    {
        h = (h ^ (uint8_t)ctx.tz_name[i]) * 16777619u;
    }
    p = (const uint8_t *)g;
    for (i = 0; i < sizeof *g; i++)
    {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

static int8_t bars(int8_t rssi)
{
    return (int8_t)(rssi == 0 ? 0 : rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0);
}

static BTN_EVENT    key_held;           /* a key pressed while a picture was drawn */

/* Between the bands of a picture: watch the keys (a page takes over a second
 * to send), and keep the network going unless the clock runs from Delay_ms's
 * idle function inside the network code (lwIP is not re-entrant) */
static void band_yield(void)
{
    BTN_EVENT ev = Btn_Poll(Delay_GetMs());

    if (ev != BTN_NONE && key_held == BTN_NONE)
    {
        key_held = ev;
    }
    if (!Conn_Busy() && !Online_Busy())
    {
        Conn_Poll();
        Online_Task();
    }
}

static bool draw_panel(PANEL p)
{
    int x, y, w, h;

    Panel_Rect(p, settings.wide, &x, &y, &w, &h);
    return G24_Render(x, y, w, h, settings.wide, p == PANEL_WEATHER ? Panel_Weather : Panel_Info, &ctx,
                      ClkLink_Rect);
}

/* After the time packet of a new second: panels that are due, and the countdown */
static void panels_task(uint32_t now)
{
    uint32_t key;
    int8_t   b;
    bool     info = false;

    make_ctx();
    key = info_hash();
    b = bars(ctx.conn.rssi);
    if (panels_due || wx_shown != Online_WeatherCount() || (!ctx.wx && key != info_key))
    {
        wx_shown = Online_WeatherCount();   /* without weather it shows the connection's state */
        draw_panel(PANEL_WEATHER);
    }
    if (panels_due || key != info_key || (b != info_bars && now - info_ms >= CLK_INFO_EVERY_S * 1000u))
    {
        info_key  = key;
        info_bars = b;
        info_ms   = now;
        info      = draw_panel(PANEL_INFO);
    }
    if (!info && ctx.next_s != next_shown && ctx.next_s != 0)     /* at 0 the report starts */
    {
        draw_panel(PANEL_NEXT);
    }
    next_shown = ctx.next_s;
    panels_due = false;
}

static void page_show(uint32_t now)
{
    if (state == ST_RUN)
    {
        ClkLink_Send(&shown, &settings, false);     /* the FPGA stops drawing the clock */
    }
    state = ST_PAGE;
    make_ctx();
    if (!G24_Render(0, 0, G24_W, G24_H, settings.wide, page ? Page_Precipitation : Page_Temperature, &ctx,
                    ClkLink_Rect))
    {
        report_end(now);
        return;
    }
    page_ms = Delay_GetMs();
}

static void report_start(uint32_t now)
{
    page      = 0;
    reported  = true;
    page_show(now);
}

static void report_end(uint32_t now)
{
    report_at = seconds + CLK_REPORT_EVERY_S;
    run_enter(now);
}

/* ---------------------------------------------------------------------------
 * Run mode
 * ------------------------------------------------------------------------- */

static void run_enter(uint32_t now)
{
    state      = ST_RUN;
    refresh    = true;
    panels_due = true;
    poll_ms    = now - CLK_RTC_POLL_MS;     /* poll right away */
    Lang_Set(settings.hu ? LANG_HU : LANG_EN);
    ClkLink_Screen(CLK_SCREEN_640);
}

/* Reads the RTC; true at a new second (or when a refresh is due) */
static bool rtc_poll(uint32_t now)
{
    CLK_DATETIME t;

    if (now - poll_ms < CLK_RTC_POLL_MS)
    {
        return false;
    }
    poll_ms = now;
    if (!DS3231_ReadTime(&t))
    {
        if (++rtc_errors >= 3u)
        {
            error_enter(now);
        }
        return false;
    }
    rtc_errors = 0;
    if (!refresh && same_time(&t, &shown))
    {
        return false;
    }
    if (t.second != shown.second)
    {
        shown_ms = now;                     /* a new second just started */
        seconds++;
    }
    shown   = t;
    refresh = false;
    return true;
}

static void run_task(uint32_t now, BTN_EVENT ev)
{
    if (ev == BTN_ENTER)
    {
        setup_enter(now, false);
        return;
    }
    if (ev == BTN_UP || ev == BTN_DOWN || (Online_Weather() && next_report() == 0))
    {
        report_start(now);                  /* the countdown starts again after it */
        return;
    }
    if (!rtc_poll(now))
    {
        return;
    }
    sync_check(now);
    if (state != ST_RUN)
    {
        return;
    }
    ClkLink_Send(&shown, &settings, true);
    panels_task(now);
}

static void page_task(uint32_t now, BTN_EVENT ev)
{
    uint32_t show_ms = (page ? CLK_REPORT_RAIN_S : CLK_REPORT_TEMP_S) * 1000u;

    if (ev == BTN_ENTER)
    {
        setup_enter(now, false);
        return;
    }
    (void)rtc_poll(now);                    /* keeps 'shown' and the error check going */
    if (state != ST_PAGE)
    {
        return;
    }
    if (ev == BTN_UP || ev == BTN_DOWN || now - page_ms >= show_ms)
    {
        if (page == 0u)
        {
            page = 1;
            page_show(now);
        }
        else
        {
            report_end(now);
        }
    }
}

/* Stops the FPGA clock and brings up the PIC's 320 x 240 screen */
static void fpga_stop(void)
{
    if (state == ST_RUN || state == ST_PAGE)
    {
        ClkLink_Send(&shown, &settings, false);
        Delay_ms(CLK_FPGA_STOP_MS);         /* let it finish the frame it is drawing */
    }
    ClkLink_Screen(CLK_SCREEN_320);
}

/* ---------------------------------------------------------------------------
 * Setup mode
 * ------------------------------------------------------------------------- */

static void draw_title(TEXT title)
{
    ClkGfx_FillGradient(0, 0, TITLE_X, TITLE_H, COL_TITLE_TOP, COL_TITLE_BOT);
    ClkGfx_TextOnGradient(TITLE_X, 0, VERSION_X - TITLE_X, TITLE_H, &clk_font_bold, Lang_Text(title),
                          COL_TITLE_FG, COL_TITLE_TOP, COL_TITLE_BOT, CLK_ALIGN_LEFT);
    ClkGfx_TextOnGradient(VERSION_X, 0, VGA_WIDTH - TITLE_X - VERSION_X, TITLE_H, &clk_font_small, CLK_VERSION,
                          COL_TITLE_FG, COL_TITLE_TOP, COL_TITLE_BOT, CLK_ALIGN_RIGHT);
    ClkGfx_FillGradient(VGA_WIDTH - TITLE_X, 0, TITLE_X, TITLE_H, COL_TITLE_TOP, COL_TITLE_BOT);
}

static void draw_hint(const char *hint, uint16_t colour)
{
    ClkGfx_Text(0, HINT_Y, VGA_WIDTH, HINT_H, &clk_font_small, hint, colour, COL_BG, CLK_ALIGN_CENTER);
}

static bool *toggle_of(FIELD f)
{
    static bool south, west;

    switch (f)
    {
    case F_FORMAT: return &edit_set.hour12;
    case F_WEEK:   return &edit_set.monday;
    case F_SCREEN: return &edit_set.wide;
    case F_LANG:   return &edit_set.hu;
    case F_PLACE:  return &edit_set.manual;
    case F_LAT_NS: south = edit_set.lat < 0; return &south;
    case F_LON_EW: west = edit_set.lon < 0;  return &west;
    default:       return &edit_save;
    }
}

/* Texts of a two-state field: false, true */
static const char *toggle_text(FIELD f, bool v)
{
    static const TEXT t[][2] =
    {
        { T_S_H24, T_S_H12 }, { T_S_SUNDAY, T_S_MONDAY }, { T_COUNT, T_COUNT }, { T_COUNT, T_COUNT },
        { T_S_AUTO, T_S_MANUAL }
    };

    switch (f)
    {
    case F_SCREEN: return v ? "16:9" : "4:3";
    case F_LANG:   return Lang_Name(v ? LANG_HU : LANG_EN);
    case F_LAT_NS: return v ? "S" : "N";
    case F_LON_EW: return v ? "W" : "E";
    case F_EXIT:   return Lang_Text(v ? T_S_SAVE : T_S_CANCEL);
    default:       return Lang_Text(t[f - F_FORMAT][v ? 1 : 0]);
    }
}

static bool place_editable(void)
{
    return edit_set.manual;
}

static BOX field_box(FIELD f)
{
    int d  = ClkGfx_TextWidth(&clk_font_bold, "0");
    int w2 = 2 * d + 2 * PAD;
    int w3 = 3 * d + 2 * PAD;
    int w4 = 4 * d + 2 * PAD;
    BOX b;

    b.x = VALUE_X;
    b.y = ROW_TOP + field_row[f] * ROW_PITCH;
    b.w = w2;
    switch (f)
    {
    case F_HOUR:                                        break;
    case F_MINUTE:   b.x += w2 + SEP_W;                 break;
    case F_SECOND:   b.x += 2 * (w2 + SEP_W);           break;
    case F_YEAR:     b.w  = w4;                         break;
    case F_MONTH:    b.x += w4 + SEP_W;                 break;
    case F_DAY:      b.x += w4 + w2 + 2 * SEP_W;        break;
    case F_LAT:      b.w  = w3;                         break;
    case F_LON:      b.w  = w3;                         break;
    case F_LAT_FRAC:
    case F_LON_FRAC: b.x += w3 + SEP_W;                 break;
    case F_LAT_NS:
    case F_LON_EW:   b.x += w3 + w2 + 2 * SEP_W;
                     b.w  = ClkGfx_TextWidth(&clk_font_bold, "W") + 2 * PAD;
                     break;
    default:
    {
        int a = ClkGfx_TextWidth(&clk_font_bold, toggle_text(f, false));
        int c = ClkGfx_TextWidth(&clk_font_bold, toggle_text(f, true));

        b.w = (a > c ? a : c) + 2 * PAD;
        break;
    }
    }
    return b;
}

static const char *field_text(FIELD f, char *buf)
{
    int lat = edit_set.lat < 0 ? -edit_set.lat : edit_set.lat;
    int lon = edit_set.lon < 0 ? -edit_set.lon : edit_set.lon;

    switch (f)
    {
    case F_HOUR:     put2(buf, edit.hour);               break;
    case F_MINUTE:   put2(buf, edit.minute);             break;
    case F_SECOND:   put2(buf, edit.second);             break;
    case F_YEAR:     put2(put2(buf, 20), edit.year);     break;
    case F_MONTH:    put2(buf, edit.month);              break;
    case F_DAY:      put2(buf, edit.day);                break;
    case F_LAT:      snprintf(buf, 6, "%d", lat / 100);  break;
    case F_LON:      snprintf(buf, 6, "%d", lon / 100);  break;
    case F_LAT_FRAC: put2(buf, (uint8_t)(lat % 100));    break;
    case F_LON_FRAC: put2(buf, (uint8_t)(lon % 100));    break;
    default:         return toggle_text(f, *toggle_of(f));
    }
    return buf;
}

/* Value box; the selected one gets the Windows 7 highlight frame */
static void draw_field(FIELD f)
{
    char        buf[8];
    const char *s   = field_text(f, buf);
    BOX         b   = field_box(f);
    int         e   = f == field ? 1 : 0;                   /* frame width */
    uint16_t    bg  = e ? COL_SEL_BG : COL_BG;
    bool        dim = f >= F_LAT && f <= F_LON_EW && !place_editable();
    CLK_ALIGN   al  = (f == F_LAT || f == F_LON) ? CLK_ALIGN_RIGHT : CLK_ALIGN_LEFT;

    if (e)
    {
        ClkGfx_Frame(b.x, b.y, b.w, ROW_H, COL_SEL_EDGE);
    }
    ClkGfx_Fill(b.x + e, b.y + e, PAD - e, ROW_H - 2 * e, bg);
    ClkGfx_Text(b.x + PAD, b.y + e, b.w - 2 * PAD, ROW_H - 2 * e, &clk_font_bold, s,
                dim ? COL_DIM : COL_VALUE, bg, al);
    ClkGfx_Fill(b.x + b.w - PAD, b.y + e, PAD - e, ROW_H - 2 * e, bg);
}

/* Cuts s (UTF-8, in place) until it fits w pixels, ending it with an ellipsis */
static void fit(char *s, const CLK_FONT *f, int w)
{
    size_t n = strlen(s);

    while (n > 0u && ClkGfx_TextWidth(f, s) > w)
    {
        do
        {
            n--;
        } while (n > 0u && ((uint8_t)s[n] & 0xC0u) == 0x80u);
        while (n > 0u && s[n - 1u] == ' ')
        {
            n--;
        }
        strcpy(s + n, "\xE2\x80\xA6");
    }
}

/* Identifies what draw_place shows */
static uint32_t place_hash(void)
{
    const GEO *g = Online_Geo();
    uint32_t   h = (uint32_t)edit_set.manual << 31 | (uint32_t)settings.manual << 30 | (uint32_t)Online_Wifi() << 28;
    size_t     i;

    if (edit_set.manual)
    {
        return h ^ ((uint32_t)(uint16_t)edit_set.lat << 16 | (uint16_t)edit_set.lon);
    }
    h ^= (uint32_t)g->valid << 27 | (uint32_t)g->source << 25;
    for (i = 0; g->city[i]; i++)
    {
        h = (h ^ (uint8_t)g->city[i]) * 16777619u;
    }
    return h ^ ((uint32_t)(uint16_t)g->lat << 16 | (uint16_t)g->lon);
}

/* Beside the Location field: the town nearest to the coordinates (by hand),
 * or the location found and from what (automatic) */
static void draw_place(void)
{
    BOX         b = field_box(F_PLACE);
    int         x = b.x + b.w + 6;
    int         w = VGA_WIDTH - LABEL_X - x;
    const GEO  *g = Online_Geo();
    PLACE       p;
    char        s[64] = "\xE2\x80\x93";

    if (edit_set.manual)
    {
        if (Place_Nearest(edit_set.lat, edit_set.lon, &p) && p.km <= PLACE_NEAR_KM)
        {
            if (p.km >= 2u)
            {
                snprintf(s, sizeof s, "%s, %u km", p.name, (unsigned)p.km);
            }
            else
            {
                snprintf(s, sizeof s, "%s", p.name);
            }
        }
    }
    else if (!settings.manual && g->valid)
    {
        const char *from = g->source == GEO_WIFI ? "Wi-Fi" : "IP";

        if (g->city[0])
        {
            snprintf(s, sizeof s, "%s: %s", from, g->city);
        }
        else
        {
            snprintf(s, sizeof s, "%s", from);
        }
    }
    fit(s, &clk_font_small, w);
    ClkGfx_Text(x, b.y, w, ROW_H, &clk_font_small, s, COL_DIM, COL_BG, CLK_ALIGN_LEFT);
    place_key = place_hash();
}

static void draw_row(uint8_t row)
{
    FIELD f;

    for (f = F_HOUR; f < F_COUNT; f = (FIELD)(f + 1))
    {
        if (field_row[f] == row)
        {
            draw_field(f);
        }
    }
    if (row == ROW_DATE)                    /* the weekday after the date */
    {
        BOX b = field_box(F_DAY);

        ClkGfx_Text(b.x + b.w + 6, b.y, VGA_WIDTH - (b.x + b.w + 6), ROW_H, &clk_font_bold,
                    Lang_DayLong(weekday_mon0(&edit)), COL_DIM, COL_BG, CLK_ALIGN_LEFT);
    }
    if (row == ROW_PLACE)
    {
        draw_place();
    }
}

static void draw_separators(FIELD first, int count, const char *sep)
{
    FIELD f;

    for (f = first; f < (FIELD)(first + count); f = (FIELD)(f + 1))
    {
        BOX b = field_box(f);

        ClkGfx_Text(b.x + b.w, b.y, SEP_W, ROW_H, &clk_font_bold, sep, COL_DIM, COL_BG, CLK_ALIGN_CENTER);
    }
}

/* How the automatic location was found, for the hint line */
static const char *geo_hint(char *s, size_t size)
{
    const GEO *g = Online_Geo();

    if (settings.manual || !g->valid)
    {
        return Lang_Text(T_S_GEO_NONE);
    }
    if (g->source == GEO_WIFI)
    {
        return Lang_Text(T_S_GEO_WIFI);
    }
    switch (Online_Wifi())
    {
    case ONLINE_WIFI_UNKNOWN:
        return Lang_Text(T_S_GEO_IP_UNKNOWN);
    case ONLINE_WIFI_NO_ANSWER:                 /* the reason, for whoever checks the network */
        snprintf(s, size, "%s%s", Lang_Text(T_S_GEO_WIFI_FAILED), Online_WifiError());
        return s;
    default:
        return Lang_Text(T_S_GEO_IP);
    }
}

static void draw_hint_for_field(void)
{
    char s[80];

    if (lost_wait)
    {
        draw_hint(Lang_Text(T_S_LOST), COL_WARN);
    }
    else if (field == F_PLACE && !edit_set.manual)
    {
        draw_hint(geo_hint(s, sizeof s), COL_HINT);
    }
    else
    {
        draw_hint(Lang_Text(field == F_EXIT ? T_S_HINT_EXIT : T_S_HINT), COL_HINT);
    }
}

static void setup_draw_all(void)
{
    uint8_t row;

    draw_title(T_S_TITLE);
    ClkGfx_Fill(0, TITLE_H, VGA_WIDTH, VGA_HEIGHT - TITLE_H, COL_BG);
    for (row = 0; row < ROW_COUNT; row++)
    {
        ClkGfx_Text(LABEL_X, ROW_TOP + row * ROW_PITCH, VALUE_X - LABEL_X - 4, ROW_H,
                    &clk_font_medium, Lang_Text(row_label[row]), COL_LABEL, COL_BG, CLK_ALIGN_LEFT);
        draw_row(row);
    }
    draw_separators(F_HOUR, 2, ":");
    draw_separators(F_YEAR, 2, "-");
    draw_separators(F_LAT, 1, ".");
    draw_separators(F_LON, 1, ".");
    ClkGfx_Fill(8, LINE_Y, VGA_WIDTH - 16, 1, COL_LINE);
    draw_hint_for_field();
}

static void setup_enter(uint32_t now, bool lost)
{
    const GEO *g = Online_Geo();

    fpga_stop();
    state        = ST_SETUP;
    edit         = lost ? build_time() : shown;
    edit_ms      = lost ? now : shown_ms;
    edit_set     = settings;
    edit_save    = true;
    time_changed = lost;
    lost_wait    = lost;
    field        = F_HOUR;
    key_ms       = now;
    if (!edit_set.manual && g->valid && g->source == GEO_WIFI)      /* by hand starts from there */
    {
        edit_set.lat = g->lat;
        edit_set.lon = g->lon;
    }
    setup_draw_all();
}

static void apply_settings(void)
{
    Lang_Set(settings.hu ? LANG_HU : LANG_EN);
    Online_SetLocation(settings.manual, settings.lat, settings.lon);
}

static void setup_leave(uint32_t now, bool save)
{
    if (save)
    {
        bool ok = true;

        if (time_changed)
        {
            /* Writing the seconds restarts the DS3231 countdown, so write on
             * the edited clock's next second boundary to keep its phase. */
            draw_hint(Lang_Text(T_S_SAVING), COL_HINT);
            while (Delay_GetMs() - edit_ms < 1000u)
            {
            }
            Cal_AddSecond(&edit);
            ok  = DS3231_SetTime(&edit);
            now = Delay_GetMs();
            synced = false;                 /* compare with the network time again at once */
        }
        ok = ok && DS3231_SaveSettings(&edit_set);
        settings = edit_set;
        if (!ok)
        {
            apply_settings();
            error_enter(now);
            return;
        }
    }
    apply_settings();
    run_enter(now);
}

/* Latitude or longitude: degrees, hundredths or the sign of one of them */
static void change_place(FIELD f, int dir)
{
    int16_t *v   = (f <= F_LAT_NS) ? &edit_set.lat : &edit_set.lon;
    int      max = (f <= F_LAT_NS) ? 9000 : 18000;
    int      a   = *v < 0 ? -*v : *v, deg = a / 100, frac = a % 100;
    bool     neg = *v < 0;

    switch (f)
    {
    case F_LAT: case F_LON:
        deg = step((uint8_t)deg, dir, 0, (uint8_t)(max / 100));
        break;
    case F_LAT_FRAC: case F_LON_FRAC:
        frac = step((uint8_t)frac, dir, 0, 99);
        break;
    default:
        neg = !neg;
        break;
    }
    a = deg * 100 + frac;
    if (a > max)
    {
        a = max;
    }
    *v = (int16_t)(neg ? -a : a);
}

static void change_field(int dir, uint32_t now)
{
    switch (field)
    {
    case F_HOUR:   edit.hour   = step(edit.hour, dir, 0, 23);   break;
    case F_MINUTE: edit.minute = step(edit.minute, dir, 0, 59); break;
    case F_SECOND: edit.second = step(edit.second, dir, 0, 59);
                   edit_ms = now;                   /* the new second starts now */
                   break;
    case F_YEAR:   edit.year   = step(edit.year, dir, 0, 99);   break;
    case F_MONTH:  edit.month  = step(edit.month, dir, 1, 12);  break;
    case F_DAY:    edit.day    = step(edit.day, dir, 1, Cal_DaysInMonth(edit.year, edit.month));
                   break;
    case F_LAT: case F_LAT_FRAC: case F_LAT_NS:
    case F_LON: case F_LON_FRAC: case F_LON_EW:
        change_place(field, dir);
        draw_row(field_row[field]);
        draw_place();
        return;
    case F_LANG:                                    /* the whole screen in the other language */
        edit_set.hu = !edit_set.hu;
        Lang_Set(edit_set.hu ? LANG_HU : LANG_EN);
        setup_draw_all();
        return;
    case F_PLACE:
        edit_set.manual = !edit_set.manual;
        draw_row(ROW_PLACE);
        draw_row(ROW_LAT);
        draw_row(ROW_LON);
        draw_hint_for_field();
        return;
    default:
        *toggle_of(field) = !*toggle_of(field);
        draw_field(field);
        return;
    }
    Cal_ClampDay(&edit);
    time_changed = true;
    draw_row(field_row[field]);
}

static FIELD next_field(FIELD f)
{
    if (f == F_PLACE && !place_editable())
    {
        return F_EXIT;                      /* coordinates only by hand */
    }
    return (FIELD)(f + 1);
}

static void setup_task(uint32_t now, BTN_EVENT ev)
{
    uint8_t day    = edit.day;
    bool    ticked = false;

    while (now - edit_ms >= 1000u)          /* the edited clock keeps running */
    {
        edit_ms += 1000u;
        Cal_AddSecond(&edit);
        ticked = true;
    }
    if (ticked)
    {
        draw_row(ROW_TIME);
        if (edit.day != day)
        {
            draw_row(ROW_DATE);
        }
        if (place_hash() != place_key)      /* the automatic location came or changed */
        {
            draw_place();
            if (field == F_PLACE && !lost_wait)
            {
                draw_hint_for_field();
            }
        }
    }

    /* Lost time and nobody at the keys: the network time sets the clock */
    if (lost_wait && ev == BTN_NONE && Net_Time() && Tz_Valid())
    {
        lost_wait = false;
        if (rtc_from_net())
        {
            apply_settings();
            run_enter(Delay_GetMs());
            return;
        }
    }

    if (ev == BTN_NONE)
    {
        if (now - key_ms >= CLK_SETUP_TIMEOUT_MS && !lost_wait)
        {
            setup_leave(now, false);
        }
        return;
    }
    key_ms = now;
    if (lost_wait)
    {
        lost_wait = false;
        draw_hint_for_field();
    }

    if (ev == BTN_ENTER)
    {
        FIELD old = field;

        if (field == F_EXIT)
        {
            setup_leave(now, edit_save);
            return;
        }
        field = next_field(field);
        draw_field(old);
        draw_field(field);
        if (old == F_PLACE || field == F_PLACE || field == F_EXIT)
        {
            draw_hint_for_field();
        }
        return;
    }
    change_field(ev == BTN_UP ? 1 : -1, now);
}

/* ---------------------------------------------------------------------------
 * RTC missing
 * ------------------------------------------------------------------------- */

static void error_enter(uint32_t now)
{
    fpga_stop();
    state   = ST_NO_RTC;
    poll_ms = now;
    draw_title(T_S_CLOCK_TITLE);
    ClkGfx_Fill(0, TITLE_H, VGA_WIDTH, VGA_HEIGHT - TITLE_H, COL_BG);
    ClkGfx_Text(0, 72, VGA_WIDTH, 24, &clk_font_bold, Lang_Text(T_S_NO_RTC), COL_WARN, COL_BG, CLK_ALIGN_CENTER);
    ClkGfx_Text(0, 104, VGA_WIDTH, 20, &clk_font_medium, Lang_Text(T_S_NO_RTC_PINS), COL_LABEL, COL_BG,
                CLK_ALIGN_CENTER);
    ClkGfx_Text(0, 126, VGA_WIDTH, 20, &clk_font_medium, Lang_Text(T_S_NO_RTC_CHECK), COL_LABEL, COL_BG,
                CLK_ALIGN_CENTER);
    draw_hint(Lang_Text(T_S_RETRY), COL_HINT);
}

/* Reads the RTC, then enters run mode, setup (time lost) or the error screen */
static void rtc_start(uint32_t now)
{
    bool lost = false;

    rtc_errors = 0;
    if (!DS3231_Init() || !DS3231_TimeLost(&lost) || !DS3231_LoadSettings(&settings))
    {
        if (state != ST_NO_RTC)
        {
            error_enter(now);
        }
        return;
    }
    apply_settings();
    if (lost || !DS3231_ReadTime(&shown))
    {
        setup_enter(now, true);
        return;
    }
    shown_ms = now;
    run_enter(now);
}

static void error_task(uint32_t now)
{
    if (now - poll_ms >= 1000u)
    {
        poll_ms = now;
        SoftI2C_Recover();
        rtc_start(now);
    }
}

/* ---------------------------------------------------------------------------
 * Public
 * ------------------------------------------------------------------------- */

void Clock_Init(void)
{
    settings.hu = CLK_DEFAULT_HU != 0;
    Lang_Set(settings.hu ? LANG_HU : LANG_EN);
    G24_SetYield(band_yield);
    SoftI2C_Recover();
    rtc_start(Delay_GetMs());
}

void Clock_Task(void)
{
    uint32_t  now;
    BTN_EVENT ev;

    if (busy)
    {
        return;
    }
    busy = true;
    now  = Delay_GetMs();
    ev   = Btn_Poll(now);
    if (key_held != BTN_NONE)               /* pressed during the last picture */
    {
        ev       = key_held;
        key_held = BTN_NONE;
    }
    switch (state)
    {
    case ST_RUN:   run_task(now, ev);   break;
    case ST_PAGE:  page_task(now, ev);  break;
    case ST_SETUP: setup_task(now, ev); break;
    default:       error_task(now);     break;
    }
    busy = false;
}
