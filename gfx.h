/*******************************************************************************
 * gfx.h - pictures: RGB565 colours, fonts, the 320 x 240 setup screen's
 * drawing and the 24-bit renderer of the 640 x 480 frame (gfx.c), weather
 * icons, forecast pages and the clock's panels (pages.c); font tables in
 * fonts24.c and fonts_setup.c
 ******************************************************************************/
#ifndef GFX_H
#define GFX_H

#include <stdbool.h>
#include <stdint.h>
#include "clock.h"
#include "online.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * RGB565 colours (red 5 bits | green 6 bits | blue 5 bits)
 * ========================================================================== */

/* RGB565 from 8-bit red, green and blue (0-255) */
#define RGB565(r, g, b)  ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

/*                          RGB565       approx. R, G, B */
#define COLOR_BLACK         0x0000u   /*   0,   0,   0 */
#define COLOR_WHITE         0xFFFFu   /* 255, 255, 255 */
#define COLOR_RED           0xF800u   /* 255,   0,   0 */
#define COLOR_GREEN         0x07E0u   /*   0, 255,   0 */
#define COLOR_BLUE          0x001Fu   /*   0,   0, 255 */
#define COLOR_CYAN          0x07FFu   /*   0, 255, 255 */
#define COLOR_MAGENTA       0xF81Fu   /* 255,   0, 255 */
#define COLOR_YELLOW        0xFFE0u   /* 255, 255,   0 */
#define COLOR_ORANGE        0xFC08u   /* 255, 130,  66 */
#define COLOR_PURPLE        0x8010u   /* 132,   0, 132 */
#define COLOR_NAVY          0x0010u   /*   0,   0, 132 */
#define COLOR_GREY          0xF7DEu   /* 247, 251, 247 */
#define COLOR_GREY2         0x8430u   /* 132, 134, 132 */
#define COLOR_LIGHT_GREY    0xC618u   /* 197, 194, 197 */
#define COLOR_DARK_GREY     0x8410u   /* 132, 130, 132 */
#define COLOR_GREY_BLUE     0x5458u   /*  82, 138, 197 */
#define COLOR_DARK_BLUE     0x01CFu   /*   0,  57, 123 */
#define COLOR_LIGHT_BLUE    0x051Fu   /*   0, 162, 255 */
#define COLOR_LIGHT_BLUE2   0x7D7Cu   /* 123, 174, 230 */

/* ============================================================================
 * 4 bpp anti-aliased proportional fonts (tools/make_font.py)
 *
 * Each glyph stores only its ink box: ink_w pixels wide, height rows, starting
 * ink_x pixels right of the pen. A row is (ink_w + 1) / 2 bytes, 4 bits of
 * coverage per pixel, high nibble = left pixel, 15 = full foreground.
 * Strings are UTF-8; a character the font lacks is drawn as '?'.
 * ========================================================================== */

typedef struct
{
    uint32_t offset;            /* first byte of the glyph in data */
    uint8_t  advance;           /* pen advance, pixels */
    int8_t   ink_x;             /* ink box left edge relative to the pen */
    uint8_t  ink_w;             /* ink box width, 0 = blank */
} CLK_GLYPH;

typedef struct
{
    uint8_t          height;    /* rows per glyph */
    uint8_t          baseline;  /* rows from the cell top to the baseline */
    uint16_t         count;     /* glyphs */
    const uint16_t  *code;      /* Unicode of each glyph, ascending */
    const CLK_GLYPH *glyph;
    const uint8_t   *data;
} CLK_FONT;

extern const CLK_FONT clk_font_small;      /* Open Sans 11 px */
extern const CLK_FONT clk_font_medium;     /* Open Sans 13 px */
extern const CLK_FONT clk_font_bold;       /* Open Sans SemiBold 13 px */

/* Next character of a UTF-8 string, *s moved past it; 0 at the end */
uint16_t ClkFont_Next(const char **s);

/* Glyph of a character, or of '?' (or the first glyph) if the font lacks it */
const CLK_GLYPH *ClkFont_Glyph(const CLK_FONT *f, uint16_t c);

/* Width of a UTF-8 string in pixels */
int ClkFont_Width(const CLK_FONT *f, const char *s);

/* ============================================================================
 * Fonts of the 640 x 480 renderer (fonts24.c, tools/make_font.py)
 *
 * Open Sans; each size twice: [0] for 4:3, [1] drawn 3/4 wide for 16:9.
 * Text sizes have ASCII, Latin-1 and Latin Extended-A; F24_F34, F24_F48 and
 * F24_F72 only digits and the signs of numbers and temperatures.
 * ========================================================================== */

enum
{
    F24_F11,     /* Regular 11 px */
    F24_F13,     /* Regular 13 px */
    F24_F13B,    /* SemiBold 13 px */
    F24_F16B,    /* SemiBold 16 px */
    F24_F20B,    /* SemiBold 20 px */
    F24_F34,     /* Light 34 px */
    F24_F48,     /* Light 48 px */
    F24_F72,     /* Light 72 px */
    F24_COUNT
};

extern const CLK_FONT *const font24[F24_COUNT][2];

/* ============================================================================
 * Fills and anti-aliased text on the 320 x 240 RGB565 screen
 *
 * Every function paints its whole box, each pixel once, so redrawing a field
 * replaces the old content without flicker. Boxes are clipped to the screen.
 * ========================================================================== */

typedef enum
{
    CLK_ALIGN_LEFT,
    CLK_ALIGN_CENTER,
    CLK_ALIGN_RIGHT
} CLK_ALIGN;

void ClkGfx_Fill(int x, int y, int w, int h, uint16_t color);
void ClkGfx_FillGradient(int x, int y, int w, int h, uint16_t top, uint16_t bottom);
void ClkGfx_Frame(int x, int y, int w, int h, uint16_t color);
int  ClkGfx_TextWidth(const CLK_FONT *f, const char *s);

/* Fills the box with bg and draws s in it, vertically centred */
void ClkGfx_Text(int x, int y, int w, int h, const CLK_FONT *f, const char *s,
                 uint16_t fg, uint16_t bg, CLK_ALIGN align);

/* Same on a vertical gradient (top row = top, bottom row = bottom) */
void ClkGfx_TextOnGradient(int x, int y, int w, int h, const CLK_FONT *f, const char *s,
                           uint16_t fg, uint16_t top, uint16_t bottom, CLK_ALIGN align);

/* ============================================================================
 * Anti-aliased 24-bit drawing for the FPGA's 640 x 480 frame
 *
 * A picture is drawn by a function that G24_Render calls once per band of
 * G24_BAND rows; each call draws the whole picture and only the band's part is
 * rasterized, so no frame buffer is needed on the PIC. A finished band goes
 * to the sink (the FPGA link) as one rectangle.
 *
 * Coordinates are design pixels (floats). On a 16:9 monitor the FPGA's frame
 * is stretched by 4/3, so design x is squeezed by 3/4 into the frame
 * (G24_Wide) and the fonts' 3/4-wide set is used: circles stay round and text
 * keeps its proportions on the screen.
 *
 * Shapes add coverage to a mask (union); G24_Fill and G24_FillV paint the
 * mask and empty it:
 *
 *     G24_Circle(x, y, 10); G24_Line(x, y, x + 30, y, 2); G24_Fill(0xFFB04A, 255);
 * ========================================================================== */

#define G24_W       640
#define G24_H       480
#define G24_BAND    32                  /* rows rasterized at a time */

typedef enum { G24_LEFT, G24_CENTER, G24_RIGHT } G24_ALIGN;

/* Draws the picture (all of it, on every call) */
typedef void (*G24_DRAW)(const void *ctx);

/* Takes a finished band: w x h pixels at frame (x, y), px[row * stride + col] = 0x00RRGGBB.
 * false stops the rendering. */
typedef bool (*G24_SINK)(int x, int y, int w, int h, const uint32_t *px, int stride);

/* Renders the frame rectangle (x, y, w, h). false if the sink stopped it. */
bool G24_Render(int x, int y, int w, int h, bool wide, G24_DRAW draw, const void *ctx, G24_SINK sink);

/* Between bands, e.g. to keep the network running; NULL for none */
void G24_SetYield(void (*fn)(void));

bool  G24_Wide(void);
float G24_DesignWidth(void);           /* 640, or 853.3 when wide */
float G24_ToDesign(int frame_x);       /* a frame column in design pixels */

/* Background of the whole band: vertical gradient from top (y0) to bottom (y1) */
void G24_Gradient(uint32_t top, uint32_t bottom, float y0, float y1);

/* The FPGA clock's own background, bit for bit (w7 model: white to E9EEF3) */
void G24_ClockBackground(void);

/* Shapes, added to the mask */
void G24_Soft(float px);               /* edge ramp width in frame pixels, 1 = normal */
void G24_Circle(float cx, float cy, float r);
void G24_Ring(float cx, float cy, float r, float w);              /* centred on radius r */
void G24_Line(float x0, float y0, float x1, float y1, float w);   /* round caps */
void G24_RRect(float x, float y, float w, float h, float r);
void G24_Poly(const float *xy, int n);                            /* convex: x0, y0, x1, y1 ... */
void G24_Area(const float *x, const float *y, int n, float base); /* polyline down to y = base */
void G24_Cut(float cx, float cy, float r);                        /* removes a disc */
void G24_Text(float x, float y, int font, const char *s, G24_ALIGN align);   /* y: baseline */

/* Paint the mask with a colour, a vertical colour gradient or an alpha ramp from y0 to y1;
 * alpha 0..255 */
void G24_Fill(uint32_t rgb, uint8_t alpha);
void G24_FillV(uint32_t top, uint32_t bottom, float y0, float y1, uint8_t alpha);
void G24_FillFade(uint32_t rgb, uint8_t a0, uint8_t a1, float y0, float y1);    /* alpha a0 -> a1 */

/* Text metrics in design pixels */
float G24_TextWidth(int font, const char *s);
const CLK_FONT *G24_Font(int font);

/* Colour helpers */
uint32_t G24_Mix(uint32_t a, uint32_t b, int t256);              /* a + (b - a) * t / 256 */

/* ============================================================================
 * Weather icons drawn with the 24-bit renderer's shapes, for any WMO code
 * ========================================================================== */

typedef enum
{
    ICON_DARK,                  /* on the dark forecast pages: white clouds */
    ICON_LIGHT                  /* on the clock's light background: outlined clouds */
} ICON_THEME;

/* Icon for WMO code 'code' centred on (cx, cy), size s design pixels square */
void Icon_Draw(float cx, float cy, float s, uint8_t code, bool day, ICON_THEME theme);

/* A raindrop or a snowflake on its own (legends, totals), size s */
void Icon_Drop(float cx, float cy, float s, uint32_t rgb);
void Icon_Flake(float cx, float cy, float s, uint32_t rgb);

/* Arrow showing where the wind blows to; deg = where it comes from */
void Icon_Wind(float cx, float cy, float s, int deg, uint32_t rgb);

/* ============================================================================
 * The 640 x 480 pictures the PIC draws with the 24-bit renderer
 *
 *   Page_Temperature     full screen: now, the next 48 hours, 15 days
 *   Page_Precipitation   full screen: totals, mm per hour for 48 hours, mm per day
 *   Panel_Weather        the clock's left side, under the calendar: the weather now
 *   Panel_Info           the clock's right side: Wi-Fi, internet, location, and the
 *                        countdown to the next forecast (redrawn alone: PANEL_NEXT)
 *
 * Each is a G24_DRAW function taking a PAGE_CTX. The panels sit where the
 * FPGA clock draws nothing but its background (Panel_Rect), on the same
 * background, so they blend in.
 * ========================================================================== */

typedef enum { LINK_DOWN, LINK_BUSY, LINK_UP } PAGE_LINK;

typedef struct
{
    PAGE_LINK   link;
    const char *status;             /* what the connection is doing, in the current language */
    const char *ssid;
    int8_t      rssi;               /* dBm, 0 = not known */
    uint8_t     channel;            /* 0 = not known */
    uint32_t    ip;                 /* a.b.c.d as 0xaabbccdd, 0 = none */
    bool        ntp_ok;
    uint8_t     ntp_hour, ntp_minute;   /* local time of the last time sync */
    bool        wx_ok;
    uint8_t     wx_hour, wx_minute;     /* local time of the last weather answer */
} PAGE_CONN;

typedef struct
{
    const WEATHER *wx;              /* NULL: no weather yet */
    const GEO     *geo;             /* where (names, or coordinates set by hand) */
    const char    *tz_name;         /* "" if not known */
    int32_t        tz_offset;       /* seconds east of UTC */
    PAGE_CONN      conn;
    CLK_DATETIME   now;             /* local time */
    uint8_t        weekday;         /* 0 = Monday */
    bool           hour12;
    int16_t        next_s;          /* seconds to the next forecast, -1: none planned */
    uint16_t       every_s;         /* the clock's time between two forecasts */
} PAGE_CTX;

typedef enum { PANEL_WEATHER, PANEL_INFO, PANEL_NEXT } PANEL;   /* PANEL_NEXT: the countdown */

void Page_Temperature(const void *ctx);
void Page_Precipitation(const void *ctx);
void Panel_Weather(const void *ctx);
void Panel_Info(const void *ctx);

/* Frame rectangle of a panel for the 4:3 or the 16:9 clock layout */
void Panel_Rect(PANEL p, bool wide, int *x, int *y, int *w, int *h);

#ifdef __cplusplus
}
#endif

#endif /* GFX_H */
