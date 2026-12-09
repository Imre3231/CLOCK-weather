/*******************************************************************************
 * lang.c - English and Hungarian texts (UTF-8) and number formats
 ******************************************************************************/
#include <stdio.h>
#include "clock.h"

#define MINUS   "\xE2\x88\x92"              /* U+2212 */

static LANG lang = LANG_EN;

static const char *const text[T_COUNT][LANG_COUNT] =
{
    /* forecast pages */
    [T_CREDIT]        = { "Weather data by Open-Meteo.com", "Időjárási adatok: Open-Meteo.com" },
    [T_UPDATED]       = { "Updated", "Frissítve" },
    [T_NOW]           = { "Now", "Most" },
    [T_FEELS]         = { "Feels like", "Hőérzet" },
    [T_HUMIDITY]      = { "Humidity", "Páratartalom" },
    [T_WIND]          = { "Wind", "Szél" },
    [T_PRESSURE]      = { "Pressure", "Légnyomás" },
    [T_SUNRISE]       = { "Sunrise", "Napkelte" },
    [T_SUNSET]        = { "Sunset", "Napnyugta" },
    [T_MAX]           = { "High", "Max." },
    [T_MIN]           = { "Low", "Min." },
    [T_NEXT48]        = { "Next 48 hours", "A következő 48 óra" },
    [T_DAYS15]        = { "15-day forecast", "15 napos előrejelzés" },
    [T_TODAY]         = { "Today", "Ma" },
    [T_TOMORROW]      = { "Tomorrow", "Holnap" },
    [T_TONIGHT]       = { "Tonight", "Ma éjjel" },
    [T_PRECIP]        = { "Precipitation", "Csapadék" },
    [T_PRECIP_TODAY]  = { "Precipitation today", "Csapadék ma" },
    [T_RAIN]          = { "Rain", "Eső" },
    [T_SNOW]          = { "Snow", "Hó" },
    [T_CHANCE]        = { "Chance", "Esély" },
    [T_NEXT24_TOTAL]  = { "Next 24 hours", "A következő 24 órában" },
    [T_NEXT48_TOTAL]  = { "Next 48 hours", "A következő 48 órában" },
    [T_DAYS15_TOTAL]  = { "15 days in total", "15 nap alatt összesen" },
    [T_WET_DAYS]      = { "Wet days", "Csapadékos nap" },
    [T_NO_PRECIP48]   = { "No precipitation expected in the next 48 hours",
                          "A következő 48 órában nem várható csapadék" },
    [T_STARTS]        = { "Starts", "Kezdete" },
    [T_PEAK]          = { "Heaviest", "Legerősebb" },
    [T_MM_H]          = { "mm/h", "mm/óra" },
    [T_HOURS_SHORT]   = { "h", "ó" },
    [T_TEMP_TITLE]    = { "Temperature", "Hőmérséklet" },
    [T_PRECIP_TITLE]  = { "Precipitation", "Csapadék" },
    /* clock panels */
    [T_WIFI]          = { "Wi-Fi", "Wi-Fi" },
    [T_SIGNAL]        = { "Signal", "Jelerősség" },
    [T_CHANNEL]       = { "Channel", "Csatorna" },
    [T_ADDRESS]       = { "IP address", "IP-cím" },
    [T_INTERNET]      = { "Internet", "Internet" },
    [T_TIME_SYNC]     = { "Time (NTP)", "Idő (NTP)" },
    [T_WEATHER_AT]    = { "Weather", "Időjárás" },
    [T_LOCATION]      = { "Location", "Helyszín" },
    [T_AUTO_IP]       = { "Automatic (IP)", "Automatikus (IP)" },
    [T_AUTO_WIFI]     = { "Automatic (Wi-Fi)", "Automatikus (Wi-Fi)" },
    [T_NEXT_REPORT]   = { "Next forecast", "Előrejelzésig" },
    [T_MANUAL]        = { "Set by hand", "Kézi beállítás" },
    [T_TIME_ZONE]     = { "Time zone", "Időzóna" },
    [T_NO_DATA]       = { "No weather data yet", "Még nincs időjárási adat" },
    /* connection states */
    [T_C_ADAPTER]     = { "Wi-Fi adapter", "Wi-Fi adapter" },
    [T_C_NO_ADAPTER]  = { "No Wi-Fi adapter", "Nincs Wi-Fi adapter" },
    [T_C_STARTING]    = { "Starting the adapter", "Adapter indítása" },
    [T_C_SEARCHING]   = { "Looking for the network", "Hálózat keresése" },
    [T_C_JOINING]     = { "Joining", "Csatlakozás" },
    [T_C_KEYS]        = { "Exchanging keys", "Kulcscsere" },
    [T_C_ADDRESS]     = { "Getting an address", "IP-cím kérése" },
    [T_C_ONLINE]      = { "Connected", "Csatlakozva" },
    [T_C_LOST]        = { "Connection lost", "Megszakadt a kapcsolat" },
    [T_C_RETRY]       = { "Reconnecting", "Újracsatlakozás" },
    [T_C_NO_NETWORK]  = { "Network not found", "Nem található a hálózat" },
    [T_C_BAD_PASSWORD] = { "Wrong password?", "Hibás jelszó?" },
    /* setup screen */
    [T_S_TITLE]       = { "Clock setup", "Óra beállítása" },
    [T_S_TIME]        = { "Time", "Idő" },
    [T_S_DATE]        = { "Date", "Dátum" },
    [T_S_CLOCK]       = { "Clock", "Időformátum" },
    [T_S_WEEK]        = { "Week starts", "Hét első napja" },
    [T_S_MONITOR]     = { "Monitor", "Monitor" },
    [T_S_LANGUAGE]    = { "Language", "Nyelv" },
    [T_S_LOCATION]    = { "Location", "Helyszín" },
    [T_S_LATITUDE]    = { "Latitude", "Szélesség" },
    [T_S_LONGITUDE]   = { "Longitude", "Hosszúság" },
    [T_S_EXIT]        = { "Exit", "Kilépés" },
    [T_S_H24]         = { "24-hour", "24 órás" },
    [T_S_H12]         = { "12-hour", "12 órás" },
    [T_S_SUNDAY]      = { "Sunday", "Vasárnap" },
    [T_S_MONDAY]      = { "Monday", "Hétfő" },
    [T_S_AUTO]        = { "Automatic", "Automatikus" },
    [T_S_MANUAL]      = { "Set by hand", "Kézi" },
    [T_S_CANCEL]      = { "Cancel", "Mégse" },
    [T_S_SAVE]        = { "Save", "Mentés" },
    [T_S_LOST]        = { "The clock lost its time - please set it", "Az óra elvesztette az időt - kérem, állítsa be" },
    [T_S_HINT]        = { "UP / DOWN: change        ENTER: next", "FEL / LE: módosítás        ENTER: tovább" },
    [T_S_HINT_EXIT]   = { "UP / DOWN: save or cancel        ENTER: done", "FEL / LE: mentés vagy mégse        ENTER: kész" },
    [T_S_SAVING]      = { "Saving...", "Mentés..." },
    [T_S_GEO_WIFI]    = { "Found from the Wi-Fi networks nearby", "A közeli Wi-Fi hálózatok alapján" },
    [T_S_GEO_IP]      = { "From the IP address: may be the provider's town",
                          "Az IP-cím alapján: lehet a szolgáltató városa" },
    [T_S_GEO_IP_UNKNOWN] = { "Wi-Fi networks not known: from the IP address",
                             "Ismeretlen Wi-Fi hálózatok: az IP-cím alapján" },
    [T_S_GEO_WIFI_FAILED] = { "Wi-Fi lookup failed: ", "Sikertelen Wi-Fi keresés: " },
    [T_S_GEO_NONE]    = { "Not found yet: it needs the internet", "Még nincs meg: internet kell hozzá" },
    [T_S_NO_RTC]      = { "DS3231 not responding", "A DS3231 nem válaszol" },
    [T_S_NO_RTC_PINS] = { "SDA = RE6 (pin 4)   SCL = RE7 (pin 5)", "SDA = RE6 (4. láb)   SCL = RE7 (5. láb)" },
    [T_S_NO_RTC_CHECK] = { "Check 3.3 V supply and pull-ups", "Ellenőrizze a 3,3 V-ot és a felhúzókat" },
    [T_S_RETRY]       = { "Retrying every second", "Újrapróbálás másodpercenként" },
    [T_S_CLOCK_TITLE] = { "Clock", "Óra" },
};

static const char *const weather_en[] =
{
    "Clear sky", "Mainly clear", "Partly cloudy", "Overcast", "Fog", "Rime fog",
    "Light drizzle", "Drizzle", "Dense drizzle", "Light freezing drizzle", "Freezing drizzle",
    "Light rain", "Rain", "Heavy rain", "Light freezing rain", "Freezing rain",
    "Light snow", "Snow", "Heavy snow", "Snow grains",
    "Light showers", "Showers", "Heavy showers", "Snow showers", "Heavy snow showers",
    "Thunderstorm", "Thunderstorm, hail", "Severe storm, hail", "Unknown"
};

static const char *const weather_hu[] =
{
    "Derült", "Gyengén felhős", "Közepesen felhős", "Borult", "Köd", "Zúzmarás köd",
    "Gyenge szitálás", "Szitálás", "Erős szitálás", "Gyenge ónos szitálás", "Ónos szitálás",
    "Gyenge eső", "Eső", "Erős eső", "Gyenge ónos eső", "Ónos eső",
    "Gyenge havazás", "Havazás", "Erős havazás", "Hószemcsék",
    "Gyenge zápor", "Zápor", "Heves zápor", "Hózápor", "Erős hózápor",
    "Zivatar", "Zivatar jégesővel", "Zivatar erős jégesővel", "Ismeretlen"
};

static const uint8_t weather_codes[] =
{
    0, 1, 2, 3, 45, 48, 51, 53, 55, 56, 57, 61, 63, 65, 66, 67, 71, 73, 75, 77, 80, 81, 82, 85, 86, 95, 96, 99
};

static const char *const day_short[LANG_COUNT][7] =
{
    { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" },
    { "H", "K", "Sze", "Cs", "P", "Szo", "V" }
};

static const char *const day_long[LANG_COUNT][7] =
{
    { "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" },
    { "hétfő", "kedd", "szerda", "csütörtök", "péntek", "szombat", "vasárnap" }
};

static const char *const month_name[LANG_COUNT][12] =
{
    { "January", "February", "March", "April", "May", "June", "July", "August", "September",
      "October", "November", "December" },
    { "január", "február", "március", "április", "május", "június", "július", "augusztus",
      "szeptember", "október", "november", "december" }
};

static const char *const wind_dir[LANG_COUNT][8] =
{
    { "N", "NE", "E", "SE", "S", "SW", "W", "NW" },
    { "É", "ÉK", "K", "DK", "D", "DNy", "Ny", "ÉNy" }
};

void Lang_Set(LANG l)
{
    lang = (l < LANG_COUNT) ? l : LANG_EN;
}

LANG Lang_Get(void)
{
    return lang;
}

const char *Lang_Text(TEXT t)
{
    return (t < T_COUNT && text[t][lang]) ? text[t][lang] : "";
}

const char *Lang_Name(LANG l)
{
    return (l == LANG_HU) ? "Magyar" : "English";
}

const char *Lang_Weather(uint8_t code)
{
    size_t i;

    for (i = 0; i < sizeof weather_codes; i++)
        if (weather_codes[i] == code)
            break;
    return (lang == LANG_HU) ? weather_hu[i] : weather_en[i];
}

const char *Lang_WindDir(int16_t deg)
{
    if (deg < 0)
        return "";
    return wind_dir[lang][((deg % 360) + 22) / 45 % 8];
}

const char *Lang_DayShort(uint8_t wd)
{
    return day_short[lang][wd % 7u];
}

const char *Lang_DayLong(uint8_t wd)
{
    return day_long[lang][wd % 7u];
}

const char *Lang_Month(uint8_t month)
{
    return month_name[lang][(month + 11u) % 12u];
}

void Lang_Date(char *s, size_t size, uint8_t month, uint8_t day, uint8_t weekday)
{
    if (lang == LANG_HU)
        snprintf(s, size, "%s %u., %s", Lang_Month(month), day, Lang_DayLong(weekday));
    else
        snprintf(s, size, "%s, %u %s", Lang_DayLong(weekday), day, Lang_Month(month));
}

void Lang_Clock(char *s, size_t size, uint8_t hour, uint8_t minute, bool hour12)
{
    if (hour12)
        snprintf(s, size, "%u:%02u %s", hour % 12u ? hour % 12u : 12u, minute, hour < 12u ? "AM" : "PM");
    else
        snprintf(s, size, "%02u:%02u", hour, minute);
}

void Lang_Tenths(char *s, size_t size, int v, bool drop0)
{
    int a = v < 0 ? -v : v;

    if (drop0 && a % 10 == 0)
        snprintf(s, size, "%s%d", v < 0 ? MINUS : "", a / 10);
    else
        snprintf(s, size, "%s%d%c%d", v < 0 ? MINUS : "", a / 10, lang == LANG_HU ? ',' : '.', a % 10);
}

void Lang_Temp(char *s, size_t size, int tenths)
{
    int d = tenths >= 0 ? (tenths + 5) / 10 : -((-tenths + 5) / 10);

    snprintf(s, size, "%s%d\xC2\xB0", d < 0 ? MINUS : "", d < 0 ? -d : d);
}
