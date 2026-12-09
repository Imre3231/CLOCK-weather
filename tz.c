/*******************************************************************************
 * tz.c - local time of the clock's location
 ******************************************************************************/
#include <string.h>
#include "online.h"

static char    zone[40];
static int32_t std_offset, now_offset;
static TZ_RULE rule;
static bool    valid;

/* Zones that follow the EU rule outside "Europe/", and "Europe/" zones without summer time */
static const char *const eu_extra[] =
{
    "Atlantic/Canary", "Atlantic/Madeira", "Atlantic/Faroe", "Atlantic/Azores", "Asia/Nicosia",
    "Asia/Famagusta", "Arctic/Longyearbyen", 0
};
static const char *const eu_without[] =
{
    "Europe/Moscow", "Europe/Minsk", "Europe/Istanbul", "Europe/Kaliningrad", "Europe/Samara",
    "Europe/Volgograd", "Europe/Kirov", "Europe/Astrakhan", "Europe/Saratov", "Europe/Ulyanovsk",
    "Europe/Simferopol", 0
};
/* US and Canada zones with summer time (prefixes) */
static const char *const us_zones[] =
{
    "America/New_York", "America/Chicago", "America/Denver", "America/Los_Angeles", "America/Anchorage",
    "America/Detroit", "America/Indiana/", "America/Kentucky/", "America/North_Dakota/", "America/Boise",
    "America/Juneau", "America/Sitka", "America/Nome", "America/Yakutat", "America/Metlakatla",
    "America/Menominee", "America/Adak", "America/Toronto", "America/Vancouver", "America/Edmonton",
    "America/Winnipeg", "America/Halifax", "America/St_Johns", "America/Moncton", "America/Glace_Bay",
    "America/Goose_Bay", "America/Iqaluit", "America/Rankin_Inlet", "America/Resolute",
    "America/Cambridge_Bay", "America/Inuvik", "America/Nassau", "America/Port-au-Prince",
    "America/Grand_Turk", "America/Tijuana", "America/Matamoros", "America/Ojinaga",
    "America/Ciudad_Juarez", "America/Miquelon", "America/Thule", "Atlantic/Bermuda", "US/", "Canada/", 0
};

static bool listed(const char *name, const char *const *list)
{
    for (; *list; list++)
        if (!strncmp(name, *list, strlen(*list)))
            return true;
    return false;
}

/* ------------------------------------------------------------------ dates */

static int32_t days_from_civil(int y, unsigned m, unsigned d)
{
    int era;
    unsigned yoe, doy, doe;

    y -= m <= 2u;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153u * (m > 2u ? m - 3u : m + 9u) + 2u) / 5u + d - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

static uint32_t utc_of(int y, unsigned m, unsigned d, unsigned hour)
{
    return (uint32_t)days_from_civil(y, m, d) * 86400u + hour * 3600u;
}

/* Day of the month of the n-th Sunday (n = 0: the last one) */
static unsigned sunday(int y, unsigned m, unsigned n)
{
    static const uint8_t mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    unsigned last = mdays[m - 1u] + (m == 2u && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    unsigned wd1 = (unsigned)((days_from_civil(y, m, 1) + 4) % 7);      /* 0 = Sunday */
    unsigned first = 1u + (7u - wd1) % 7u;

    if (n)
        return first + 7u * (n - 1u);
    return first + 7u * ((last - first) / 7u);
}

void Tz_Civil(uint32_t utc, int32_t offset, CLK_DATETIME *t, uint8_t *weekday)
{
    int64_t s = (int64_t)utc + offset;
    int32_t z = (int32_t)(s / 86400);
    uint32_t sec = (uint32_t)(s % 86400);
    int era, y;
    unsigned doe, yoe, doy, mp, d, m;

    if (weekday)
        *weekday = (uint8_t)((z + 4) % 7);
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned)(z - era * 146097);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp = (5u * doy + 2u) / 153u;
    d = doy - (153u * mp + 2u) / 5u + 1u;
    m = mp < 10u ? mp + 3u : mp - 9u;
    y = (int)yoe + era * 400 + (m <= 2u);
    t->year = (uint8_t)(y % 100);
    t->month = (uint8_t)m;
    t->day = (uint8_t)d;
    t->hour = (uint8_t)(sec / 3600u);
    t->minute = (uint8_t)(sec / 60u % 60u);
    t->second = (uint8_t)(sec % 60u);
}

uint32_t Tz_Seconds(const CLK_DATETIME *t)
{
    return utc_of(2000 + t->year, t->month, t->day, t->hour) + t->minute * 60u + t->second;
}

/* ------------------------------------------------------------------ rules */

static bool summer(TZ_RULE r, uint32_t utc, int32_t std)
{
    CLK_DATETIME t;
    int y;

    Tz_Civil(utc, 0, &t, 0);
    y = 2000 + t.year;
    if (r == TZ_EU)
        return utc >= utc_of(y, 3, sunday(y, 3, 0), 1) && utc < utc_of(y, 10, sunday(y, 10, 0), 1);
    if (r == TZ_US)                             /* 02:00 local: standard time in March, summer time in November */
        return (int64_t)utc >= (int64_t)utc_of(y, 3, sunday(y, 3, 2), 2) - std &&
               (int64_t)utc < (int64_t)utc_of(y, 11, sunday(y, 11, 1), 2) - std - 3600;
    return false;
}

void Tz_Set(const char *name, int32_t offset_now, uint32_t utc_now)
{
    strncpy(zone, name ? name : "", sizeof zone - 1u);
    zone[sizeof zone - 1u] = 0;
    now_offset = offset_now;
    rule = TZ_NONE;
    if ((!strncmp(zone, "Europe/", 7) && !listed(zone, eu_without)) || listed(zone, eu_extra))
        rule = TZ_EU;
    else if (listed(zone, us_zones))
        rule = TZ_US;

    /* standard offset: the one that makes the rule agree with the offset reported now */
    std_offset = offset_now;
    if (rule != TZ_NONE)
    {
        if (summer(rule, utc_now, offset_now - 3600))
            std_offset = offset_now - 3600;
        else if (summer(rule, utc_now, offset_now))
            rule = TZ_NONE;                     /* the zone does not keep the rule */
    }
    valid = true;
}

bool Tz_Valid(void)         { return valid; }
const char *Tz_Name(void)   { return zone; }
TZ_RULE Tz_Rule(void)       { return rule; }

int32_t Tz_Offset(uint32_t utc)
{
    if (rule == TZ_NONE)
        return now_offset;
    return std_offset + (summer(rule, utc, std_offset) ? 3600 : 0);
}
