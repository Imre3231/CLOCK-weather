/*******************************************************************************
 * geo.c - where the clock is (online.h): the Wi-Fi lookup's and ip-api.com's
 * requests and answers, the nearest town (tables in places_data.c)
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "online.h"

/* ============================================================================
 * Answers of ip-api.com and of the Wi-Fi lookup, names of places
 *
 * Wi-Fi lookup (api.mylnikov.org, open data):
 *   GET /geolocation/wifi?v=1.1&data=open&search=BASE64
 *   BASE64 of "bssid,dBm;bssid,dBm;..." e.g. "28:28:5d:d6:39:8a,-76;90:94:e4:ac:12:26,-80"
 *   {"result":200,"data":{"lat":47.31,"lon":21.11,"range":140}}, "result":404 if unknown.
 *   Its documentation writes latitude as "lan" and numbers as strings: both are read.
 * ========================================================================== */

bool Geo_Parse(const char *json, GEO *g)
{
    int16_t lat, lon;

    memset(g, 0, sizeof *g);
    g->source = GEO_IP;
    if (Json_Parse(json) < 1)
    {
        snprintf(g->error, sizeof g->error, "unreadable answer");
        return false;
    }
    if (!Json_Is(Json_Member(0, "status"), "success"))
    {
        if (!Json_Text(Json_Member(0, "message"), g->error, sizeof g->error) || !g->error[0])
            snprintf(g->error, sizeof g->error, "lookup failed");
        return false;
    }
    lat = Json_Hundredths(Json_Member(0, "lat"));
    lon = Json_Hundredths(Json_Member(0, "lon"));
    if (lat == JSON_NONE || lon == JSON_NONE || lat < -9000 || lat > 9000 || lon < -18000 || lon > 18000)
    {
        snprintf(g->error, sizeof g->error, "no coordinates");
        return false;
    }
    g->lat = lat;
    g->lon = lon;
    Json_Text(Json_Member(0, "city"), g->city, sizeof g->city);
    Json_Text(Json_Member(0, "regionName"), g->region, sizeof g->region);
    Json_Text(Json_Member(0, "country"), g->country, sizeof g->country);
    Json_Text(Json_Member(0, "countryCode"), g->country_code, sizeof g->country_code);
    Json_Text(Json_Member(0, "timezone"), g->timezone, sizeof g->timezone);
    g->offset = Json_Long(Json_Member(0, "offset"));
    g->valid = true;
    return true;
}

/* ------------------------------------------------------------------ Wi-Fi lookup */

static bool ends_with(const WIFI_NET *w, const char *tail)
{
    size_t n = strlen(tail), i;

    if (w->ssid_len < n)
        return false;
    for (i = 0; i < n; i++)
    {
        char c = (char)w->ssid[w->ssid_len - n + i];

        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != tail[i])
            return false;
    }
    return true;
}

/* A fixed, unicast BSSID whose owner did not opt out of mapping */
static bool mappable(const WIFI_NET *w)
{
    const uint8_t *b = w->bssid;

    return !(b[0] & 0x03u) && (b[0] | b[1] | b[2] | b[3] | b[4] | b[5]) &&
           !ends_with(w, "_nomap") && !ends_with(w, "_optout");
}

/* Appends c to path, escaped for a URL query */
static bool put_url(char *path, size_t size, size_t *k, char c)
{
    const char *e = (c == '+') ? "%2B" : (c == '/') ? "%2F" : (c == '=') ? "%3D" : 0;
    size_t      n = e ? 3u : 1u;

    if (*k + n >= size)
        return false;
    if (e)
        memcpy(path + *k, e, 3);
    else
        path[*k] = c;
    *k += n;
    path[*k] = 0;
    return true;
}

/* Appends s[0..n) as Base64 */
static bool put_base64(char *path, size_t size, size_t *k, const char *s, size_t n)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i, j, left;

    for (i = 0; i < n; i += 3)
    {
        uint32_t v = (uint32_t)(uint8_t)s[i] << 16;

        left = n - i;
        if (left > 1u)
            v |= (uint32_t)(uint8_t)s[i + 1] << 8;
        if (left > 2u)
            v |= (uint8_t)s[i + 2];
        for (j = 0; j < 4u; j++)
            if (!put_url(path, size, k, j <= left ? b64[v >> (18u - 6u * j) & 63u] : '='))
                return false;
    }
    return true;
}

uint8_t Geo_WifiPath(char *path, size_t size, const WIFI_NET *(*get)(uint8_t i), uint8_t count)
{
    static const char head[] = "/geolocation/wifi?v=1.1&data=open&search=";
    char     list[GEO_WIFI_MAX * 24u];
    size_t   end[GEO_WIFI_MAX], n = 0, k;
    uint8_t  i, used = 0;

    for (i = 0; i < count && used < GEO_WIFI_MAX; i++)
    {
        const WIFI_NET *w = get(i);
        const uint8_t  *b;

        if (!w || !mappable(w))
            continue;
        b = w->bssid;
        n += (size_t)snprintf(list + n, sizeof list - n, "%s%02x:%02x:%02x:%02x:%02x:%02x,%d", used ? ";" : "",
                              b[0], b[1], b[2], b[3], b[4], b[5], w->rssi);
        end[used++] = n;
    }
    for (; used > 0u; used--)                   /* as many of the strongest as fit */
    {
        if (size < sizeof head)
            break;
        memcpy(path, head, sizeof head);
        k = sizeof head - 1u;
        if (put_base64(path, size, &k, list, end[used - 1u]))
            return used;
    }
    if (size)
        path[0] = 0;
    return 0;
}

int Geo_WifiParse(const char *json, GEO *g)
{
    int     d;
    int32_t result;
    int16_t lat, lon;

    memset(g, 0, sizeof *g);
    g->source = GEO_WIFI;
    if (Json_Parse(json) < 1 || Json_Member(0, "result") < 0)
    {
        snprintf(g->error, sizeof g->error, "unreadable answer");
        return -1;
    }
    result = Json_Long(Json_Member(0, "result"));
    if (result == 404)
    {
        snprintf(g->error, sizeof g->error, "networks not known");
        return 0;
    }
    if (result != 200)
    {
        snprintf(g->error, sizeof g->error, "result %ld", (long)result);
        return -1;
    }
    d = Json_Member(0, "data");
    lat = Json_Hundredths(Json_Member(d, "lat"));
    if (lat == JSON_NONE)
        lat = Json_Hundredths(Json_Member(d, "lan"));
    lon = Json_Hundredths(Json_Member(d, "lon"));
    if (lat == JSON_NONE || lon == JSON_NONE || lat < -9000 || lat > 9000 || lon < -18000 || lon > 18000 ||
        (lat == 0 && lon == 0))
    {
        snprintf(g->error, sizeof g->error, "no coordinates");
        return -1;
    }
    g->lat = lat;
    g->lon = lon;
    g->valid = true;
    return 1;
}

/* ------------------------------------------------------------------ names */

void Geo_Name(GEO *g)
{
    PLACE       p;
    const char *country;

    g->city[0] = g->region[0] = g->country[0] = g->country_code[0] = 0;
    g->near_km = 0;
    if (!Place_Nearest(g->lat, g->lon, &p) || p.km > PLACE_NEAR_KM)
        return;
    snprintf(g->city, sizeof g->city, "%s", p.name);
    snprintf(g->country_code, sizeof g->country_code, "%s", p.cc);
    country = Place_Country(p.cc, false);
    snprintf(g->country, sizeof g->country, "%s", country ? country : "");
    g->near_km = p.km;
}

void Geo_Coords(char *s, unsigned size, int16_t lat, int16_t lon)
{
    int a = lat < 0 ? -lat : lat, b = lon < 0 ? -lon : lon;

    snprintf(s, size, "%d.%02d\xC2\xB0 %c, %d.%02d\xC2\xB0 %c", a / 100, a % 100, lat < 0 ? 'S' : 'N',
             b / 100, b % 100, lon < 0 ? 'W' : 'E');
}

/* ============================================================================
 * The nearest town to a point (tables in places_data.c)
 *
 * Distances on a flat map around the point: one hundredth of a degree is
 * 1.112 km north-south and cos(latitude) times that east-west. One pass over
 * all positions; only the name of the town found is decoded.
 * ========================================================================== */

/* cos(0..90 degrees) * 32768 */
static const uint16_t cos_q15[91] =
{
    32768, 32763, 32748, 32723, 32688, 32643, 32588, 32524, 32449, 32365,
    32270, 32166, 32052, 31928, 31795, 31651, 31499, 31336, 31164, 30983,
    30792, 30592, 30382, 30163, 29935, 29698, 29452, 29197, 28932, 28660,
    28378, 28088, 27789, 27482, 27166, 26842, 26510, 26170, 25822, 25466,
    25102, 24730, 24351, 23965, 23571, 23170, 22763, 22348, 21926, 21498,
    21063, 20622, 20174, 19720, 19261, 18795, 18324, 17847, 17364, 16877,
    16384, 15886, 15384, 14876, 14365, 13848, 13328, 12803, 12275, 11743,
    11207, 10668, 10126, 9580, 9032, 8481, 7927, 7371, 6813, 6252,
    5690, 5126, 4560, 3993, 3425, 2856, 2286, 1715, 1144, 572,
    0
};

static int32_t cos_at(int16_t lat)
{
    int32_t a = lat < 0 ? -lat : lat, i = a / 100, f = a % 100;

    if (i >= 90)
        return 0;
    return cos_q15[i] - ((int32_t)(cos_q15[i] - cos_q15[i + 1]) * f + 50) / 100;
}

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;

    while (b > v)
        b >>= 2;
    while (b)
    {
        if (v >= r + b)
        {
            v -= r + b;
            r = (r >> 1) + b;
        }
        else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* Next symbol of the name bits at *pos (canonical Huffman code); 0 ends a name */
static uint16_t symbol(uint32_t *pos)
{
    int32_t code = 0, first = 0, index = 0, len;

    for (len = 1; len <= place_code_max; len++)
    {
        code |= (place_names[*pos >> 3] >> (7u - (*pos & 7u))) & 1;
        (*pos)++;
        if (code - first < place_code_count[len])
            return place_code_symbol[index + code - first];
        index += place_code_count[len];
        first = (first + place_code_count[len]) << 1;
        code <<= 1;
    }
    return 0;
}

static void name_of(uint32_t i, char *out, size_t size)
{
    uint32_t pos = place_name_block[i / PLACE_BLOCK], k, n;
    size_t   len = 0;
    uint16_t c;

    for (k = i % PLACE_BLOCK; k > 0u; k--)          /* the names before it in its block */
        for (n = 0; n < PLACE_NAME_MAX && symbol(&pos) != 0u; n++)
        {
        }
    for (n = 0; n < PLACE_NAME_MAX && (c = symbol(&pos)) != 0u; n++)
    {
        if (c < 0x80u && len + 1u < size)
            out[len++] = (char)c;
        else if (c < 0x800u && len + 2u < size)
        {
            out[len++] = (char)(0xC0u | c >> 6);
            out[len++] = (char)(0x80u | (c & 0x3Fu));
        }
        else if (c >= 0x800u && len + 3u < size)
        {
            out[len++] = (char)(0xE0u | c >> 12);
            out[len++] = (char)(0x80u | (c >> 6 & 0x3Fu));
            out[len++] = (char)(0x80u | (c & 0x3Fu));
        }
    }
    out[len] = 0;
}

bool Place_Nearest(int16_t lat, int16_t lon, PLACE *p)
{
    int32_t  c = cos_at(lat);
    uint32_t i, best = 0, best_d = UINT32_MAX;
    uint16_t k;

    memset(p, 0, sizeof *p);
    if (place_count == 0u)
        return false;
    for (i = 0; i < place_count; i++)
    {
        int32_t  dy = place_pos[i][0] - lat;
        int32_t  dx = place_pos[i][1] - lon;
        uint32_t d;

        if (dx > 18000)
            dx -= 36000;
        else if (dx < -18000)
            dx += 36000;
        dx = dx * c / 32768;
        d = (uint32_t)(dx * dx + dy * dy);
        if (d < best_d)
        {
            best_d = d;
            best = i;
        }
    }
    name_of(best, p->name, sizeof p->name);
    p->km = (uint16_t)((isqrt(best_d) * 1112u + 500u) / 1000u);
    for (k = 0; k < place_country_count; k++)
        if (best >= place_countries[k].first && best - place_countries[k].first < place_countries[k].count)
        {
            memcpy(p->cc, place_countries[k].cc, 3);
            break;
        }
    return true;
}

const char *Place_Country(const char *cc, bool hu)
{
    uint16_t k;

    if (!cc || !cc[0])
        return 0;
    for (k = 0; k < place_country_count; k++)
        if (!strcmp(place_countries[k].cc, cc))
            return hu ? place_countries[k].hu : place_countries[k].en;
    return 0;
}
