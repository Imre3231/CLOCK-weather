/*******************************************************************************
 * online.h - the internet: the Wi-Fi link kept up and what is fetched once
 * online (online.c), HTTP and NTP over lwIP (net.c), weather (weather.c),
 * location and towns (geo.c, places_data.c), time zones (tz.c)
 ******************************************************************************/
#ifndef ONLINE_H
#define ONLINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "clock.h"
#include "wifi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * IP over the Wi-Fi station: lwIP with DHCP and DNS, network time
 * (SNTP) and a small HTTP/1.0 GET client
 *
 * Everything runs from Net_Poll in the main loop (call it with Sta_Poll).
 * ========================================================================== */

#define NET_NTP_SERVER      "pool.ntp.org"
#define NET_HTTP_TIMEOUT_MS 20000u

typedef enum
{
    NET_DOWN,                       /* no Wi-Fi link */
    NET_DHCP,                       /* link up, asking for an address */
    NET_UP                          /* address from DHCP */
} NET_STATE;

typedef enum
{
    HTTP_IDLE,
    HTTP_DNS,                       /* looking up the host */
    HTTP_CONNECT,
    HTTP_WAIT,                      /* request sent, receiving */
    HTTP_DONE,                      /* complete: Http_Status, Http_Body */
    HTTP_FAIL                       /* Http_Error says why */
} HTTP_STATE;

void      Net_Init(const uint8_t mac[6], const char *hostname);
void      Net_Poll(void);
NET_STATE Net_State(void);
uint32_t  Net_Address(uint8_t which);   /* 0: own, 1: gateway, 2: DNS server; a.b.c.d as 0xaabbccdd */
const char *Net_AssertText(void);       /* last lwIP assertion, or 0 */

/* UTC seconds since 1970, counted on from the last SNTP answer; 0 before */
uint32_t  Net_Time(void);               /* UTC seconds since 1970, 0 before the first answer */
uint8_t   Net_UtcMs(uint32_t *utc, uint16_t *ms);  /* the same to the millisecond; 0 before */
uint32_t  Net_TimeCount(void);          /* SNTP answers so far */
uint32_t  Net_SyncTime(void);           /* UTC of the last answer, 0 before the first */

/* Starts GET http://host/path; the response (status line and headers
 * included) goes to buf, zero-terminated. Returns 0 while one is running. */
uint8_t     Http_Get(const char *host, const char *path, char *buf, uint32_t size);
HTTP_STATE  Http_State(void);
int         Http_Status(void);          /* status code of the answer */
const char *Http_Body(void);            /* after the headers */
uint32_t    Http_Length(void);          /* bytes received, headers included */
const char *Http_Error(void);

/* ============================================================================
 * Reading values out of a JSON text (jsmn tokens)
 *
 * Json_Parse tokenizes a text that stays in place; the other functions take
 * token numbers (-1 = missing, which they pass on or answer with a default).
 * The number functions also read a string that holds only a number ("47.31").
 * ========================================================================== */

#define JSON_NONE   (-32768)                /* number missing or null */

int     Json_Parse(const char *text);       /* token count, < 1 if not a JSON object */
int     Json_Member(int obj, const char *key);
int     Json_Size(int arr);                 /* elements of an array, 0 if not one */
void    Json_Elements(int arr, int skip, int *out, int n);  /* out[k] = element skip + k, or -1 */

int16_t Json_Tenths(int t);                 /* -3.25 -> -33; JSON_NONE */
int16_t Json_Hundredths(int t);             /* 47.3166 -> 4732; JSON_NONE */
int16_t Json_Whole(int t);                  /* rounded; JSON_NONE */
int32_t Json_Long(int t);                   /* whole number, 0 if missing */
bool    Json_Text(int t, char *out, size_t size);   /* string, \u escapes to UTF-8 */
bool    Json_Is(int t, const char *s);      /* string equal to s */

/* "2026-12-09" or "2026-12-09T07:16"; minutes after midnight or -1 */
bool    Json_DateTime(int t, uint16_t *year, uint8_t *month, uint8_t *day, int *minutes);

/* ============================================================================
 * Current weather, 48 hours and 15 days from Open-Meteo
 *
 * https://open-meteo.com: free for non-commercial use, no key; the data is
 * CC BY 4.0, so a screen showing it carries the credit (Lang_Text(T_CREDIT)).
 * Times in the answer are the location's local time (timezone=auto).
 * ========================================================================== */

#define WEATHER_HOST        "api.open-meteo.com"
#define WEATHER_DAYS        15
#define WEATHER_HOURS       48
#define WEATHER_NONE        (-32768)        /* a value the answer did not have */

typedef struct
{
    uint8_t  day, hour;             /* local day of the month and hour (the hour's start) */
    uint8_t  code, is_day;          /* WMO weather code; 1 = daylight */
    int16_t  temp;                  /* 0.1 degC */
    int16_t  precip;                /* 0.1 mm in the hour before: rain, showers and snow as water */
    int16_t  snow;                  /* 0.1 cm of snow in the hour before */
    int16_t  prob;                  /* % chance of precipitation */
} WEATHER_HOUR;

typedef struct
{
    uint16_t year;
    uint8_t  month, day;
    uint8_t  weekday;               /* 0 = Monday */
    uint8_t  code;
    int16_t  tmax, tmin;            /* 0.1 degC */
    int16_t  precip;                /* 0.1 mm: rain + showers + snow as water */
    int16_t  rain;                  /* 0.1 mm: rain + showers */
    int16_t  snow;                  /* 0.1 cm */
    int16_t  precip_hours;          /* 0.1 h */
    int16_t  prob;                  /* % */
    int16_t  wind;                  /* 0.1 km/h, the day's maximum */
    int16_t  wind_dir;              /* degrees, where the wind comes from */
    int16_t  sunrise, sunset;       /* minutes after local midnight */
} WEATHER_DAY;

typedef struct
{
    struct
    {
        uint16_t year;
        uint8_t  month, day, hour, minute;
    } at;                           /* local time of the current values */
    int32_t  utc_offset;            /* seconds: the location's time zone now */
    char     timezone[40];          /* "Europe/Budapest" */
    int16_t  temp, feels;           /* 0.1 degC */
    int16_t  humidity, cloud;       /* % */
    int16_t  pressure;              /* 0.1 hPa, sea level */
    uint8_t  code, is_day;
    int16_t  precip;                /* 0.1 mm */
    int16_t  wind, gust;            /* 0.1 km/h */
    int16_t  wind_dir;              /* degrees */
    uint8_t  hours, days;           /* entries filled */
    WEATHER_HOUR hour[WEATHER_HOURS];   /* from the current hour */
    WEATHER_DAY  day[WEATHER_DAYS];     /* from today */
} WEATHER;

/* Request path for a location in 0.01 degrees (north and east positive) */
const char *Weather_Path(int16_t lat, int16_t lon);

/* Fills w from the JSON answer; 1 if the current values and at least one
 * day were there */
uint8_t Weather_Parse(const char *json, WEATHER *w);

/* 0 = Monday, for 2000..2099 and beyond */
uint8_t Weather_Weekday(uint16_t year, uint8_t month, uint8_t day);

/* ============================================================================
 * The nearest town to a point, and country names, without the
 * internet (places_data.c: GeoNames towns of 5000 people or more, and smaller
 * ones where nothing bigger is within 30 km; tools/make_places.py)
 * ========================================================================== */

#define PLACE_NAME_MAX  48              /* bytes with the terminating zero */
#define PLACE_NEAR_KM   30u             /* a town farther than this does not name a point */

typedef struct
{
    char     name[PLACE_NAME_MAX];      /* UTF-8, in the clock's fonts */
    char     cc[3];                     /* country, ISO 3166: "HU" */
    uint16_t km;                        /* from the point */
} PLACE;

/* The town nearest to lat, lon (0.01 degrees); false if the table is empty */
bool        Place_Nearest(int16_t lat, int16_t lon, PLACE *p);

/* Name of a country by its ISO 3166 code, in English or Hungarian; 0 if not known */
const char *Place_Country(const char *cc, bool hu);

/* ============================================================================
 * Where the clock is: from the Wi-Fi networks around it, from its
 * public IP address, or set by hand
 *
 * Wi-Fi: the BSSIDs and signal levels of the networks heard (not their
 * names) go to api.mylnikov.org, an open Wi-Fi database, free and without a
 * key over HTTP. It knows many access points, not all.
 * IP: ip-api.com (free for non-commercial use, HTTP only, 45 requests a
 * minute). Its city can be the internet provider's rather than the house.
 * A place found from Wi-Fi or set by hand is named after the nearest town
 * (nearest town, below).
 * ========================================================================== */

#define GEO_HOST        "ip-api.com"
#define GEO_PATH        "/json/?fields=status,message,country,countryCode,regionName,city,lat,lon,timezone,offset"
#define GEO_WIFI_HOST   "api.mylnikov.org"
#define GEO_WIFI_MAX    12u             /* access points sent, the strongest */

typedef enum { GEO_IP, GEO_WIFI, GEO_MANUAL } GEO_SOURCE;

typedef struct
{
    bool     valid;
    uint8_t  source;                    /* GEO_SOURCE */
    int16_t  lat, lon;                  /* 0.01 degrees, north and east positive */
    uint16_t near_km;                   /* Wi-Fi, by hand: distance of the town named */
    char     city[48];                  /* "" if no town is near */
    char     region[48];                /* ip-api.com only */
    char     country[40];               /* English */
    char     country_code[4];
    char     timezone[40];              /* ip-api.com only: "Europe/Budapest" */
    int32_t  offset;                    /* ip-api.com only: seconds east of UTC, now */
    char     error[40];                 /* why the lookup failed */
} GEO;

/* ip-api.com's answer; true if it holds a location */
bool    Geo_Parse(const char *json, GEO *g);

/* Path of the Wi-Fi lookup with the networks get(0) .. get(count - 1),
 * strongest first. Left out: networks that ask not to be mapped (SSID ending
 * in "_nomap" or "_optout") and random (locally administered) BSSIDs.
 * Returns the number of networks in it, 0 if none or if size is too small. */
uint8_t Geo_WifiPath(char *path, size_t size, const WIFI_NET *(*get)(uint8_t i), uint8_t count);

/* api.mylnikov.org's answer: 1 found (g holds it), 0 the networks are not
 * known, -1 not such an answer (g->error says why) */
int     Geo_WifiParse(const char *json, GEO *g);

/* city, country and near_km from the nearest town, none if it is farther than PLACE_NEAR_KM */
void    Geo_Name(GEO *g);

/* "47.32° N, 21.12° E" */
void    Geo_Coords(char *s, unsigned size, int16_t lat, int16_t lon);

/* ============================================================================
 * Local time of the clock's location
 *
 * The APIs give the time zone's name and its offset now. Zones with the EU
 * or the US/Canada summer-time rule change at the right second by
 * themselves; for any other zone the offset is the one last reported (the
 * weather is fetched every 15 minutes, so a change is picked up by then).
 * ========================================================================== */

typedef enum { TZ_NONE, TZ_EU, TZ_US } TZ_RULE;

/* name: IANA zone, offset_now: seconds east of UTC at utc_now */
void        Tz_Set(const char *name, int32_t offset_now, uint32_t utc_now);
bool        Tz_Valid(void);
const char *Tz_Name(void);
TZ_RULE     Tz_Rule(void);
int32_t     Tz_Offset(uint32_t utc);       /* at that moment */

/* UTC seconds since 1970 to the date and time 'offset' seconds east; weekday 0 = Sunday */
void     Tz_Civil(uint32_t utc, int32_t offset, CLK_DATETIME *t, uint8_t *weekday);

/* Date and time (2000..2099) to seconds since 1970, as if it were UTC */
uint32_t Tz_Seconds(const CLK_DATETIME *t);

/* ============================================================================
 * The Wi-Fi link: the stick on the USB port, joining, DHCP
 *
 * Starts the stick, joins the network and keeps lwIP running. When the stick
 * is missing or fails, it tries again every CONN_RETRY_MS; when the network
 * stays lost for CONN_RESTART_MS (or the USB link fails), the stick is
 * started again from scratch.
 * ========================================================================== */

#define CONN_RETRY_MS       10000u      /* no stick, or it did not start */
#define CONN_RESTART_MS     180000u     /* no link this long: start the stick again */

typedef enum
{
    CONN_NO_STICK,                      /* nothing on the USB port */
    CONN_FAILED,                        /* the stick did not start */
    CONN_JOINING,                       /* looking for the network, joining, keys */
    CONN_ADDRESS,                       /* DHCP */
    CONN_ONLINE
} CONN_STATE;

void        Conn_Init(const char *ssid, const char *pass, const char *hostname);

/* One step. Starting the stick takes a few seconds in one call (Delay_ms's
 * idle function runs meanwhile); otherwise it returns at once. */
void        Conn_Task(void);

/* Radio and lwIP only, never blocks: e.g. between the bands of a picture */
void        Conn_Poll(void);

/* Inside Conn_Task or Conn_Poll (reached through Delay_ms's idle function):
 * the USB link and lwIP must not be used now */
bool        Conn_Busy(void);

CONN_STATE  Conn_State(void);
TEXT        Conn_Status(void);          /* what it is doing, as a text of lang.c */
const char *Conn_Ssid(void);
int8_t      Conn_Rssi(void);            /* dBm of the network's beacons, 0 if not joined */
uint8_t     Conn_Channel(void);         /* 0 if not joined */
uint32_t    Conn_Address(void);         /* own IP address, 0 if none */
uint32_t    Conn_Starts(void);          /* times the stick was started */

/* ============================================================================
 * What the clock fetches once it is online: where it is (unless
 * set by hand), the weather (Open-Meteo) and so the time zone
 *
 * Where: the Wi-Fi lookup with the networks heard at the last scan; if it
 * does not know them, ip-api.com. A Wi-Fi location is kept while the lookup
 * gets no answer. One HTTP request at a time. The weather comes every
 * ONLINE_WEATHER_MIN minutes, the location every ONLINE_GEO_MIN; after a
 * failure a request is repeated in ONLINE_RETRY_S seconds.
 * ========================================================================== */

#define ONLINE_WEATHER_MIN  15u         /* Open-Meteo allows 10 000 calls a day */
#ifndef ONLINE_GEO_MIN
#define ONLINE_GEO_MIN      360u        /* the location again after 6 hours */
#endif
#define ONLINE_RETRY_S      60u
#ifndef ONLINE_WIFI_GEO
#define ONLINE_WIFI_GEO     1           /* 0: never send the networks heard, ip-api.com only */
#endif

typedef enum
{
    ONLINE_WIFI_NOT_ASKED,              /* by hand, offline, or no network to send */
    ONLINE_WIFI_FOUND,
    ONLINE_WIFI_UNKNOWN,                /* the networks are not in the database */
    ONLINE_WIFI_NO_ANSWER               /* no or no usable answer from the server */
} ONLINE_WIFI;

/* The location to use: by hand (coordinates in 0.01 degrees), or found automatically */
void           Online_SetLocation(bool manual, int16_t lat, int16_t lon);

void           Online_Task(void);       /* call often; asks while the network is up */
bool           Online_Busy(void);       /* inside Online_Task: lwIP must not be entered */
void           Online_Refresh(void);    /* the weather again now */

const WEATHER *Online_Weather(void);    /* NULL until the first answer */
uint32_t       Online_WeatherCount(void);   /* good answers so far: changes with each */
uint32_t       Online_WeatherUtc(void); /* when the last one came (UTC), 0 if not known */
const GEO     *Online_Geo(void);        /* the location in use; valid = false if none yet */
ONLINE_WIFI    Online_Wifi(void);       /* how the last Wi-Fi lookup went */
const char    *Online_WifiError(void);  /* why it got no answer: "server answered 301" */
const char    *Online_Error(void);      /* why the last request failed, "" if it did not */

/* ============================================================================
 * The tables of places_data.c (tools/make_places.py), read by geo.c
 * ========================================================================== */

#define PLACE_BLOCK     64              /* place_name_block: every 64th name */

typedef struct
{
    char        cc[3];                  /* ISO 3166 code, "HU" */
    uint32_t    first, count;           /* its places in place_pos */
    const char *en, *hu;                /* names, UTF-8 */
} PLACE_COUNTRY;

extern const uint32_t      place_count;
extern const int16_t       place_pos[][2];          /* latitude, longitude, 0.01 degrees */
extern const uint8_t       place_names[];           /* Huffman coded, bits high first */
extern const uint32_t      place_name_block[];      /* bit position of name n * PLACE_BLOCK */
extern const uint8_t       place_code_max;          /* longest code, bits */
extern const uint16_t      place_code_count[];      /* codes of each length 0..place_code_max */
extern const uint16_t      place_code_symbol[];     /* in code order; 0 ends a name */
extern const PLACE_COUNTRY place_countries[];       /* by code */
extern const uint16_t      place_country_count;

#ifdef __cplusplus
}
#endif

#endif /* ONLINE_H */
