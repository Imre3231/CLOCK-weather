/*******************************************************************************
 * pages.c - weather icons and the 640 x 480 pictures the PIC draws: the
 * forecast pages and the clock's side panels (gfx.h)
 ******************************************************************************/
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gfx.h"

/* ============================================================================
 * Weather icons drawn with the 24-bit renderer's shapes, for any WMO code
 *
 * Each icon is laid out on a 64-unit square: sun or moon, one or two clouds,
 * then what falls from them (streaks of rain, drizzle dots, flakes, hail,
 * a bolt, fog lines).
 * ========================================================================== */

#define PI_F    3.14159265f

typedef struct
{
    uint32_t sun_top, sun_bottom, glow;
    uint32_t moon_top, moon_bottom;
    uint32_t cloud_top, cloud_bottom, edge;
    uint32_t grey_top, grey_bottom;
    uint32_t rain, snow, bolt, fog, hail;
} STYLE;

static const STYLE style_dark =
{
    0xFFDB5E, 0xFF9F1C, 0xFFC542,
    0xF7EFD2, 0xDCC88A,
    0xFFFFFF, 0xC9D5E2, 0,
    0xAEBBC9, 0x738294,
    0x56B8FF, 0xEEF6FF, 0xFFD43B, 0xC3CFDB, 0xE4F1FF
};

static const STYLE style_light =
{
    0xFFC83A, 0xF28C00, 0,
    0xEADCAD, 0xC3AA5E,
    0xFFFFFF, 0xD2DBE5, 0x8695A7,
    0xBCC6D1, 0x8C99A8,
    0x2D8BDF, 0x4C9EE3, 0xF0AE00, 0x9AA7B6, 0x7FB2E3
};

static const STYLE *st;
static float ox, oy, u;                     /* centre and unit of the 64-unit square */

static float X(float v) { return ox + (v - 32.0f) * u; }
static float Y(float v) { return oy + (v - 32.0f) * u; }

/* ------------------------------------------------------------------ parts */

static void sun(float cx, float cy, float r, bool rays)
{
    int i;

    if (st->glow)
    {
        G24_Soft(r * u * 1.1f);
        G24_Circle(X(cx), Y(cy), r * 1.3f * u);
        G24_Fill(st->glow, 60);
        G24_Soft(1.0f);
    }
    if (rays)
    {
        for (i = 0; i < 8; i++)
        {
            float a = (float)i * PI_F / 4.0f + PI_F / 8.0f, c = cosf(a), s = sinf(a);

            G24_Line(X(cx + c * r * 1.42f), Y(cy + s * r * 1.42f), X(cx + c * r * 1.78f), Y(cy + s * r * 1.78f),
                     r * 0.19f * u);
        }
        G24_Fill(st->sun_bottom, 255);
    }
    G24_Circle(X(cx), Y(cy), r * u);
    G24_FillV(st->sun_top, st->sun_bottom, Y(cy - r), Y(cy + r), 255);
}

static void moon(float cx, float cy, float r)
{
    if (st->glow)
    {
        G24_Soft(r * u);
        G24_Circle(X(cx), Y(cy), r * 1.2f * u);
        G24_Fill(st->moon_top, 40);
        G24_Soft(1.0f);
    }
    G24_Circle(X(cx), Y(cy), r * u);
    G24_Cut(X(cx + r * 0.52f), Y(cy - r * 0.36f), r * 0.80f * u);
    G24_FillV(st->moon_top, st->moon_bottom, Y(cy - r), Y(cy + r), 255);
}

/* Cloud of width w centred at (cx, cy) on the square; g grows it (outline) */
static void cloud_shape(float cx, float cy, float w, float g)
{
    float h = 0.32f * w;

    G24_RRect(X(cx - 0.5f * w) - g, Y(cy - 0.02f * w) - g, w * u + 2.0f * g, h * u + 2.0f * g, 0.5f * h * u + g);
    G24_Circle(X(cx - 0.20f * w), Y(cy - 0.02f * w), 0.20f * w * u + g);
    G24_Circle(X(cx + 0.07f * w), Y(cy - 0.10f * w), 0.27f * w * u + g);
}

static void cloud(float cx, float cy, float w, bool grey)
{
    uint32_t top = grey ? st->grey_top : st->cloud_top, bottom = grey ? st->grey_bottom : st->cloud_bottom;

    if (st->edge)
    {
        cloud_shape(cx, cy, w, 1.1f);
        G24_Fill(st->edge, 255);
    }
    cloud_shape(cx, cy, w, 0.0f);
    G24_FillV(top, bottom, Y(cy - 0.37f * w), Y(cy + 0.30f * w), 255);
}

/* n slanted streaks under a cloud */
static void rain(int n, uint32_t rgb)
{
    static const float sx[4][4] = { { 26, 38 }, { 22, 32, 42 }, { 19, 27, 35, 43 }, { 19, 27, 35, 43 } };
    static const float sy[4] = { 0, 4, 1, 5 };
    int i;

    for (i = 0; i < n; i++)
    {
        float x = sx[n - 2][i], y = 46.0f + sy[i];

        G24_Line(X(x + 2.2f), Y(y), X(x - 1.6f), Y(y + 9.0f), 3.2f * u);
    }
    G24_Fill(rgb, 255);
}

static void dots(int n, uint32_t rgb, float r)
{
    static const float dx[3] = { 23, 32, 41 }, dy[3] = { 49, 55, 50 };
    int i;

    for (i = 0; i < n; i++)
        G24_Circle(X(dx[i]), Y(dy[i]), r * u);
    G24_Fill(rgb, 255);
}

static void flake_shape(float cx, float cy, float r, float w)
{
    int i;

    for (i = 0; i < 3; i++)
    {
        float a = (float)i * PI_F / 3.0f + PI_F / 2.0f, c = cosf(a) * r, s = sinf(a) * r;

        G24_Line(cx - c, cy - s, cx + c, cy + s, w);
    }
}

static void flakes(int n, uint32_t rgb)
{
    static const float fx[3][3] = { { 25, 40 }, { 21, 32, 43 }, { 21, 32, 43 } };
    static const float fy[3] = { 50, 55, 50 };
    int i;

    for (i = 0; i < n; i++)
        flake_shape(X(fx[n - 2][i]), Y(fy[i]), 5.0f * u, 1.7f * u);
    G24_Fill(rgb, 255);
}

static void bolt(void)
{
    const float up[10] = { X(38), Y(30), X(27), Y(46), X(33), Y(46), X(36), Y(41), X(41), Y(30) };
    const float lo[8] = { X(33), Y(46), X(29), Y(60), X(42), Y(41), X(36), Y(41) };

    if (st->edge)
    {
        G24_Soft(2.2f);
        G24_Poly(up, 5);
        G24_Poly(lo, 4);
        G24_Fill(st->edge, 160);
        G24_Soft(1.0f);
    }
    G24_Poly(up, 5);
    G24_Poly(lo, 4);
    G24_Fill(st->bolt, 255);
}

static void fog(int first)
{
    int i;

    for (i = first; i < 3; i++)
    {
        float y = 44.0f + 6.5f * (float)i;

        G24_Line(X(i == 1 ? 18 : 13), Y(y), X(i == 1 ? 51 : 46), Y(y), 3.0f * u);
    }
    G24_Fill(st->fog, 255);
}

/* ------------------------------------------------------------------ icons */

void Icon_Draw(float cx, float cy, float s, uint8_t code, bool day, ICON_THEME theme)
{
    bool falls = (code >= 51u && code <= 67u) || (code >= 71u && code <= 86u) || code >= 95u;
    bool shower = code >= 80u && code <= 86u;

    st = (theme == ICON_LIGHT) ? &style_light : &style_dark;
    ox = cx;
    oy = cy;
    u = s / 64.0f;

    if (code == 0u)
    {
        if (day)
            sun(32, 32, 13.0f, true);
        else
            moon(32, 32, 17.0f);
        return;
    }
    if (code <= 2u)
    {
        if (day)
            sun(code == 1u ? 25 : 24, code == 1u ? 25 : 24, code == 1u ? 12.0f : 11.0f, true);
        else
            moon(24, 23, 14.0f);
        cloud(code == 1u ? 40 : 37, 42, code == 1u ? 34 : 44, false);
        return;
    }
    if (code == 45u || code == 48u)
    {
        cloud(33, 29, 48, false);
        fog(0);
        return;
    }
    if (!falls)                                 /* 3, overcast, and unknown codes */
    {
        cloud(40, 30, 36, true);
        cloud(30, 40, 48, false);
        return;
    }

    if (shower)
    {
        if (day)
            sun(22, 19, 9.0f, true);
        else
            moon(21, 18, 11.0f);
        cloud(36, 31, 46, false);
    }
    else
    {
        if (code >= 95u || code == 65u || code == 75u || code == 82u)
            cloud(40, 22, 34, true);
        cloud(32, 30, 50, code >= 95u);
    }

    switch (code)
    {
    case 51: dots(2, st->rain, 2.2f);                       break;
    case 53: dots(3, st->rain, 2.2f);                       break;
    case 55: dots(3, st->rain, 2.8f);                       break;
    case 56: case 57: dots(3, st->hail, 2.6f);              break;
    case 61: case 80: rain(2, st->rain);                    break;
    case 63: case 81: rain(3, st->rain);                    break;
    case 65: case 82: rain(4, st->rain);                    break;
    case 66: case 67: rain(2, st->rain); flakes(2, st->snow); break;
    case 71: case 85: flakes(2, st->snow);                  break;
    case 73: case 75: case 86: flakes(3, st->snow);         break;
    case 77: dots(3, st->snow, 2.0f);                       break;
    case 96: case 99: bolt(); dots(2, st->hail, 2.4f);      break;
    default: bolt();                                        break;
    }
}

void Icon_Drop(float cx, float cy, float s, uint32_t rgb)
{
    float r = 0.30f * s, tri[6];

    tri[0] = cx - 0.93f * r;    tri[1] = cy + 0.12f * s - 0.35f * r;
    tri[2] = cx;                tri[3] = cy - 0.50f * s;
    tri[4] = cx + 0.93f * r;    tri[5] = tri[1];
    G24_Circle(cx, cy + 0.12f * s, r);
    G24_Poly(tri, 3);
    G24_Fill(rgb, 255);
}

void Icon_Flake(float cx, float cy, float s, uint32_t rgb)
{
    flake_shape(cx, cy, 0.48f * s, 0.12f * s);
    G24_Fill(rgb, 255);
}

void Icon_Wind(float cx, float cy, float s, int deg, uint32_t rgb)
{
    float a = ((float)deg + 180.0f) * PI_F / 180.0f;    /* where it blows to; 0 = north = up */
    float dx = sinf(a), dy = -cosf(a), r = 0.5f * s;
    float tip_x = cx + dx * r, tip_y = cy + dy * r;
    float tri[6];

    tri[0] = tip_x;                                     tri[1] = tip_y;
    tri[2] = tip_x - dx * 0.55f * s + dy * 0.30f * s;   tri[3] = tip_y - dy * 0.55f * s - dx * 0.30f * s;
    tri[4] = tip_x - dx * 0.55f * s - dy * 0.30f * s;   tri[5] = tip_y - dy * 0.55f * s + dx * 0.30f * s;
    G24_Line(cx - dx * r, cy - dy * r, cx + dx * 0.1f * r, cy + dy * 0.1f * r, 0.13f * s);
    G24_Poly(tri, 3);
    G24_Fill(rgb, 255);
}

/* ============================================================================
 * The 640 x 480 pictures the PIC draws with the 24-bit renderer
 *
 * Layouts are in design pixels: 640 x 480 on a 4:3 monitor, 853 x 480 on a
 * 16:9 one (the renderer squeezes them into the frame), so the wide pages get
 * wider charts.
 * ========================================================================== */

/* Forecast pages: dark blue */
#define BG_TOP      0x0A1B31u
#define BG_BOTTOM   0x174170u
#define GLOW        0x2D72B8u
#define CARD        0xFFFFFFu
#define TXT         0xFFFFFFu
#define TXT2        0xAFC3D7u
#define TXT3        0x8099B3u
#define WARM        0xFFB45Au
#define COLD        0x78C9FFu
#define RAIN_TOP    0x6FCBFFu
#define RAIN_BOTTOM 0x2C88DCu
#define SNOW        0xE4F2FFu
#define ACCENT      0x8CCBFFu
#define WEEKEND     0xFFA28Fu

/* Clock panels: the clock's own colours */
#define P_TEXT      0x1E1E1Eu
#define P_TIME      0x3A4651u
#define P_GREY      0x6F7A86u
#define P_BLUE      0x1D5DB0u
#define P_RULE      0xD5DCE4u
#define P_OK        0x2EA84Au
#define P_BUSY      0xE39B12u
#define P_FAIL      0xD64541u

#define NONE        WEATHER_NONE

/* ------------------------------------------------------------------ helpers */

static void text(float x, float y, int font, const char *s, G24_ALIGN a, uint32_t rgb)
{
    G24_Text(x, y, font, s, a);
    G24_Fill(rgb, 255);
}

static float width(int font, const char *s)
{
    return G24_TextWidth(font, s);
}

/* Cuts s (UTF-8, in place) until it fits w, ending it with an ellipsis */
static char *fit(char *s, int font, float w)
{
    size_t n = strlen(s);

    if (width(font, s) <= w)
        return s;
    while (n > 0u)
    {
        do
            n--;
        while (n > 0u && ((uint8_t)s[n] & 0xC0u) == 0x80u);
        while (n > 0u && s[n - 1u] == ' ')
            n--;
        strcpy(s + n, "\xE2\x80\xA6");
        if (width(font, s) <= w)
            break;
    }
    return s;
}

static void card(float x, float y, float w, float h)
{
    G24_RRect(x, y, w, h, 14.0f);
    G24_Fill(CARD, 17);
}

static const char *temp(int tenths, char *buf)
{
    if (tenths == NONE)
        return "\xE2\x80\x93";                  /* en dash */
    Lang_Temp(buf, 12, tenths);
    return buf;
}

/* "4.9 mm" / "4,9 mm"; whole millimetres from 10 mm on */
static const char *mm(int tenths, char *buf, size_t size)
{
    char v[12];

    if (tenths == NONE || tenths < 0)
        tenths = 0;
    Lang_Tenths(v, sizeof v, tenths >= 100 ? (tenths + 5) / 10 * 10 : tenths, tenths >= 100 || tenths == 0);
    snprintf(buf, size, "%s mm", v);
    return buf;
}

/* Colour of a temperature (tenths): cold blue, pale at 5 degC, warm orange */
static uint32_t temp_colour(float t)
{
    if (t <= 50.0f)
        return G24_Mix(COLD, 0xFFF0D0u, (int)(fmaxf(0.0f, (t + 100.0f) / 150.0f) * 256.0f));
    return G24_Mix(0xFFF0D0u, WARM, (int)(fminf(1.0f, (t - 50.0f) / 150.0f) * 256.0f));
}

/* Country of a location in the current language */
static const char *country_of(const GEO *g)
{
    const char *s = Place_Country(g->country_code, Lang_Get() == LANG_HU);

    return s ? s : g->country;
}

/* How a location was found */
static const char *source_of(const GEO *g)
{
    return Lang_Text(g->source == GEO_MANUAL ? T_MANUAL : g->source == GEO_WIFI ? T_AUTO_WIFI : T_AUTO_IP);
}

/* Place name and the line under it: region and country, or how the coordinates were set */
static void place(const PAGE_CTX *c, char *title, size_t tsize, char *sub, size_t ssize)
{
    const GEO *g = c->geo;

    if (g && g->valid && g->city[0])
    {
        const char *country = country_of(g);

        snprintf(title, tsize, "%s", g->city);
        snprintf(sub, ssize, "%s%s%s", g->region, g->region[0] && country[0] ? ", " : "", country);
    }
    else if (g && g->valid)
    {
        Geo_Coords(title, (unsigned)tsize, g->lat, g->lon);
        snprintf(sub, ssize, "%s", source_of(g));
    }
    else
    {
        snprintf(title, tsize, "%s", Lang_Text(T_LOCATION));
        sub[0] = 0;
    }
}

/* ------------------------------------------------------------------ page frame */

static void header(const PAGE_CTX *c, float W, int page, TEXT title_id)
{
    char title[64], sub[96], s[40];
    float right;

    G24_Gradient(BG_TOP, BG_BOTTOM, 0.0f, 480.0f);
    G24_Soft(170.0f);
    G24_Circle(110.0f, 30.0f, 150.0f);
    G24_Fill(GLOW, 64);
    G24_Soft(1.0f);

    Lang_Clock(s, sizeof s, c->now.hour, c->now.minute, c->hour12);
    text(W - 24.0f, 31.0f, F24_F20B, s, G24_RIGHT, TXT);
    Lang_Date(s, sizeof s, c->now.month, c->now.day, c->weekday);
    text(W - 24.0f, 49.0f, F24_F13, s, G24_RIGHT, TXT2);
    right = fmaxf(width(F24_F13, s), 70.0f);

    place(c, title, sizeof title, sub, sizeof sub);
    text(24.0f, 31.0f, F24_F20B, fit(title, F24_F20B, W * 0.5f - 110.0f), G24_LEFT, TXT);
    text(24.0f, 49.0f, F24_F13, fit(sub, F24_F13, W - right - 90.0f), G24_LEFT, TXT2);

    text(W * 0.5f, 27.0f, F24_F13B, Lang_Text(title_id), G24_CENTER, ACCENT);
    G24_Circle(W * 0.5f - 7.0f, 40.0f, 3.0f);
    G24_Fill(TXT, page == 0 ? 255 : 70);
    G24_Circle(W * 0.5f + 7.0f, 40.0f, 3.0f);
    G24_Fill(TXT, page == 1 ? 255 : 70);
}

static void footer(const PAGE_CTX *c, float W)
{
    char s[48], t[16];

    if (c->conn.wx_ok)
    {
        const WEATHER *w = c->wx;

        Lang_Clock(t, sizeof t, c->conn.wx_hour, c->conn.wx_minute, c->hour12);
        if (w && w->at.day != c->now.day)       /* an old forecast: say which day */
            snprintf(s, sizeof s, "%s %s %s", Lang_Text(T_UPDATED),
                     Lang_DayShort(Weather_Weekday(w->at.year, w->at.month, w->at.day)), t);
        else
            snprintf(s, sizeof s, "%s %s", Lang_Text(T_UPDATED), t);
        text(24.0f, 474.0f, F24_F11, s, G24_LEFT, TXT3);
    }
    text(W - 24.0f, 474.0f, F24_F11, Lang_Text(T_CREDIT), G24_RIGHT, TXT3);
}

/* Hour labels under a 48-slot chart: every 3 hours, the day's name at midnight */
static void hour_labels(const WEATHER *w, float x0, float step, float y)
{
    char s[8];
    int k, j;

    for (k = 1; k < w->hours; k += 3)
    {
        bool midnight = false;

        for (j = k - 1; j <= k + 1 && j < w->hours; j++)
            midnight |= (w->hour[j].hour == 0u && j > 0);
        if (midnight)
        {
            for (j = k - 1; j <= k + 1 && j < w->hours; j++)
                if (w->hour[j].hour == 0u)
                    break;
            text(x0 + ((float)k + 0.5f) * step, y, F24_F11,
                 Lang_DayShort((uint8_t)((w->day[0].weekday + (w->hour[j].day != w->day[0].day ? 1 : 0) +
                                          (j >= 24 && w->hour[j].day != w->hour[j - 24].day ? 1 : 0)) % 7)),
                 G24_CENTER, TXT);
            continue;
        }
        snprintf(s, sizeof s, "%02u", w->hour[k].hour);
        text(x0 + ((float)k + 0.5f) * step, y, F24_F11, s, G24_CENTER, TXT3);
    }
}

/* Day separators of a 48-slot chart */
static void midnights(const WEATHER *w, float x0, float step, float ya, float yb)
{
    int k;

    for (k = 1; k < w->hours; k++)
        if (w->hour[k].hour == 0u)
            G24_Line(x0 + (float)k * step, ya, x0 + (float)k * step, yb, 1.0f);
    G24_Fill(TXT, 34);
}

/* ------------------------------------------------------------------ temperature page */

static void stat(float x, float y, TEXT label, const char *value)
{
    text(x, y, F24_F11, Lang_Text(label), G24_LEFT, TXT3);
    text(x, y + 16.0f, F24_F13B, value, G24_LEFT, TXT);
}

static void now_card(const PAGE_CTX *c, float W)
{
    const WEATHER *w = c->wx;
    const WEATHER_DAY *d = &w->day[0];
    char s[48], a[12], b[12], desc[48];
    float y0 = 58.0f, x, tx, cw = W >= 700.0f ? 132.0f : 112.0f;
    float sx = W - 28.0f - 2.0f * cw;           /* stats from here */
    int font;

    card(16.0f, y0, W - 32.0f, 114.0f);
    Icon_Draw(76.0f, y0 + 57.0f, 92.0f, w->code, w->is_day != 0u, ICON_DARK);

    temp(w->temp, a);
    text(132.0f, y0 + 84.0f, F24_F72, a, G24_LEFT, TXT);
    tx = 132.0f + width(F24_F72, a) + 18.0f;

    snprintf(desc, sizeof desc, "%s", Lang_Weather(w->code));
    font = width(F24_F16B, desc) <= sx - tx - 10.0f ? F24_F16B : F24_F13B;
    text(tx, y0 + 43.0f, font, fit(desc, font, sx - tx - 10.0f), G24_LEFT, TXT);
    snprintf(s, sizeof s, "%s %s", Lang_Text(T_FEELS), temp(w->feels, a));
    text(tx, y0 + 65.0f, F24_F13, fit(s, F24_F13, sx - tx - 10.0f), G24_LEFT, TXT2);
    snprintf(s, sizeof s, "%s %s  \xC2\xB7  %s %s", Lang_Text(T_MAX), temp(d->tmax, a), Lang_Text(T_MIN),
             temp(d->tmin, b));
    text(tx, y0 + 87.0f, F24_F13, fit(s, F24_F13, sx - tx - 10.0f), G24_LEFT, TXT2);

    x = sx;
    if (w->wind != NONE)
    {
        snprintf(s, sizeof s, "%d km/h %s", (w->wind + 5) / 10, Lang_WindDir(w->wind_dir));
        stat(x, y0 + 25.0f, T_WIND, s);
        if (w->wind_dir != NONE)
            Icon_Wind(x + width(F24_F13B, s) + 10.0f, y0 + 36.0f, 12.0f, w->wind_dir, TXT2);
    }
    if (w->pressure != NONE)
    {
        snprintf(s, sizeof s, "%d hPa", (w->pressure + 5) / 10);
        stat(x, y0 + 57.0f, T_PRESSURE, s);
    }
    if (d->sunrise != NONE)
    {
        Lang_Clock(s, sizeof s, (uint8_t)(d->sunrise / 60), (uint8_t)(d->sunrise % 60), c->hour12);
        stat(x, y0 + 89.0f, T_SUNRISE, s);
    }
    x = sx + cw;
    if (w->humidity != NONE)
    {
        snprintf(s, sizeof s, "%d%%", w->humidity);
        stat(x, y0 + 25.0f, T_HUMIDITY, s);
    }
    stat(x, y0 + 57.0f, T_PRECIP_TODAY, mm(d->precip, s, sizeof s));
    if (d->sunset != NONE)
    {
        Lang_Clock(s, sizeof s, (uint8_t)(d->sunset / 60), (uint8_t)(d->sunset % 60), c->hour12);
        stat(x, y0 + 89.0f, T_SUNSET, s);
    }
}

static void hours_card(const WEATHER *w, float W)
{
    float y0 = 180.0f, x0 = 32.0f, step = (W - 64.0f) / 48.0f;
    float px[WEATHER_HOURS], py[WEATHER_HOURS], lo = 1e9f, hi = -1e9f, ya = y0 + 74.0f, yb = y0 + 102.0f;
    char s[12];
    int k, n = w->hours;

    card(16.0f, y0, W - 32.0f, 136.0f);
    text(x0, y0 + 21.0f, F24_F13B, Lang_Text(T_NEXT48), G24_LEFT, TXT);
    text(W - 32.0f, y0 + 21.0f, F24_F11, "\xC2\xB0" "C", G24_RIGHT, TXT3);
    if (n < 2)
        return;
    for (k = 0; k < n; k++)
        if (w->hour[k].temp != NONE)
        {
            lo = fminf(lo, w->hour[k].temp);
            hi = fmaxf(hi, w->hour[k].temp);
        }
    if (hi < lo)
        return;
    if (hi - lo < 40.0f)                        /* at least 4 degrees of scale */
    {
        hi += (40.0f - (hi - lo)) * 0.5f;
        lo = hi - 40.0f;
    }
    for (k = 0; k < n; k++)
    {
        float t = (w->hour[k].temp == NONE) ? lo : w->hour[k].temp;

        px[k] = x0 + ((float)k + 0.5f) * step;
        py[k] = yb - (t - lo) / (hi - lo) * (yb - ya);
    }

    midnights(w, x0, step, y0 + 30.0f, y0 + 114.0f);
    G24_Area(px, py, n, y0 + 112.0f);
    G24_FillFade(WARM, 64, 0, ya, y0 + 112.0f);
    for (k = 0; k + 1 < n; k++)
    {
        G24_Line(px[k], py[k], px[k + 1], py[k + 1], 2.4f);
        G24_Fill(temp_colour(0.5f * (w->hour[k].temp + w->hour[k + 1].temp)), 255);
    }
    for (k = 1; k < n; k += 3)
    {
        Icon_Draw(px[k], y0 + 44.0f, 26.0f, w->hour[k].code, w->hour[k].is_day != 0u, ICON_DARK);
        G24_Circle(px[k], py[k], 3.2f);
        G24_Fill(TXT, 255);
        text(px[k], py[k] - 8.0f, F24_F11, temp(w->hour[k].temp, s), G24_CENTER, TXT);
    }
    hour_labels(w, x0, step, y0 + 128.0f);
}

static void days_card(const WEATHER *w, float W)
{
    float y0 = 326.0f, x0 = 32.0f, cw = (W - 64.0f) / 15.0f, lo = 1e9f, hi = -1e9f;
    float ya = y0 + 92.0f, yb = y0 + 117.0f;
    char s[12];
    int i;

    card(16.0f, y0, W - 32.0f, 138.0f);
    for (i = 0; i < w->days; i++)
    {
        if (w->day[i].tmin != NONE)
            lo = fminf(lo, w->day[i].tmin);
        if (w->day[i].tmax != NONE)
            hi = fmaxf(hi, w->day[i].tmax);
    }
    if (hi - lo < 10.0f)
        hi = lo + 10.0f;

    G24_RRect(x0 + 1.0f, y0 + 6.0f, cw - 2.0f, 126.0f, 10.0f);     /* today */
    G24_Fill(TXT, 18);
    for (i = 0; i < w->days && i < 15; i++)
    {
        const WEATHER_DAY *d = &w->day[i];
        float cx = x0 + ((float)i + 0.5f) * cw;

        text(cx, y0 + 24.0f, F24_F13B, Lang_DayShort(d->weekday), G24_CENTER, d->weekday >= 5u ? WEEKEND : TXT);
        snprintf(s, sizeof s, "%u", d->day);
        text(cx, y0 + 38.0f, F24_F11, s, G24_CENTER, TXT3);
        Icon_Draw(cx, y0 + 58.0f, 30.0f, d->code, true, ICON_DARK);
        if (d->tmax != NONE && d->tmin != NONE)
        {
            /* a bar from the low to the high on a scale shared by all days; the values follow it */
            float ty = ya + (hi - d->tmax) / (hi - lo) * (yb - ya);
            float by = ya + (hi - d->tmin) / (hi - lo) * (yb - ya);

            G24_Line(cx, ty, cx, by, 5.0f);
            G24_FillV(WARM, COLD, ya, yb, 255);
            text(cx, ty - 6.0f, F24_F13B, temp(d->tmax, s), G24_CENTER, WARM);
            text(cx, by + 15.0f, F24_F13, temp(d->tmin, s), G24_CENTER, COLD);
        }
    }
}

void Page_Temperature(const void *ctx)
{
    const PAGE_CTX *c = ctx;
    float W = G24_DesignWidth();

    header(c, W, 0, T_TEMP_TITLE);
    if (!c->wx)
    {
        text(W * 0.5f, 250.0f, F24_F16B, Lang_Text(T_NO_DATA), G24_CENTER, TXT2);
        return;
    }
    now_card(c, W);
    hours_card(c->wx, W);
    days_card(c->wx, W);
    footer(c, W);
}

/* ------------------------------------------------------------------ precipitation page */

/* Smallest of 1, 2, 3, 5 x 10^n (tenths) at or above v */
static int nice(int v, int least)
{
    static const int step[] = { 5, 10, 20, 30, 50, 100, 200, 300, 500, 1000, 2000, 5000 };
    unsigned i;

    v = v < least ? least : v;
    for (i = 0; i < sizeof step / sizeof step[0]; i++)
        if (step[i] >= v)
            return step[i];
    return v;
}

static void summary_card(const PAGE_CTX *c, float W)
{
    const WEATHER *w = c->wx;
    float y0 = 58.0f, x, rx = W * 0.5f + 20.0f, rw = W - 32.0f - rx;
    char s[96], a[24], b[16];
    int k, h24 = 0, h48 = 0, d15 = 0, wet = 0, start = -1, peak = -1, snow = 0;

    for (k = 0; k < w->hours; k++)
    {
        int p = w->hour[k].precip == NONE ? 0 : w->hour[k].precip;

        if (k < 24)
            h24 += p;
        h48 += p;
        if (p >= 1 && start < 0)
            start = k;
        if (p >= 1 && (peak < 0 || p > w->hour[peak].precip))
            peak = k;
        if (w->hour[k].snow != NONE && w->hour[k].snow > 0)
            snow += w->hour[k].snow;
    }
    for (k = 0; k < w->days; k++)
        if (w->day[k].precip != NONE)
        {
            d15 += w->day[k].precip;
            wet += w->day[k].precip >= 1;
        }

    card(16.0f, y0, W - 32.0f, 114.0f);
    Icon_Drop(58.0f, y0 + 50.0f, 44.0f, RAIN_TOP);
    text(92.0f, y0 + 26.0f, F24_F13, Lang_Text(T_NEXT24_TOTAL), G24_LEFT, TXT2);
    Lang_Tenths(a, sizeof a, h24, h24 == 0);
    text(90.0f, y0 + 74.0f, F24_F48, a, G24_LEFT, TXT);
    x = 90.0f + width(F24_F48, a) + 6.0f;
    text(x, y0 + 74.0f, F24_F16B, "mm", G24_LEFT, TXT);

    text(rx, y0 + 30.0f, F24_F13, Lang_Text(T_NEXT48_TOTAL), G24_LEFT, TXT2);
    text(rx + rw, y0 + 30.0f, F24_F13B, mm(h48, a, sizeof a), G24_RIGHT, TXT);
    text(rx, y0 + 52.0f, F24_F13, Lang_Text(T_DAYS15_TOTAL), G24_LEFT, TXT2);
    text(rx + rw, y0 + 52.0f, F24_F13B, mm(d15, a, sizeof a), G24_RIGHT, TXT);
    text(rx, y0 + 74.0f, F24_F13, Lang_Text(T_WET_DAYS), G24_LEFT, TXT2);
    snprintf(a, sizeof a, "%d / %u", wet, w->days);
    text(rx + rw, y0 + 74.0f, F24_F13B, a, G24_RIGHT, TXT);

    /* when it starts and how hard: from the hourly values */
    if (start < 0)
        snprintf(s, sizeof s, "%s", Lang_Text(T_NO_PRECIP48));
    else
    {
        const WEATHER_HOUR *h0 = &w->hour[start], *hp = &w->hour[peak];
        const char *when = start < 24 && h0->day == w->hour[0].day ? Lang_Text(T_TODAY) :
                           Lang_DayLong(w->day[h0->day == w->day[0].day ? 0 : h0->day == w->day[1].day ? 1 : 2].weekday);

        Lang_Clock(b, sizeof b, h0->hour, 0, c->hour12);
        Lang_Tenths(a, sizeof a, hp->precip, false);
        snprintf(s, sizeof s, "%s: %s %s  \xC2\xB7  %s: %s %s", Lang_Text(T_STARTS), when, b, Lang_Text(T_PEAK),
                 a, Lang_Text(T_MM_H));
        Lang_Clock(b, sizeof b, hp->hour, 0, c->hour12);
        snprintf(s + strlen(s), sizeof s - strlen(s), " (%s)", b);
        if (snow > 0)
        {
            Lang_Tenths(a, sizeof a, snow, true);
            snprintf(s + strlen(s), sizeof s - strlen(s), "  \xC2\xB7  %s %s cm", Lang_Text(T_SNOW), a);
        }
    }
    text(32.0f, y0 + 102.0f, F24_F13B, fit(s, F24_F13B, W - 64.0f), G24_LEFT, ACCENT);
}

static void legend(float x, float y, uint32_t rgb, const char *label, bool line)
{
    if (line)
        G24_Line(x, y - 4.0f, x + 12.0f, y - 4.0f, 2.0f);
    else
        G24_RRect(x, y - 9.0f, 10.0f, 10.0f, 2.0f);
    G24_Fill(rgb, 255);
    text(x + (line ? 16.0f : 14.0f), y, F24_F11, label, G24_LEFT, TXT2);
}

static void rain_hours_card(const WEATHER *w, float W)
{
    float y0 = 180.0f, x0 = 58.0f, step = (W - 32.0f - x0) / 48.0f;
    float base = y0 + 106.0f, top = y0 + 40.0f, px[WEATHER_HOURS], py[WEATHER_HOURS], x;
    char s[16];
    int k, n = w->hours, peak = 0, scale;

    card(16.0f, y0, W - 32.0f, 136.0f);
    snprintf(s, sizeof s, "%s", Lang_Text(T_MM_H));
    text(32.0f, y0 + 21.0f, F24_F13B, Lang_Text(T_NEXT48), G24_LEFT, TXT);
    text(32.0f + width(F24_F13B, Lang_Text(T_NEXT48)) + 8.0f, y0 + 21.0f, F24_F11, s, G24_LEFT, TXT3);
    x = W - 32.0f - width(F24_F11, Lang_Text(T_CHANCE)) - 16.0f;
    legend(x, y0 + 21.0f, TXT2, Lang_Text(T_CHANCE), true);
    x -= width(F24_F11, Lang_Text(T_SNOW)) + 30.0f;
    legend(x, y0 + 21.0f, SNOW, Lang_Text(T_SNOW), false);
    x -= width(F24_F11, Lang_Text(T_RAIN)) + 30.0f;
    legend(x, y0 + 21.0f, RAIN_TOP, Lang_Text(T_RAIN), false);
    if (n < 2)
        return;

    for (k = 0; k < n; k++)
        if (w->hour[k].precip != NONE && w->hour[k].precip > peak)
            peak = w->hour[k].precip;
    scale = nice(peak, 10);                     /* mm/h at the top line, tenths */

    for (k = 0; k <= 2; k++)                    /* grid: 0, half, full */
    {
        float y = base - (top - base) * -0.5f * (float)k;

        G24_Line(x0 - 2.0f, y, W - 32.0f, y, 1.0f);
        G24_Fill(TXT, k ? 22 : 50);
        Lang_Tenths(s, sizeof s, scale * k / 2, true);
        text(x0 - 8.0f, y + 4.0f, F24_F11, s, G24_RIGHT, TXT3);
    }
    midnights(w, x0, step, y0 + 34.0f, base);

    for (k = 0; k < n; k++)                     /* bars */
    {
        int p = w->hour[k].precip == NONE ? 0 : w->hour[k].precip;
        float h = (float)(p > scale ? scale : p) / (float)scale * (base - top);
        float cx = x0 + ((float)k + 0.5f) * step;

        if (p <= 0 || h < 1.0f)
            continue;
        G24_RRect(cx - step * 0.36f, base - h, step * 0.72f, h, 2.0f);
        if (w->hour[k].snow != NONE && w->hour[k].snow > 0)
            G24_Fill(SNOW, 235);
        else
            G24_FillV(RAIN_TOP, RAIN_BOTTOM, base - h, base, 255);
    }
    for (k = 0; k < n; k++)                     /* chance of precipitation */
    {
        int p = w->hour[k].prob == NONE ? 0 : w->hour[k].prob;

        px[k] = x0 + ((float)k + 0.5f) * step;
        py[k] = base - (float)p / 100.0f * (base - top);
    }
    for (k = 0; k + 1 < n; k++)
        G24_Line(px[k], py[k], px[k + 1], py[k + 1], 1.5f);
    G24_Fill(TXT2, 150);
    for (k = 0; k < n; k++)                     /* amounts at the peaks */
    {
        int p = w->hour[k].precip, l = k ? w->hour[k - 1].precip : 0, r = k + 1 < n ? w->hour[k + 1].precip : 0;
        float h = (float)(p > scale ? scale : p) / (float)scale * (base - top);

        if (p == NONE || p < 3 || p < l || p <= r)
            continue;
        Lang_Tenths(s, sizeof s, p, false);
        text(x0 + ((float)k + 0.5f) * step, base - h - 5.0f, F24_F11, s, G24_CENTER, TXT);
    }
    hour_labels(w, x0, step, y0 + 126.0f);
}

static void rain_days_card(const WEATHER *w, float W)
{
    float y0 = 326.0f, x0 = 32.0f, cw = (W - 64.0f) / 15.0f, base = y0 + 100.0f, top = y0 + 54.0f;
    char s[16];
    int i, most = 0, scale;

    card(16.0f, y0, W - 32.0f, 138.0f);
    for (i = 0; i < w->days; i++)
        if (w->day[i].precip != NONE && w->day[i].precip > most)
            most = w->day[i].precip;
    scale = nice(most, 50);

    G24_RRect(x0 + 1.0f, y0 + 6.0f, cw - 2.0f, 126.0f, 10.0f);     /* today */
    G24_Fill(TXT, 18);
    G24_Line(x0 + 4.0f, base, W - 36.0f, base, 1.0f);
    G24_Fill(TXT, 50);
    for (i = 0; i < w->days && i < 15; i++)
    {
        const WEATHER_DAY *d = &w->day[i];
        float cx = x0 + ((float)i + 0.5f) * cw, bw = fminf(cw * 0.5f, 18.0f);
        int p = d->precip == NONE ? 0 : d->precip, r = d->rain == NONE ? 0 : d->rain;
        float h = (float)(p > scale ? scale : p) / (float)scale * (base - top);
        float hr = p > 0 ? h * (float)(r > p ? p : r) / (float)p : 0.0f;

        text(cx, y0 + 24.0f, F24_F13B, Lang_DayShort(d->weekday), G24_CENTER, d->weekday >= 5u ? WEEKEND : TXT);
        snprintf(s, sizeof s, "%u", d->day);
        text(cx, y0 + 38.0f, F24_F11, s, G24_CENTER, TXT3);
        if (h >= 1.0f)
        {
            if (h - hr >= 0.5f)                 /* snow, as water, on top */
            {
                G24_RRect(cx - bw * 0.5f, base - h, bw, h - hr + (hr >= 1.0f ? 2.0f : 0.0f), 2.0f);
                G24_Fill(SNOW, 235);
            }
            if (hr >= 1.0f)
            {
                G24_RRect(cx - bw * 0.5f, base - hr, bw, hr, 2.0f);
                G24_FillV(RAIN_TOP, RAIN_BOTTOM, base - h, base, 255);
            }
        }
        if (p >= 1)
        {
            Lang_Tenths(s, sizeof s, p >= 100 ? (p + 5) / 10 * 10 : p, p >= 100);
            text(cx, base - h - 5.0f, F24_F11, s, G24_CENTER, TXT);
        }
        else
            text(cx, base - 5.0f, F24_F11, "\xE2\x80\x93", G24_CENTER, TXT3);
        if (d->prob != NONE)
        {
            snprintf(s, sizeof s, "%d%%", d->prob);
            text(cx, y0 + 116.0f, F24_F11, s, G24_CENTER, d->prob >= 50 ? TXT : TXT3);
        }
        if (d->snow != NONE && d->snow >= 1)
        {
            char v[12];

            Lang_Tenths(v, sizeof v, d->snow, true);
            snprintf(s, sizeof s, "%s cm", v);
            text(cx, y0 + 131.0f, F24_F11, s, G24_CENTER, SNOW);
        }
    }
}

void Page_Precipitation(const void *ctx)
{
    const PAGE_CTX *c = ctx;
    float W = G24_DesignWidth();

    header(c, W, 1, T_PRECIP_TITLE);
    if (!c->wx)
    {
        text(W * 0.5f, 250.0f, F24_F16B, Lang_Text(T_NO_DATA), G24_CENTER, TXT2);
        return;
    }
    summary_card(c, W);
    rain_hours_card(c->wx, W);
    rain_days_card(c->wx, W);
    footer(c, W);
}

/* ------------------------------------------------------------------ clock panels */

/* Rows of the info panel's countdown, redrawn alone every second */
#define NEXT_Y      420
#define NEXT_H      50

void Panel_Rect(PANEL p, bool wide, int *x, int *y, int *w, int *h)
{
    if (p == PANEL_WEATHER)                     /* under the calendar, left of the dial */
    {
        *x = 0;
        *y = wide ? 318 : 330;
        *w = wide ? 183 : 154;
    }
    else                                        /* right of the dial */
    {
        *x = wide ? 458 : 519;
        *y = p == PANEL_NEXT ? NEXT_Y : 0;
        *w = G24_W - *x;
    }
    *h = p == PANEL_NEXT ? NEXT_H : G24_H - *y;
}

void Panel_Weather(const void *ctx)
{
    const PAGE_CTX *c = ctx;
    const WEATHER *w = c->wx;
    int fx, fy, fw, fh;
    float x, x1, y, m;
    char s[64], a[12], b[12];

    G24_ClockBackground();
    Panel_Rect(PANEL_WEATHER, G24_Wide(), &fx, &fy, &fw, &fh);
    m = G24_Wide() ? 28.0f : 8.0f;              /* the calendar's left edge */
    x1 = G24_ToDesign(fx + fw) - 8.0f;
    y = (float)fy;
    if (!w)
    {
        text(m, y + 30.0f, F24_F13, Lang_Text(T_NO_DATA), G24_LEFT, P_GREY);
        if (c->conn.status)
        {
            snprintf(s, sizeof s, "%s", c->conn.status);
            text(m, y + 48.0f, F24_F11, fit(s, F24_F11, x1 - m), G24_LEFT, P_GREY);
        }
        return;
    }

    Icon_Draw(m + 24.0f, y + 32.0f, 50.0f, w->code, w->is_day != 0u, ICON_LIGHT);
    text(m + 54.0f, y + 52.0f, F24_F48, temp(w->temp, a), G24_LEFT, P_TIME);

    snprintf(s, sizeof s, "%s", Lang_Weather(w->code));
    text(m, y + 76.0f, F24_F13, fit(s, F24_F13, x1 - m), G24_LEFT, P_TEXT);
    snprintf(s, sizeof s, "%s %s", Lang_Text(T_FEELS), temp(w->feels, a));
    text(m, y + 93.0f, F24_F11, fit(s, F24_F11, x1 - m), G24_LEFT, P_GREY);
    snprintf(s, sizeof s, "%s %s  \xC2\xB7  %s %s", Lang_Text(T_MAX), temp(w->day[0].tmax, a), Lang_Text(T_MIN),
             temp(w->day[0].tmin, b));
    text(m, y + 109.0f, F24_F11, fit(s, F24_F11, x1 - m), G24_LEFT, P_GREY);

    x = m;
    if (w->wind != NONE && w->wind_dir != NONE)
    {
        Icon_Wind(m + 5.0f, y + 121.0f, 11.0f, w->wind_dir, P_TIME);
        x = m + 14.0f;
    }
    snprintf(s, sizeof s, "%d km/h %s  \xC2\xB7  %d%%", w->wind == NONE ? 0 : (w->wind + 5) / 10,
             Lang_WindDir(w->wind_dir), w->humidity == NONE ? 0 : w->humidity);
    text(x, y + 125.0f, F24_F11, fit(s, F24_F11, x1 - x), G24_LEFT, P_GREY);

    snprintf(s, sizeof s, "%s: %s", Lang_Text(w->day[0].precip >= 1 || w->days < 2 ? T_PRECIP_TODAY : T_TOMORROW),
             mm(w->day[0].precip >= 1 || w->days < 2 ? w->day[0].precip : w->day[1].precip, a, sizeof a));
    if (w->day[0].precip >= 1 || w->days < 2)
        Icon_Drop(m + 4.0f, y + 137.0f, 10.0f, 0x2D8BDF);
    else
        Icon_Drop(m + 4.0f, y + 137.0f, 10.0f, w->day[1].precip >= 1 ? 0x2D8BDFu : P_RULE);
    text(m + 13.0f, y + 141.0f, F24_F11, fit(s, F24_F11, x1 - m - 13.0f), G24_LEFT, P_GREY);
}

static void heading(float x, float y, TEXT t)
{
    text(x, y, F24_F13B, Lang_Text(t), G24_LEFT, P_BLUE);
}

static void rule(float x0, float x1, float y)
{
    G24_Line(x0, y, x1, y, 1.0f);
    G24_Fill(P_RULE, 255);
}

static void signal_bars(float x, float y, int8_t rssi)
{
    int i, n = rssi == 0 ? 0 : rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0;

    for (i = 0; i < 4; i++)
    {
        float h = 4.0f + 3.0f * (float)i;

        G24_RRect(x + 5.0f * (float)i, y - h, 3.5f, h, 1.0f);
        G24_Fill(i < n ? P_BLUE : P_RULE, 255);
    }
}

void Panel_Info(const void *ctx)
{
    const PAGE_CTX *c = ctx;
    const PAGE_CONN *k = &c->conn;
    const GEO *g = c->geo;
    int fx, fy, fw, fh;
    float x0, x1, y, yy;
    char s[64], t[16];

    G24_ClockBackground();
    Panel_Rect(PANEL_INFO, G24_Wide(), &fx, &fy, &fw, &fh);
    x0 = G24_ToDesign(fx) + 6.0f;
    x1 = G24_ToDesign(fx + fw) - 8.0f;

    /* Wi-Fi: lines as far as they are known */
    y = 52.0f;
    heading(x0, y, T_WIFI);
    G24_Circle(x1 - 5.0f, y - 5.0f, 4.5f);
    G24_Fill(k->link == LINK_UP ? P_OK : k->link == LINK_BUSY ? P_BUSY : P_FAIL, 255);
    snprintf(s, sizeof s, "%s", k->ssid ? k->ssid : "");
    text(x0, y + 19.0f, F24_F13, fit(s, F24_F13, x1 - x0), G24_LEFT, P_TEXT);
    yy = y + 37.0f;
    if (k->rssi)
    {
        signal_bars(x0, yy, k->rssi);
        snprintf(s, sizeof s, "%d dBm", k->rssi);
        text(x0 + 24.0f, yy, F24_F11, s, G24_LEFT, P_GREY);
        yy += 16.0f;
    }
    if (k->channel)
    {
        snprintf(s, sizeof s, "%s %u", Lang_Text(T_CHANNEL), k->channel);
        text(x0, yy, F24_F11, s, G24_LEFT, P_GREY);
        yy += 16.0f;
    }
    if (k->ip)
    {
        snprintf(s, sizeof s, "%lu.%lu.%lu.%lu", (unsigned long)(k->ip >> 24), (unsigned long)(k->ip >> 16 & 255u),
                 (unsigned long)(k->ip >> 8 & 255u), (unsigned long)(k->ip & 255u));
        text(x0, yy, F24_F11, s, G24_LEFT, P_GREY);
        yy += 16.0f;
    }
    snprintf(s, sizeof s, "%s", k->status ? k->status : "");
    text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, k->link == LINK_UP ? P_OK : P_TIME);
    rule(x0, x1, y + 98.0f);

    /* internet */
    y = 172.0f;
    heading(x0, y, T_INTERNET);
    text(x0, y + 18.0f, F24_F11, Lang_Text(T_TIME_SYNC), G24_LEFT, P_GREY);
    if (k->ntp_ok)
        Lang_Clock(t, sizeof t, k->ntp_hour, k->ntp_minute, c->hour12);
    text(x1, y + 18.0f, F24_F11, k->ntp_ok ? t : "\xE2\x80\x93", G24_RIGHT, P_TEXT);
    text(x0, y + 34.0f, F24_F11, Lang_Text(T_WEATHER_AT), G24_LEFT, P_GREY);
    if (k->wx_ok)
        Lang_Clock(t, sizeof t, k->wx_hour, k->wx_minute, c->hour12);
    text(x1, y + 34.0f, F24_F11, k->wx_ok ? t : "\xE2\x80\x93", G24_RIGHT, P_TEXT);
    rule(x0, x1, y + 47.0f);

    /* location */
    y = 240.0f;
    heading(x0, y, T_LOCATION);
    if (g && g->valid)
    {
        yy = y + 19.0f;

        if (g->city[0])
        {
            snprintf(s, sizeof s, "%s", g->city);
            text(x0, yy, F24_F13, fit(s, F24_F13, x1 - x0), G24_LEFT, P_TEXT);
            yy += 17.0f;
            if (g->region[0])
            {
                snprintf(s, sizeof s, "%s", g->region);
                text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, P_GREY);
                yy += 15.0f;
            }
            snprintf(s, sizeof s, "%s", country_of(g));
            text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, P_GREY);
            yy += 17.0f;
        }
        Geo_Coords(s, sizeof s, g->lat, g->lon);
        text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, P_TIME);
        yy += 15.0f;
        snprintf(s, sizeof s, "%s", source_of(g));
        text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, P_GREY);
        yy += 21.0f;
        if (c->tz_name && c->tz_name[0])
        {
            int32_t o = c->tz_offset < 0 ? -c->tz_offset : c->tz_offset;

            snprintf(s, sizeof s, "%s", c->tz_name);
            text(x0, yy, F24_F11, fit(s, F24_F11, x1 - x0), G24_LEFT, P_TIME);
            if (o % 3600)
                snprintf(s, sizeof s, "UTC%c%ld:%02ld", c->tz_offset < 0 ? '-' : '+', (long)(o / 3600),
                         (long)(o / 60 % 60));
            else
                snprintf(s, sizeof s, "UTC%c%ld", c->tz_offset < 0 ? '-' : '+', (long)(o / 3600));
            text(x0, yy + 15.0f, F24_F11, s, G24_LEFT, P_GREY);
        }
    }
    else
        text(x0, y + 19.0f, F24_F11, "\xE2\x80\x93", G24_LEFT, P_GREY);

    /* the next forecast: time left and a bar filling up, inside NEXT_Y .. NEXT_Y + NEXT_H */
    rule(x0, x1, NEXT_Y - 32.0f);
    heading(x0, NEXT_Y - 10.0f, T_NEXT_REPORT);
    if (c->next_s >= 0)
    {
        float bar = (x1 - x0) * (c->every_s ? 1.0f - (float)c->next_s / (float)c->every_s : 0.0f);

        snprintf(s, sizeof s, "%d:%02d", c->next_s / 60, c->next_s % 60);
        text(x0 - 1.0f, NEXT_Y + 32.0f, F24_F34, s, G24_LEFT, P_TIME);
        G24_RRect(x0, NEXT_Y + 40.0f, x1 - x0, 4.0f, 2.0f);
        G24_Fill(P_RULE, 255);
        if (bar >= 4.0f)
        {
            G24_RRect(x0, NEXT_Y + 40.0f, fminf(bar, x1 - x0), 4.0f, 2.0f);
            G24_Fill(P_BLUE, 255);
        }
    }
    else
        text(x0, NEXT_Y + 26.0f, F24_F11, "\xE2\x80\x93", G24_LEFT, P_GREY);
}
