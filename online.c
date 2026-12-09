/*******************************************************************************
 * online.c - the Wi-Fi link kept up, and what the clock fetches once it is
 * online (online.h)
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "wifi.h"
#include "online.h"

/* ============================================================================
 * The Wi-Fi link: the stick on the USB port, joining, DHCP
 * ========================================================================== */

static USBH_DEVICE dev;
static RTW_INFO    info;
static CONN_STATE  state = CONN_NO_STICK;
static uint32_t    t_state, t_link, starts;
static const char *net_ssid = "", *net_pass = "", *net_host = "";
static bool        started, lwip_on, busy;

/* The stick from USB enumeration to transmit pipes, as WIFI_TEST's bring-up */
static bool start_stick(void)
{
    if (!USBH_Connect(&dev))
    {
        state = CONN_NO_STICK;
        return false;
    }
    state = CONN_FAILED;
    return RTW_Match(dev.vid, dev.pid) && dev.n_bulk_in && dev.n_bulk_out &&
           RTW_ReadEfuse(&info) && RTW_PowerOn() && RTW_DmaInit(dev.n_bulk_out) &&
           RTW_LoadFirmware(&info, 0) && RTW_RadioInit(&info) &&
           RTW_RxStart(&info, dev.bulk_in[0], dev.bulk_in_mps[0]) &&
           RTW_TxStart(dev.bulk_out, dev.bulk_out_mps, dev.n_bulk_out);
}

void Conn_Init(const char *ssid, const char *pass, const char *hostname)
{
    net_ssid = ssid;
    net_pass = pass;
    net_host = hostname;
    state = CONN_NO_STICK;
    started = false;
    Wpa_SetYield(Delay_Idle);
}

static void lost(CONN_STATE to, uint32_t now)
{
    Sta_Stop();
    if (lwip_on)
        Net_Poll();                             /* the link goes down in lwIP */
    state = to;
    t_state = now - CONN_RETRY_MS + 2000u;      /* again in 2 s */
}

void Conn_Task(void)
{
    uint32_t now = Delay_GetMs();

    if (busy)
        return;
    busy = true;
    switch (state)
    {
    case CONN_NO_STICK:
    case CONN_FAILED:
        if (lwip_on)
            Net_Poll();
        if (started && now - t_state < CONN_RETRY_MS)
            break;
        started = true;
        starts++;
        if (!start_stick())
        {
            t_state = Delay_GetMs();
            break;
        }
        RTW_SetLed(1);
        Sta_Join(&info, net_ssid, net_pass);
        if (!lwip_on)
        {
            Net_Init(info.mac, net_host);
            lwip_on = true;
        }
        state = CONN_JOINING;
        t_state = t_link = Delay_GetMs();
        break;

    default:
        Sta_Poll();
        Net_Poll();
        if (!USBH_IsConnected())
        {
            lost(CONN_NO_STICK, now);
            break;
        }
        if (Sta_State() == STA_UP)
            t_link = now;
        else if (Sta_UsbFailed() || now - t_link >= CONN_RESTART_MS)
        {
            lost(CONN_FAILED, now);
            break;
        }
        state = (Sta_State() != STA_UP) ? CONN_JOINING : (Net_State() != NET_UP) ? CONN_ADDRESS : CONN_ONLINE;
        break;
    }
    busy = false;
}

void Conn_Poll(void)
{
    if (busy || state < CONN_JOINING)
        return;
    busy = true;
    Sta_Poll();
    Net_Poll();
    busy = false;
}

bool Conn_Busy(void)
{
    return busy;
}

CONN_STATE Conn_State(void)
{
    return state;
}

TEXT Conn_Status(void)
{
    const char *s = Sta_Status();

    switch (state)
    {
    case CONN_NO_STICK: return T_C_NO_ADAPTER;
    case CONN_FAILED:   return T_C_RETRY;
    case CONN_ADDRESS:  return T_C_ADDRESS;
    case CONN_ONLINE:   return T_C_ONLINE;
    default:
        break;
    }
    switch (Sta_State())
    {
    case STA_SCAN:  return T_C_SEARCHING;
    case STA_AUTH:
    case STA_ASSOC: return T_C_JOINING;
    case STA_KEYS:  return T_C_KEYS;
    case STA_UP:    return T_C_ADDRESS;
    default:
        if (s && !strncmp(s, "network not found", 17))
            return T_C_NO_NETWORK;
        if (s && (!strncmp(s, "wrong password", 14) || !strncmp(s, "password must", 13)))
            return T_C_BAD_PASSWORD;
        return Sta_Stats()->joins ? T_C_LOST : T_C_RETRY;
    }
}

const char *Conn_Ssid(void)
{
    return net_ssid;
}

int8_t Conn_Rssi(void)
{
    return (state >= CONN_JOINING && Sta_State() == STA_UP) ? Sta_Network()->rssi : 0;
}

uint8_t Conn_Channel(void)
{
    return (state >= CONN_JOINING && Sta_State() == STA_UP) ? Sta_Network()->channel : 0;
}

uint32_t Conn_Address(void)
{
    return (state == CONN_ONLINE) ? Net_Address(0) : 0u;
}

uint32_t Conn_Starts(void)
{
    return starts;
}

/* ============================================================================
 * Location, weather and time zone from the internet
 * ========================================================================== */

typedef enum { ASK_NONE, ASK_WIFI, ASK_GEO, ASK_WEATHER } ASKING;

static char        buf[16384];              /* HTTP answer */
static char        path[640];               /* of the Wi-Fi lookup */
static WEATHER     wx, fresh;
static GEO         geo, found;
static bool        manual, have_wx, geo_due = true, wx_due = true, wifi_asked;
static int16_t     set_lat, set_lon;
static ASKING      asking;
static ONLINE_WIFI wifi;
static uint32_t    t_geo, t_wx, wx_count, t_retry;
static uint32_t    place_gen, asked_gen;    /* a request for an old location is dropped */
static char        error[48], wifi_error[48];

/* Time-zone data waiting for the network time */
static struct
{
    bool     on;
    char     name[40];
    int32_t  offset;
    uint32_t ms;
} tz_wait;

static void tz_offer(const char *name, int32_t offset)
{
    uint32_t utc = Net_Time();

    if (!name[0])
        return;
    if (utc)
        Tz_Set(name, offset, utc);
    else
    {
        tz_wait.on = true;
        snprintf(tz_wait.name, sizeof tz_wait.name, "%s", name);
        tz_wait.offset = offset;
        tz_wait.ms = Delay_GetMs();
    }
}

/* A new round of looking for the location: the Wi-Fi lookup first */
static void geo_again(void)
{
    geo_due = true;
    wifi_asked = false;
}

void Online_SetLocation(bool by_hand, int16_t lat, int16_t lon)
{
    if (by_hand == manual && (!by_hand || (lat == set_lat && lon == set_lon)))
        return;
    manual = by_hand;
    set_lat = lat;
    set_lon = lon;
    place_gen++;
    memset(&geo, 0, sizeof geo);
    if (manual)
    {
        geo.valid = true;
        geo.source = GEO_MANUAL;
        geo.lat = lat;
        geo.lon = lon;
        Geo_Name(&geo);
        wifi = ONLINE_WIFI_NOT_ASKED;
    }
    else
        geo_again();
    wx_due = true;
}

void Online_Refresh(void)
{
    wx_due = true;
}

static void located(const GEO *g, uint32_t now)
{
    geo = *g;
    geo_due = false;
    wx_due = true;
    t_geo = now;
    error[0] = 0;
}

/* No error on a failed Wi-Fi lookup: ip-api.com is asked next */
static void wifi_answer(uint32_t now, bool ok)
{
    int r = ok ? Geo_WifiParse(Http_Body(), &found) : -1;

    wifi_error[0] = 0;
    if (r > 0)
    {
        Geo_Name(&found);
        located(&found, now);
        wifi = ONLINE_WIFI_FOUND;
        return;
    }
    wifi = r == 0 ? ONLINE_WIFI_UNKNOWN : ONLINE_WIFI_NO_ANSWER;
    if (r == 0)
        return;
    if (Http_State() == HTTP_FAIL)
        snprintf(wifi_error, sizeof wifi_error, "%s", Http_Error());
    else if (Http_Status() != 200)
        snprintf(wifi_error, sizeof wifi_error, "server answered %d", Http_Status());
    else
        snprintf(wifi_error, sizeof wifi_error, "%s", found.error);
    if (geo.valid && geo.source == GEO_WIFI)
    {
        geo_due = false;                        /* the networks are the same: keep it */
        t_geo = now;
    }
}

static void answer(uint32_t now)
{
    HTTP_STATE st = Http_State();
    bool ok = st == HTTP_DONE && Http_Status() == 200;

    if (asked_gen != place_gen)                 /* asked before the location changed */
        error[0] = 0;
    else if (asking == ASK_WIFI)
        wifi_answer(now, ok);
    else if (st == HTTP_FAIL)
        snprintf(error, sizeof error, "%s", Http_Error());
    else if (!ok)
        snprintf(error, sizeof error, "server answered %d", Http_Status());
    else if (asking == ASK_GEO)
    {
        if (Geo_Parse(Http_Body(), &found))
        {
            located(&found, now);
            tz_offer(geo.timezone, geo.offset);
        }
        else
            snprintf(error, sizeof error, "ip-api: %s", found.error);
    }
    else
    {
        if (Weather_Parse(Http_Body(), &fresh))
        {
            wx = fresh;
            have_wx = true;
            wx_count++;
            wx_due = false;
            t_wx = now;
            error[0] = 0;
            tz_offer(wx.timezone, wx.utc_offset);
        }
        else
            snprintf(error, sizeof error, "unreadable weather answer");
    }
    if (error[0])
        t_retry = now;
    asking = ASK_NONE;
}

static bool busy;

bool Online_Busy(void)
{
    return busy;
}

static void task(void);

void Online_Task(void)
{
    if (!busy)
    {
        busy = true;
        task();
        busy = false;
    }
}

static void ask(ASKING what, const char *host, const char *p)
{
    if (Http_Get(host, p, buf, sizeof buf))
    {
        asking = what;
        asked_gen = place_gen;
    }
}

static void task(void)
{
    uint32_t now = Delay_GetMs();
    HTTP_STATE st = Http_State();

    if (tz_wait.on && Net_Time())
    {
        tz_wait.on = false;
        Tz_Set(tz_wait.name, tz_wait.offset, Net_Time() - (now - tz_wait.ms) / 1000u);
    }
    if (asking != ASK_NONE)
    {
        if (st == HTTP_DONE || st == HTTP_FAIL)
            answer(now);
        return;
    }
    if (Net_State() != NET_UP || (error[0] && now - t_retry < ONLINE_RETRY_S * 1000u))
        return;

    if (!manual && !geo_due && (!geo.valid || now - t_geo >= ONLINE_GEO_MIN * 60000u))
        geo_again();
    if (!manual && geo_due)
    {
        if (ONLINE_WIFI_GEO && !wifi_asked)
        {
            wifi_asked = true;
            if (Geo_WifiPath(path, sizeof path, Wifi_Get, Wifi_Count()))
            {
                ask(ASK_WIFI, GEO_WIFI_HOST, path);
                return;
            }
            wifi = ONLINE_WIFI_NOT_ASKED;
        }
        ask(ASK_GEO, GEO_HOST, GEO_PATH);
        return;
    }
    if (geo.valid && (wx_due || !have_wx || now - t_wx >= ONLINE_WEATHER_MIN * 60000u))
    {
        wx_due = true;
        ask(ASK_WEATHER, WEATHER_HOST, Weather_Path(geo.lat, geo.lon));
    }
}

const WEATHER *Online_Weather(void)  { return have_wx ? &wx : 0; }
uint32_t Online_WeatherCount(void)   { return wx_count; }
uint32_t Online_WeatherUtc(void)
{
    uint32_t utc = Net_Time();                  /* the answer may have come before the time */

    return (have_wx && utc) ? utc - (Delay_GetMs() - t_wx) / 1000u : 0u;
}
const GEO *Online_Geo(void)          { return &geo; }
ONLINE_WIFI Online_Wifi(void)        { return wifi; }
const char *Online_WifiError(void)   { return wifi_error; }
const char *Online_Error(void)       { return error; }
