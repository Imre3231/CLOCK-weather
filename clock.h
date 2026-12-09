/*******************************************************************************
 * clock.h - the Windows 7 clock: options, time and settings, calendar, the
 * DS3231, the link to the FPGA's clock module, the application (clock.c), and
 * the English and Hungarian texts (lang.c)
 ******************************************************************************/
#ifndef CLOCK_H
#define CLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Options (pins are in board.h, Wi-Fi in main.c)
 * ========================================================================== */

#define CLK_VERSION             "v5"        /* shown in the setup screen's title    */

#define CLK_RTC_POLL_MS         20u         /* seconds-change detection latency     */
#define CLK_SETUP_TIMEOUT_MS    60000u      /* no key for 60 s: leave setup unsaved */
#define CLK_DREQ_TIMEOUT_MS     20u         /* drop a time packet if DREQ stays low */
#define CLK_RECT_TIMEOUT_MS     200u        /* DREQ low this long: a picture is dropped */
#define CLK_LINK_SPI_HZ         16666667UL  /* SPI1 clock in 640 x 480 mode: 100 MHz / 6
                                               (SPI1BRG = 2), tested on the board      */
#define CLK_LINK_GAP_NOPS       32u         /* NOPs after each stream byte; more if the
                                               panels or pages look corrupted          */
#define CLK_FPGA_STOP_MS        50u         /* after RUN = 0, before the PIC draws  */

/* Forecast report: two pages, then the clock for CLK_REPORT_EVERY_S with a
 * countdown at the bottom right, and so on. The first comes as soon as the
 * weather is there; UP or DOWN shows it at once, and the countdown starts
 * again after it. */
#define CLK_REPORT_EVERY_S      120u        /* the clock between two reports       */
#define CLK_REPORT_TEMP_S       15u         /* temperature page                    */
#define CLK_REPORT_RAIN_S       15u         /* precipitation page                  */

#define CLK_INFO_EVERY_S        30u         /* the Wi-Fi panel at most this often when
                                               only the signal level changed       */
#define CLK_TIME_SYNC_MS        500u        /* RTC set from the network time when off
                                               by more than this                   */

/* Defaults until settings are saved in setup mode */
#define CLK_DEFAULT_WIDE        0           /* 1: 16:9 monitor                      */
#define CLK_DEFAULT_HOUR12      1           /* 1: "8:38:02 AM" as on Windows 7      */
#define CLK_DEFAULT_MONDAY      1           /* 1: calendar weeks start on Monday    */
#define CLK_DEFAULT_HU          0           /* 1: Hungarian texts                   */
#define CLK_DEFAULT_MANUAL      1           /* 1: location by hand, 0: automatic    */
#define CLK_DEFAULT_LAT         4732        /* location by hand, 0.01 degrees:      */
#define CLK_DEFAULT_LON         2112        /* Puspokladany, 47.3167 N, 21.1167 E   */

/* Calendar grid: a month that starts on the first weekday still gets one
 * row of the previous month (Windows month-calendar layout) */
#define CLK_CAL_FULL_LEAD_ROW   1

/* ============================================================================
 * Time and settings
 * ========================================================================== */

typedef struct
{
    uint8_t year;               /* 0..99 = 2000..2099 */
    uint8_t month;              /* 1..12 */
    uint8_t day;                /* 1..31 */
    uint8_t hour;               /* 0..23 */
    uint8_t minute;             /* 0..59 */
    uint8_t second;             /* 0..59 */
} CLK_DATETIME;

typedef struct
{
    bool    wide;               /* 16:9 monitor: the FPGA squeezes its 640 x 480 image */
    bool    hour12;             /* 12-hour digital readout with AM/PM */
    bool    monday;             /* calendar weeks start on Monday */
    bool    hu;                 /* Hungarian texts */
    bool    manual;             /* location set by hand (lat, lon), not found automatically */
    int16_t lat, lon;           /* 0.01 degrees, north and east positive */
} CLK_SETTINGS;

/* ============================================================================
 * Gregorian date helpers for 2000..2099
 * ========================================================================== */

uint8_t     Cal_DaysInMonth(uint8_t year, uint8_t month);
uint8_t     Cal_Weekday(uint8_t year, uint8_t month, uint8_t day);    /* 0 = Sunday */
bool        Cal_IsValid(const CLK_DATETIME *t);
void        Cal_ClampDay(CLK_DATETIME *t);                            /* after a month/year change */
void        Cal_AddSecond(CLK_DATETIME *t);

/* ============================================================================
 * DS3231 RTC on the soft I2C bus (address 0x68)
 *
 * The clock settings live in the unused alarm registers, battery backed:
 * 0x07-0x0A latitude and longitude (16 bits each, high byte first),
 * 0x0B magic, 0x0C flags, 0x0D check (bytes 0x07-0x0D add up to 0xFF).
 * Alarm interrupts stay disabled.
 * ========================================================================== */

bool DS3231_Init(void);                         /* false: no ACK */
bool DS3231_ReadTime(CLK_DATETIME *t);          /* false: bus error or invalid time */
bool DS3231_SetTime(const CLK_DATETIME *t);     /* also clears the oscillator-stop flag */
bool DS3231_TimeLost(bool *lost);               /* oscillator stopped since the last set */
bool DS3231_LoadSettings(CLK_SETTINGS *s);      /* defaults if nothing valid is stored */
bool DS3231_SaveSettings(const CLK_SETTINGS *s);

/* ============================================================================
 * PIC32 -> FPGA clock module: MODE_VGA and time packets
 *
 * One 17-byte packet per second as SPI1 stream bytes (no MEMWR):
 *
 *   Byte   Field     Value
 *   0..3   sync      A5 5A C3 3C
 *   4      flags     bit0 RUN     1 = draw the clock, 0 = stop writing the frame buffer
 *                    bit1 WIDE    1 = 16:9 monitor, squeeze x by 3/4
 *                    bit2 H12     1 = readout "8:38:02 AM", 0 = "08:38:02"
 *                    bit3 MONDAY  1 = weekday header starts with Monday
 *                    bit4 HU      1 = Hungarian calendar texts
 *   5      hour      0..23
 *   6      minute    0..59
 *   7      second    0..59
 *   8      day       1..31
 *   9      month     1..12
 *   10     year      0..99 = 2000..2099
 *   11     weekday   0..6, 0 = Sunday
 *   12     lead      previous-month days before day 1 in the 6 x 7 grid (0..7)
 *   13     mdays     days in this month (28..31)
 *   14     pdays     days in the previous month (28..31)
 *   15     seq       increments with every packet
 *   16     check     bytes 4..16 sum to 0 (mod 256)
 *
 * A rectangle of the PIC's own pixels (forecast pages, the clock's side
 * panels), written over the frame once the clock has finished drawing:
 *
 *   0..3   sync      A5 5A C3 3B
 *   4..11  x0, y0, w, h, 16 bits each, high byte first
 *   12     check     bytes 4..12 sum to 0 (mod 256)
 *   13..   R, G, B of each pixel, row by row
 *
 * Each byte goes when DREQ is high, followed by a gap of CLK_LINK_GAP_NOPS;
 * SPI1 runs at CLK_LINK_SPI_HZ in this mode (ClkLink_Screen).
 * ========================================================================== */

#define CLK_PKT_LEN             17
#define CLK_PKT_FLAG_RUN        0x01u
#define CLK_PKT_FLAG_WIDE       0x02u
#define CLK_PKT_FLAG_H12        0x04u
#define CLK_PKT_FLAG_MONDAY     0x08u
#define CLK_PKT_FLAG_HU         0x10u

typedef enum
{
    CLK_SCREEN_320,             /* PIC text screen, 320 x 240 RGB565 */
    CLK_SCREEN_640              /* FPGA clock, 640 x 480 RGB888 */
} CLK_SCREEN;

void ClkLink_Screen(CLK_SCREEN screen);

/* Builds a packet into p[CLK_PKT_LEN] */
void ClkLink_Build(uint8_t *p, const CLK_DATETIME *t, const CLK_SETTINGS *s, bool run);

/* Builds and sends a packet; false if DREQ stayed low and it was dropped */
bool ClkLink_Send(const CLK_DATETIME *t, const CLK_SETTINGS *s, bool run);

/* Sends one rectangle (a G24_SINK): w x h pixels 0x00RRGGBB, px[row * stride + col].
 * false if DREQ stayed low for CLK_RECT_TIMEOUT_MS. */
bool ClkLink_Rect(int x, int y, int w, int h, const uint32_t *px, int stride);

/* ============================================================================
 * English and Hungarian texts (UTF-8) and number formats
 * ========================================================================== */

typedef enum { LANG_EN, LANG_HU, LANG_COUNT } LANG;

typedef enum
{
    /* forecast pages */
    T_CREDIT, T_UPDATED, T_NOW, T_FEELS, T_HUMIDITY, T_WIND, T_PRESSURE, T_SUNRISE, T_SUNSET,
    T_MAX, T_MIN, T_NEXT48, T_DAYS15, T_TODAY, T_TOMORROW, T_TONIGHT, T_PRECIP, T_PRECIP_TODAY,
    T_RAIN, T_SNOW, T_CHANCE, T_NEXT24_TOTAL, T_NEXT48_TOTAL, T_DAYS15_TOTAL, T_WET_DAYS,
    T_NO_PRECIP48, T_STARTS, T_PEAK, T_MM_H, T_HOURS_SHORT, T_TEMP_TITLE, T_PRECIP_TITLE,
    /* clock panels */
    T_WIFI, T_SIGNAL, T_CHANNEL, T_ADDRESS, T_INTERNET, T_TIME_SYNC, T_WEATHER_AT, T_LOCATION,
    T_AUTO_IP, T_AUTO_WIFI, T_MANUAL, T_TIME_ZONE, T_NO_DATA, T_NEXT_REPORT,
    /* connection states */
    T_C_ADAPTER, T_C_NO_ADAPTER, T_C_STARTING, T_C_SEARCHING, T_C_JOINING, T_C_KEYS, T_C_ADDRESS,
    T_C_ONLINE, T_C_LOST, T_C_RETRY, T_C_NO_NETWORK, T_C_BAD_PASSWORD,
    /* setup screen */
    T_S_TITLE, T_S_TIME, T_S_DATE, T_S_CLOCK, T_S_WEEK, T_S_MONITOR, T_S_LANGUAGE, T_S_LOCATION,
    T_S_LATITUDE, T_S_LONGITUDE, T_S_EXIT, T_S_H24, T_S_H12, T_S_SUNDAY, T_S_MONDAY, T_S_AUTO,
    T_S_MANUAL, T_S_CANCEL, T_S_SAVE, T_S_LOST, T_S_HINT, T_S_HINT_EXIT, T_S_SAVING,
    T_S_GEO_WIFI, T_S_GEO_IP, T_S_GEO_IP_UNKNOWN, T_S_GEO_WIFI_FAILED, T_S_GEO_NONE,
    T_S_NO_RTC, T_S_NO_RTC_PINS, T_S_NO_RTC_CHECK, T_S_RETRY, T_S_CLOCK_TITLE,
    T_COUNT
} TEXT;

void        Lang_Set(LANG l);
LANG        Lang_Get(void);
const char *Lang_Text(TEXT t);
const char *Lang_Name(LANG l);              /* "English", "Magyar" */

const char *Lang_Weather(uint8_t code);     /* "Overcast" / "Borult" */
const char *Lang_WindDir(int16_t deg);      /* "SE" / "DK", "" if unknown */
const char *Lang_DayShort(uint8_t wd);      /* 0 = Monday: "Mon" / "H" */
const char *Lang_DayLong(uint8_t wd);       /* "Monday" / "hétfő" */
const char *Lang_Month(uint8_t month);      /* 1..12: "December" / "december" */

/* "Wednesday, 9 December" / "december 9., szerda" */
void Lang_Date(char *s, size_t size, uint8_t month, uint8_t day, uint8_t weekday);

/* "08:15", or "8:15 AM" with hour12 */
void Lang_Clock(char *s, size_t size, uint8_t hour, uint8_t minute, bool hour12);

/* Tenths as "4.9" / "4,9"; whole numbers without decimals when drop0 and v % 10 == 0 */
void Lang_Tenths(char *s, size_t size, int v, bool drop0);

/* Temperature in tenths, rounded to whole degrees: "−3°" with a real minus sign */
void Lang_Temp(char *s, size_t size, int tenths);

/* ============================================================================
 * Windows 7 style clock: run mode and button-driven setup
 *
 * Call Clock_Init() after System_Init(), Board_Init() and VGA_Init(), then
 * Clock_Task() continuously from the main loop.
 * ========================================================================== */

void Clock_Init(void);
void Clock_Task(void);      /* non-blocking except while a screen is drawn */

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_H */
