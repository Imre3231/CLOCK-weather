/*******************************************************************************
 * weather.c - values out of a JSON text (jsmn), and Open-Meteo's request and
 * answer (online.h)
 ******************************************************************************/
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "online.h"

/* ============================================================================
 * Reading values out of a JSON text (jsmn tokens, MIT licence)
 * ========================================================================== */

#define JSMN_STATIC
#include "jsmn.h"

#define MAX_TOKENS  1024

static jsmntok_t   tok[MAX_TOKENS];
static int         ntok;
static const char *js;

int Json_Parse(const char *text)
{
    jsmn_parser p;

    js = text;
    jsmn_init(&p);
    ntok = jsmn_parse(&p, text, strlen(text), tok, MAX_TOKENS);
    if (ntok < 1 || tok[0].type != JSMN_OBJECT)
        ntok = 0;
    return ntok;
}

/* First token after token i and everything inside it */
static int after(int i)
{
    int j = i + 1;

    while (j < ntok && tok[j].start < tok[i].end)
        j++;
    return j;
}

int Json_Member(int o, const char *key)
{
    int i, n = (int)strlen(key);

    if (o < 0 || o >= ntok || tok[o].type != JSMN_OBJECT)
        return -1;
    for (i = o + 1; i + 1 < ntok && tok[i].start < tok[o].end; i = after(i + 1))
        if (tok[i].type == JSMN_STRING && tok[i].end - tok[i].start == n && !memcmp(js + tok[i].start, key, (size_t)n))
            return i + 1;
    return -1;
}

int Json_Size(int a)
{
    return (a >= 0 && a < ntok && tok[a].type == JSMN_ARRAY) ? tok[a].size : 0;
}

void Json_Elements(int a, int skip, int *out, int n)
{
    int i, k, t = a + 1;

    for (k = 0; k < n; k++)
        out[k] = -1;
    for (i = 0; i < Json_Size(a) && i < skip + n; i++, t = after(t))
        if (i >= skip)
            out[i - skip] = t;
}

/* The text of a number: a primitive, or a string holding nothing but a
 * decimal number ("47.3166"); false if token t is neither */
static bool number(int t, const char **s, int *n)
{
    int i = 0, digits = 0;

    if (t < 0 || t >= ntok || (tok[t].type != JSMN_PRIMITIVE && tok[t].type != JSMN_STRING))
        return false;
    *s = js + tok[t].start;
    *n = tok[t].end - tok[t].start;
    if (tok[t].type == JSMN_PRIMITIVE)
        return true;
    if (i < *n && (*s)[i] == '-')
        i++;
    for (; i < *n && (*s)[i] >= '0' && (*s)[i] <= '9'; i++)
        digits++;
    if (i < *n && (*s)[i] == '.')
        for (i++; i < *n && (*s)[i] >= '0' && (*s)[i] <= '9'; i++)
            digits++;
    return digits > 0 && i == *n;
}

/* Number scaled by 10^dec and rounded; JSON_NONE if missing or null */
static int16_t scaled(int t, int dec)
{
    const char *s;
    int32_t v = 0, sign = 1, unit = dec == 2 ? 1000 : dec == 1 ? 100 : 10;
    int     n, i = 0;

    if (!number(t, &s, &n))
        return JSON_NONE;
    if (i < n && s[i] == '-')
    {
        sign = -1;
        i++;
    }
    if (i >= n || s[i] < '0' || s[i] > '9')
        return JSON_NONE;
    for (; i < n && s[i] >= '0' && s[i] <= '9' && v < 1000000; i++)
        v = v * 10 + (s[i] - '0');
    v *= unit;                                  /* one more digit than wanted */
    if (i < n && s[i] == '.')
        for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++)
            if ((unit /= 10) > 0)
                v += (s[i] - '0') * unit;
    v = (v + 5) / 10 * sign;
    return (int16_t)((v > 32767) ? 32767 : (v < -32767) ? -32767 : v);
}

int16_t Json_Tenths(int t)     { return scaled(t, 1); }
int16_t Json_Hundredths(int t) { return scaled(t, 2); }
int16_t Json_Whole(int t)      { return scaled(t, 0); }

int32_t Json_Long(int t)
{
    const char *s;
    int32_t v = 0;
    int n, i = 0, neg = 0;

    if (!number(t, &s, &n))
        return 0;
    if (n > 0 && s[0] == '-')
        neg = i = 1;
    for (; i < n && s[i] >= '0' && s[i] <= '9' && v < 100000000; i++)
        v = v * 10 + (s[i] - '0');
    return neg ? -v : v;
}

static int hex(char c)
{
    return (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 :
           (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
}

bool Json_Text(int t, char *out, size_t size)
{
    const char *s, *end;
    size_t n = 0;

    if (size)
        out[0] = 0;
    if (t < 0 || t >= ntok || tok[t].type != JSMN_STRING || size == 0u)
        return false;
    s = js + tok[t].start;
    end = js + tok[t].end;
    while (s < end && n + 1u < size)
    {
        unsigned c = (uint8_t)*s++;

        if (c == '\\' && s < end)
        {
            c = (uint8_t)*s++;
            if (c == 'u' && end - s >= 4 && hex(s[0]) >= 0 && hex(s[1]) >= 0 && hex(s[2]) >= 0 && hex(s[3]) >= 0)
            {
                c = (unsigned)(hex(s[0]) << 12 | hex(s[1]) << 8 | hex(s[2]) << 4 | hex(s[3]));
                s += 4;
                if (c >= 0x800u && n + 3u < size)
                {
                    out[n++] = (char)(0xE0u | c >> 12);
                    out[n++] = (char)(0x80u | (c >> 6 & 0x3Fu));
                    out[n++] = (char)(0x80u | (c & 0x3Fu));
                }
                else if (c >= 0x80u && c < 0x800u && n + 2u < size)
                {
                    out[n++] = (char)(0xC0u | c >> 6);
                    out[n++] = (char)(0x80u | (c & 0x3Fu));
                }
                else if (c < 0x80u)
                    out[n++] = (char)c;
                continue;
            }
            c = (c == 'n') ? '\n' : (c == 't') ? '\t' : c;      /* \" \\ \/ stay as they are */
        }
        out[n++] = (char)c;
    }
    out[n] = 0;
    return true;
}

bool Json_Is(int t, const char *s)
{
    int n = (int)strlen(s);

    return t >= 0 && t < ntok && tok[t].type == JSMN_STRING && tok[t].end - tok[t].start == n &&
           !memcmp(js + tok[t].start, s, (size_t)n);
}

static int digits(const char *s, int n)
{
    int v = 0;

    while (n--)
    {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10 + (*s++ - '0');
    }
    return v;
}

bool Json_DateTime(int t, uint16_t *year, uint8_t *month, uint8_t *day, int *minutes)
{
    const char *s;
    int n, y, m, d, hh, mm;

    if (t < 0 || t >= ntok || tok[t].type != JSMN_STRING || (n = tok[t].end - tok[t].start) < 10)
        return false;
    s = js + tok[t].start;
    y = digits(s, 4);
    m = digits(s + 5, 2);
    d = digits(s + 8, 2);
    if (y < 0 || m < 1 || m > 12 || d < 1 || d > 31)
        return false;
    *year = (uint16_t)y;
    *month = (uint8_t)m;
    *day = (uint8_t)d;
    hh = (n >= 16) ? digits(s + 11, 2) : -1;
    mm = (n >= 16) ? digits(s + 14, 2) : -1;
    *minutes = (hh >= 0 && mm >= 0) ? hh * 60 + mm : -1;
    return true;
}

/* ============================================================================
 * Open-Meteo request path and JSON answer to WEATHER
 * ========================================================================== */

typedef char none_matches[(WEATHER_NONE == JSON_NONE) ? 1 : -1];

static char path[640];

/* "47.32" or "-0.05" from 0.01 degrees */
static void coord(char *s, size_t size, int16_t v)
{
    int a = v < 0 ? -v : v;

    snprintf(s, size, "%s%d.%02d", v < 0 ? "-" : "", a / 100, a % 100);
}

const char *Weather_Path(int16_t lat, int16_t lon)
{
    char a[12], b[12];

    coord(a, sizeof a, lat);
    coord(b, sizeof b, lon);
    snprintf(path, sizeof path, "/v1/forecast?latitude=%s&longitude=%s&timezone=auto"
             "&forecast_days=15&forecast_hours=48"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,precipitation,"
             "weather_code,cloud_cover,pressure_msl,wind_speed_10m,wind_direction_10m,wind_gusts_10m"
             "&hourly=temperature_2m,precipitation_probability,precipitation,snowfall,weather_code,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum,rain_sum,"
             "showers_sum,snowfall_sum,precipitation_hours,precipitation_probability_max,"
             "wind_speed_10m_max,wind_direction_10m_dominant,sunrise,sunset", a, b);
    return path;
}

static void current(int cur, WEATHER *w)
{
    int mins;

    if (Json_DateTime(Json_Member(cur, "time"), &w->at.year, &w->at.month, &w->at.day, &mins) && mins >= 0)
    {
        w->at.hour = (uint8_t)(mins / 60);
        w->at.minute = (uint8_t)(mins % 60);
    }
    w->temp = Json_Tenths(Json_Member(cur, "temperature_2m"));
    w->feels = Json_Tenths(Json_Member(cur, "apparent_temperature"));
    w->humidity = Json_Whole(Json_Member(cur, "relative_humidity_2m"));
    w->cloud = Json_Whole(Json_Member(cur, "cloud_cover"));
    w->pressure = Json_Tenths(Json_Member(cur, "pressure_msl"));
    w->code = (uint8_t)Json_Whole(Json_Member(cur, "weather_code"));
    w->is_day = (uint8_t)(Json_Whole(Json_Member(cur, "is_day")) == 1);
    w->precip = Json_Tenths(Json_Member(cur, "precipitation"));
    w->wind = Json_Tenths(Json_Member(cur, "wind_speed_10m"));
    w->gust = Json_Tenths(Json_Member(cur, "wind_gusts_10m"));
    w->wind_dir = Json_Whole(Json_Member(cur, "wind_direction_10m"));
}

/* One array of the object o, from element skip, into the int16 field at byte offset 'field' */
static void field16(int o, const char *key, int skip, void *first, size_t stride, int n,
                    int16_t (*conv)(int))
{
    int e[WEATHER_HOURS > WEATHER_DAYS ? WEATHER_HOURS : WEATHER_DAYS], k;

    Json_Elements(Json_Member(o, key), skip, e, n);
    for (k = 0; k < n; k++)
        *(int16_t *)((uint8_t *)first + (size_t)k * stride) = conv(e[k]);
}

static void hourly(int hr, WEATHER *w)
{
    int t[WEATHER_HOURS], e[WEATHER_HOURS];
    int times = Json_Member(hr, "time"), skip, k, mins, n;
    uint32_t now = (uint32_t)w->at.year * 1000000u + w->at.month * 10000u + w->at.day * 100u + w->at.hour;
    uint16_t y;
    uint8_t m, d;

    /* the answer starts at the current hour; if it starts earlier, skip to it */
    for (skip = 0; skip < Json_Size(times); skip++)
    {
        Json_Elements(times, skip, t, 1);
        if (Json_DateTime(t[0], &y, &m, &d, &mins) &&
            (uint32_t)y * 1000000u + m * 10000u + d * 100u + (uint32_t)mins / 60u >= now)
            break;
    }
    Json_Elements(times, skip, t, WEATHER_HOURS);
    for (n = 0; n < WEATHER_HOURS && Json_DateTime(t[n], &y, &m, &d, &mins) && mins >= 0; n++)
    {
        w->hour[n].day = d;
        w->hour[n].hour = (uint8_t)(mins / 60);
    }
    w->hours = (uint8_t)n;

    field16(hr, "temperature_2m", skip, &w->hour[0].temp, sizeof w->hour[0], n, Json_Tenths);
    field16(hr, "precipitation_probability", skip, &w->hour[0].prob, sizeof w->hour[0], n, Json_Whole);
    field16(hr, "precipitation", skip, &w->hour[0].precip, sizeof w->hour[0], n, Json_Tenths);
    field16(hr, "snowfall", skip, &w->hour[0].snow, sizeof w->hour[0], n, Json_Tenths);
    Json_Elements(Json_Member(hr, "weather_code"), skip, e, n);
    for (k = 0; k < n; k++)
        w->hour[k].code = (uint8_t)Json_Whole(e[k]);
    Json_Elements(Json_Member(hr, "is_day"), skip, e, n);
    for (k = 0; k < n; k++)
        w->hour[k].is_day = (uint8_t)(Json_Whole(e[k]) == 1);
}

static void daily(int dl, WEATHER *w)
{
    int t[WEATHER_DAYS], e[WEATHER_DAYS], k, n, mins;
    WEATHER_DAY *d = w->day;
    int16_t showers[WEATHER_DAYS];
    uint16_t y;
    uint8_t m, dd;

    Json_Elements(Json_Member(dl, "time"), 0, t, WEATHER_DAYS);
    for (n = 0; n < WEATHER_DAYS && Json_DateTime(t[n], &d[n].year, &d[n].month, &d[n].day, &mins); n++)
        d[n].weekday = Weather_Weekday(d[n].year, d[n].month, d[n].day);
    w->days = (uint8_t)n;

    Json_Elements(Json_Member(dl, "weather_code"), 0, e, n);
    for (k = 0; k < n; k++)
        d[k].code = (uint8_t)Json_Whole(e[k]);
    field16(dl, "temperature_2m_max", 0, &d[0].tmax, sizeof d[0], n, Json_Tenths);
    field16(dl, "temperature_2m_min", 0, &d[0].tmin, sizeof d[0], n, Json_Tenths);
    field16(dl, "precipitation_sum", 0, &d[0].precip, sizeof d[0], n, Json_Tenths);
    field16(dl, "rain_sum", 0, &d[0].rain, sizeof d[0], n, Json_Tenths);
    field16(dl, "snowfall_sum", 0, &d[0].snow, sizeof d[0], n, Json_Tenths);
    field16(dl, "precipitation_hours", 0, &d[0].precip_hours, sizeof d[0], n, Json_Tenths);
    field16(dl, "precipitation_probability_max", 0, &d[0].prob, sizeof d[0], n, Json_Whole);
    field16(dl, "wind_speed_10m_max", 0, &d[0].wind, sizeof d[0], n, Json_Tenths);
    field16(dl, "wind_direction_10m_dominant", 0, &d[0].wind_dir, sizeof d[0], n, Json_Whole);
    field16(dl, "showers_sum", 0, &showers[0], sizeof showers[0], n, Json_Tenths);
    for (k = 0; k < n; k++)                     /* rain = rain_sum + showers_sum */
        if (d[k].rain == WEATHER_NONE)
            d[k].rain = showers[k];
        else if (showers[k] != WEATHER_NONE)
            d[k].rain = (int16_t)(d[k].rain + showers[k]);

    Json_Elements(Json_Member(dl, "sunrise"), 0, e, n);
    Json_Elements(Json_Member(dl, "sunset"), 0, t, n);
    for (k = 0; k < n; k++)
    {
        d[k].sunrise = (int16_t)(Json_DateTime(e[k], &y, &m, &dd, &mins) ? mins : WEATHER_NONE);
        d[k].sunset = (int16_t)(Json_DateTime(t[k], &y, &m, &dd, &mins) ? mins : WEATHER_NONE);
    }
}

uint8_t Weather_Parse(const char *json, WEATHER *w)
{
    memset(w, 0, sizeof *w);
    if (Json_Parse(json) < 1)
        return 0;
    w->utc_offset = Json_Long(Json_Member(0, "utc_offset_seconds"));
    Json_Text(Json_Member(0, "timezone"), w->timezone, sizeof w->timezone);
    current(Json_Member(0, "current"), w);
    hourly(Json_Member(0, "hourly"), w);
    daily(Json_Member(0, "daily"), w);
    return w->temp != WEATHER_NONE && w->days > 0u;
}

/* Sakamoto's method, shifted so that Monday is 0 */
uint8_t Weather_Weekday(uint16_t year, uint8_t month, uint8_t day)
{
    static const uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    uint16_t y = (uint16_t)(year - (month < 3u));

    return (uint8_t)((y + y / 4u - y / 100u + y / 400u + t[(month - 1u) % 12u] + day + 6u) % 7u);
}
