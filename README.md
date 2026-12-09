# WIN7_CLOCK - Windows 7 style clock with weather, PIC32MZ side

Version 5 (shown at the top right of the setup screen). Needs CLOCK_FPGA v2.

| Version | Changes |
|---|---|
| v1 | the clock: setup at 320 x 240, time packets for the FPGA clock |
| v2 | Wi-Fi, weather, forecast report, side panels, English and Hungarian, time from NTP |
| v3 | every byte to the FPGA's stream input waits for DREQ and is followed by a gap of `CLK_LINK_GAP_NOPS`, as the music player's stream code does: v2's pictures came out corrupted on the board |
| v4 | the link settings found on the board: SPI1 at 16.7 MHz (SPI1BRG = 2) and a 32-NOP gap in 640 x 480 mode; the location from the Wi-Fi networks nearby before the IP address; places named after the nearest town from a built-in table, also while the coordinates are set by hand |
| v5 | location set by hand by default, at Puspokladany (47.32 N, 21.12 E); forecast 15 s temperatures and 15 s precipitation every 2 minutes, with a countdown at the bottom right that starts again after UP or DOWN; keys pressed while a picture is sent are no longer lost or repeated; the sources in fewer files (six headers instead of 44) |

PIC32MZ2048EFH144 program for the FPGA board with a DS3231 real-time clock and a TP-Link
TL-WN722N v2 Wi-Fi stick on the USB host port:

- the FPGA's CLOCK module draws the clock at 640 x 480 (CLOCK_FPGA); the PIC sends the time
  once a second and draws its own pictures into the FPGA's frame:
  - left, under the calendar: the weather now
  - right: Wi-Fi, internet and location
  - a forecast report: temperatures (15 s), then precipitation (15 s), at start-up and then
    after every 2 minutes of the clock; the time left is counted down at the bottom right
- time from the internet (NTP) in the location's time zone, summer time included; the
  DS3231 keeps it when there is no network
- location set by hand (the default), or found from the Wi-Fi networks nearby or else the IP
  address; weather from Open-Meteo
- English or Hungarian, chosen in setup
- setup on the FPGA's 320 x 240 screen, as before

| Clock, English, 4:3 | Clock, Hungarian, 4:3 |
|---|---|
| ![clock](screens/clock_en_43.png) | ![ora](screens/clock_hu_43.png) |
| **Report: temperatures** | **Report: precipitation** |
| ![temperatures](screens/report_temperature_en.png) | ![precipitation](screens/report_precipitation_en.png) |
| **Homerseklet** | **Csapadek, 16:9 as the monitor shows it** |
| ![homerseklet](screens/report_temperature_hu.png) | ![csapadek](screens/report_precipitation_hu_169.png) |
| **Setup** | **Beallitas** |
| ![setup](screens/setup_en.png) | ![beallitas](screens/setup_hu.png) |

The clock pictures are the FPGA's frames from its bit-exact model, with the PIC's
rectangles written into them (`clock_en_43.png` from the PC simulation's own byte stream).
The weather in them is made-up sample data. `screens/clock_en_169.png`: 16:9.

## Opening the project

MPLAB X v6.35, XC32 v6.00, PIC32MZ-EF_DFP 1.6.179. Open `WIN7_CLOCK.X` with *File > Open
Project*. MPLAB X creates the `nbproject/Makefile-*.mk` build files the first time you build.
The sources are UTF-8 (Hungarian texts in `lang.c`); the project is set to UTF-8.

Set your network in `main.c`: `WIFI_SSID`, `WIFI_PASSWORD` (WPA2-PSK, 2.4 GHz).

Needs the FPGA design with the CLOCK module from the same delivery: it takes the PIC's
rectangles and draws Hungarian calendar texts.

## Wiring

| Signal | Pin | Notes |
|---|---|---|
| DS3231 SDA | RE6, pin 4 | 4.7 kOhm pull-up to **3.3 V** |
| DS3231 SCL | RE7, pin 5 | 4.7 kOhm pull-up to **3.3 V** |
| DS3231 VCC | 3.3 V | RE6/RE7 are analog pins (AN16/AN15), not 5 V tolerant |
| UP / DOWN | RA2 / RA3 | high when pressed (switch to 3.3 V); internal pull-downs on |
| ENTER | RA4 | low when pressed (switch to GND); internal pull-up on |
| Wi-Fi stick | USB D+, D-, VBUS | VBUS: 5 V from the board, always on; USBID (RF3) driven low |
| SPI1, MEMWR, MODE_VGA, DREQ | | pin map in `board.h` |

## Using it

**Clock** - UP or DOWN shows the forecast report now. ENTER opens setup. At the bottom of
the right panel, "Next forecast" ("Elorejelzesig") counts down to the next report (2:00 ..
0:01) with a bar that fills up; it starts again from 2:00 after every report, so also after
one started with UP or DOWN. A dash while there is no weather.

**Report** - the temperature page, then the precipitation page, then the clock again. During
a page UP or DOWN goes to the next one, ENTER opens setup. The first report comes as soon as
the weather is there after start-up. Timing in `clock.h`:

| Define | Default |
|---|---|
| `CLK_REPORT_EVERY_S` | 120: the clock between two reports, counted in RTC seconds |
| `CLK_REPORT_TEMP_S` | 15: temperature page |
| `CLK_REPORT_RAIN_S` | 15: precipitation page |
| `CLK_LINK_SPI_HZ` | 16666667: SPI1 clock in 640 x 480 mode (see FPGA link) |
| `CLK_LINK_GAP_NOPS` | 32: gap after each byte to the FPGA |

A page takes about 1.5 s to send; keys pressed meanwhile are kept and act when it is done.

The pages:

- **Temperatures**: the weather now (large temperature, feels like, high and low, wind,
  humidity, pressure, today's precipitation, sunrise, sunset); the next 48 hours as a curve
  with icons and values every 3 hours; 15 days with icons, highs and lows on one scale.
- **Precipitation**: totals for the next 24 and 48 hours and 15 days, the number of wet days,
  when it starts and the heaviest hour; mm per hour for 48 hours (rain blue, snow white, the
  chance as a line, amounts at the peaks); mm per day for 15 days with the chance and the snow
  in cm.

**Setup** - ENTER moves to the next field, UP/DOWN change the selected one (held: repeat
after 0.45 s, fast after 2 s). The screen is in the language chosen; changing the language
redraws it at once.

| Field | Range |
|---|---|
| Time | hour, minute, second |
| Date | year 2000-2099, month, day; the weekday after it |
| Clock | 12-hour (`8:38:02 AM`) / 24-hour |
| Week starts | Monday / Sunday |
| Monitor | 4:3 / 16:9 |
| Language | English / Magyar |
| Location | Set by hand (default) / Automatic; beside it the town (see below) |
| Latitude, Longitude | degrees and hundredths, N/S and E/W; only when set by hand |
| Exit | Save / Cancel; ENTER confirms |

- The edited time keeps running while you set the other fields. Save writes the RTC on the
  edited clock's next second boundary; if only options changed, the time is not written.
- With the network time, the clock follows it, so a time set by hand is corrected.
- No key for 60 s leaves setup without saving.
- Location, Automatic: beside the field the place found and from what (`Wi-Fi: Debrecen`,
  `IP: Budapest`); the coordinates found are shown grey. While the field is selected the hint
  line says how the place was found, e.g. "Wi-Fi networks not known: from the IP address".
- Location, Set by hand: the default, at `CLK_DEFAULT_LAT`, `CLK_DEFAULT_LON` in `clock.h`
  (Puspokladany, 47.32 N, 21.12 E). Switching from Automatic starts from the place found if
  the Wi-Fi lookup found it, else from the coordinates saved. Beside the field the nearest
  town to the coordinates and its distance (`Kaba, 2 km`) follow every key, so you can step
  the coordinates until it names your town. No town within 30 km: a dash.
- If the DS3231 lost its time (flat battery), the program starts in setup with the build time
  and a red note. If nobody presses a key and the network time comes, it sets the clock and
  goes on by itself.
- If the DS3231 does not answer, an error screen names the pins and the program retries every
  second.

## Wi-Fi and the internet

| What | How often | From |
|---|---|---|
| Time | every hour | `pool.ntp.org` (SNTP, millisecond resolution) |
| Location | at start-up, every 6 hours | api.mylnikov.org (Wi-Fi), else ip-api.com (automatic mode) |
| Weather | every 15 minutes | Open-Meteo: now, 48 hours, 15 days |
| After a failed request | 60 s later | |

- **Reconnecting** (`online.c`): no stick, or it did not start: again every 10 s. The stick
  pulled out: noticed at once, started again when it is back. No link for 3 minutes, or a
  USB error: the stick is started again from scratch. Rejoining and DHCP after a short loss
  are the station's and lwIP's own.
- **Location**: by hand by default. The connection itself cannot give an exact place: an IP
  address is located where the provider registered it. Automatic mode (setup) tries, in this
  order:
  1. The Wi-Fi lookup: the BSSIDs (MAC addresses) and signal levels of up to 12 of the
     strongest networks heard at the last scan go to api.mylnikov.org, an open Wi-Fi database
     (free, no key, plain HTTP). Network names are not sent. Left out: networks whose name ends
     in `_nomap` or `_optout` (their owners asked not to be mapped) and random, locally
     administered BSSIDs. If it knows the networks, its coordinates are used and named after
     the nearest town (built-in table, no request).
  2. Otherwise ip-api.com: it locates the public IP address, which is often the provider's
     city rather than yours (DIGI's addresses come out as Budapest).
  If the lookup server does not answer later, a Wi-Fi location is kept. The database does not
  know every network: if the clock still says the provider's city, set the coordinates by hand
  (setup shows the nearest town while you step them). `ONLINE_WIFI_GEO` 0 in `online.h` turns
  the Wi-Fi lookup off. The right panel shows the town, the country, the coordinates and how
  they were found (Automatic (Wi-Fi), Automatic (IP), Set by hand).
- **Time zone**: from the weather's answer (Open-Meteo resolves it from the coordinates), and
  first from ip-api.com when that found the place. Zones with the EU or the US/Canada
  summer-time rule change at the right second; other zones follow the offset reported with
  each weather update (15 minutes). The DS3231 is set when it is more than 0.5 s off; drift
  at most once a minute, a summer-time change at once. Without the network the DS3231 runs on
  alone.
- **Terms**: Open-Meteo and ip-api.com are free for non-commercial use without a key.
  Open-Meteo's data is CC BY 4.0: the pages show "Weather data by Open-Meteo.com". The Wi-Fi
  lookup is free and without limits by its author's terms; its data comes from openBmap and
  OpenWifi.su.

While the stick starts (a few seconds) the program is inside the USB code; the clock keeps
running because `Delay_ms` calls the clock task while it waits (`Delay_SetIdle`). Between the
bands of a page the network is polled, so it keeps up while a page is drawn.

## The pictures

The PIC draws the pages and panels with the renderer in `gfx.c`: anti-aliased shapes
(signed distances per pixel), 4-bit anti-aliased Open Sans in seven sizes, dithered
gradients. A picture is drawn in bands of 32 rows (100 KB of RAM) and each band goes to the
FPGA as one rectangle, so the PIC needs no frame buffer. On a 16:9 monitor the pages are
laid out 853 wide and squeezed by 3/4 (with 3/4-wide fonts), so they look right when the
monitor stretches the frame; the charts get wider.

A page takes about 4 ms to draw on a PC; on the PIC at 200 MHz expect a few hundred ms, plus
about 1.3 s to send 921,600 bytes at the link's tested speed (a page builds up from the top).
The panels blend into the clock: they are drawn on the FPGA's own background gradient, bit
for bit, in places the FPGA does not redraw.

| Panel | 4:3 frame | 16:9 frame |
|---|---|---|
| weather now | x 0-153, y 330-479 | x 0-182, y 318-479 |
| Wi-Fi, internet, location, next forecast | x 519-639, y 0-479 | x 458-639, y 0-479 |
| the countdown alone | x 519-639, y 420-469 | x 458-639, y 420-469 |

They are sent after each full redraw of the clock (start, after setup, after a report) and
again when the weather or the connection changes (the signal level at most every 30 s). The
countdown's rows go every second: about 18 KB, 25 ms of the link.

## FPGA link

MODE_VGA high selects 640 x 480. Bytes go as SPI1 stream bytes (no MEMWR): each one when DREQ
is high, followed by a gap of `CLK_LINK_GAP_NOPS` (32) NOPs, because the FPGA's stream input
misses bytes that follow each other too closely. In this mode SPI1 runs at `CLK_LINK_SPI_HZ`
(16.7 MHz, SPI1BRG = 2); the 320 x 240 setup screen keeps `VGA_SPI_CLOCK_HZ` (50 MHz).
`ClkLink_Screen` sets the clock with MODE_VGA. These are the values that gave clean pictures
on the board; v2 (50 MHz, no gap) and v3 (50 MHz, 8 NOPs) did not.

Time packet, within 20 ms of each new RTC second (dropped if DREQ stays low 20 ms):

| Byte | Field |
|---|---|
| 0-3 | `A5 5A C3 3C` |
| 4 | flags: bit0 RUN, bit1 WIDE (16:9), bit2 H12, bit3 MONDAY, bit4 HU (Hungarian calendar) |
| 5-7 | hour, minute, second |
| 8-10 | day, month, year 0-99 |
| 11 | weekday, 0 = Sunday |
| 12-14 | lead (previous-month days before the 1st), days in this month, in the previous one |
| 15 | sequence number |
| 16 | check: bytes 4-16 add up to 0 |

Rectangle, written over the frame once the clock has finished drawing:

| Byte | Field |
|---|---|
| 0-3 | `A5 5A C3 3B` |
| 4-11 | x0, y0, w, h: 16 bits each, high byte first |
| 12 | check: bytes 4-12 add up to 0 |
| 13- | R, G, B of each pixel, row by row |

A report starts with a RUN = 0 packet (the FPGA stops drawing the clock) and its pages follow
as rectangles; the next RUN = 1 packet redraws the whole clock. If DREQ stays low for 200 ms
inside a rectangle the PIC gives the picture up; the FPGA drops a rectangle that stalls for
0.1 s. Entering setup sends RUN = 0, waits 50 ms, then sets MODE_VGA low.

## Settings in the DS3231

The alarm registers, battery backed (alarm interrupts stay off):

| Register | Contents |
|---|---|
| 0x07-0x08 | latitude, 0.01 degrees, signed, high byte first |
| 0x09-0x0A | longitude, the same |
| 0x0B | `CA` |
| 0x0C | bit0 16:9, bit1 12-hour, bit2 Monday first, bit3 Hungarian, bit4 location by hand |
| 0x0D | check: 0x07-0x0D add up to 0xFF |

Settings saved by the earlier builds are read and keep their options; v2-v4's (`C9`) with
the location on Automatic come up set by hand at the default place, as v5's default (saved as
`CA` at the next Save). `C8`, `C7`: the first builds. Defaults until the first save:
`CLK_DEFAULT_*` in `clock.h` (12-hour, Monday first, 4:3, English, location by hand at
47.32 N, 21.12 E).

## The town table

`places_data.c` holds 53,227 towns: every populated place of GeoNames with 5000 people or
more, and the smaller ones that have nothing bigger within 30 km, so every place of 1000
people or more on Earth is within 30 km of a town of the table. Positions are rounded to
0.01 degrees (about 1 km); names keep their accents where the fonts have them and are Huffman
coded (5 bits a letter). About 550 KB of flash. `Place_Nearest` searches all of them on a flat
map around the point, a few milliseconds on the PIC. Country names in English and Hungarian
come from Unicode CLDR.

To make it again (e.g. smaller: `--min-pop 10000`), with Python 3:

    python3 tools/make_places.py cities1000.txt en/territories.json hu/territories.json places_data.c

- `cities1000.txt`: download.geonames.org/export/dump/cities1000.zip
- `territories.json`: the cldr-json repository on GitHub,
  `cldr-json/cldr-localenames-modern/main/en/` and `.../main/hu/`

## Files

Six headers, one for each part; each `.c` file says in its sections what it holds.

| File | Contents |
|---|---|
| `main.c` | configuration bits (200 MHz, USB PLL, USBID), Wi-Fi name and password, main loop |
| `board.c/h` | pins, flash wait states, delays and `Delay_GetMs()`, SPI1/SPI2, bit-banged I2C, keys, the 320 x 240 screen link |
| `clock.c/h` | options and report timing (`clock.h`), calendar, DS3231 time and settings, FPGA clock link, the clock's run, report and setup screens |
| `lang.c` | English and Hungarian texts, number and date formats (`clock.h`) |
| `gfx.c/h` | RGB565 colours, UTF-8 fonts, setup-screen drawing, the 640 x 480 renderer |
| `pages.c` | weather icons, report pages, side panels and countdown (`gfx.h`) |
| `fonts24.c`, `fonts_setup.c` | font tables (`tools/make_fonts.sh`) |
| `online.c/h` | the Wi-Fi link kept up; location, weather and time zone fetched |
| `net.c` | lwIP glue: DHCP, DNS, SNTP, HTTP client (`online.h`) |
| `weather.c`, `jsmn.h` | JSON values, Open-Meteo request and answer |
| `geo.c`, `places_data.c` | Wi-Fi lookup, ip-api.com, nearest town; towns and country names (`tools/make_places.py`) |
| `tz.c` | UTC to local time, EU and US summer time |
| `wifi.c/h` | station: join, WPA2 keys, Ethernet frames over Wi-Fi (`wifi.h`: the whole stick) |
| `usb_host.c` | bare-metal USB host |
| `rtl8188eu.c`, `rtl8188eu_reg.h`, `rtl8188eu_fw.c` | RTL8188EU driver and scan, its registers and initial values, firmware |
| `wpa_crypto.c` | SHA-1, PBKDF2, AES, CCMP, TKIP |
| `lwip/`, `lwip_port/` | lwIP 2.2.0 and its settings |
| `tools/` | font and town-table generators, firmware converter, preview and stream viewers |
| `sim/`, `test/` | tests, below |

## Tests (PC, gcc)

`sim/run_sim.sh` - the clock: its modules against a model of the board (ports, SPI/MEMWR,
a bit-level DS3231 with 100 kHz timing checks, buttons), with a stand-in for the network.
Screens to `sim/out/`; each scenario's byte stream to `sim/out/<scenario>.stream`, which
`tools/stream_view.py` draws with the FPGA's model.

| Scenario | Checks |
|---|---|
| fresh | flat-battery RTC: setup with the build time, saved, settings layout and defaults |
| edit | every field incl. language and coordinates; stored bytes; packets with WIDE and HU |
| cancel, timeout | nothing written |
| nortc, stuck | error screen and recovery; SDA held low at power-up |
| fpga | packets, RUN = 0 before setup, panels after each full redraw (4:3 and 16:9) |
| migrate | settings of the first build |
| migrate4 | v4's settings with the location on Automatic: by hand at 47.32 N, 21.12 E, the rest kept |
| report | pages at start-up, 15 s and 15 s, the clock for 120 RTC seconds, the countdown redrawn every second (2:00 with the panels, then 1:59 .. 0:01), panels after each report |
| keys | DOWN shows the report, UP skips a page (no repeat after the long page draw); the next report 2 minutes after the clock is back |
| noweather | no report without weather; it comes as soon as the weather does |
| sync | RTC 3.4 s slow: set once, on the UTC second |
| spring, autumn | summer-time changes of Europe/Budapest at the right second |
| netset | lost time set from the network without a key |
| place | Location field: place found from Wi-Fi, from the IP address, then set by hand to Debrecen's coordinates; the town follows the keys; saved and named |

`make -C test` - the network side:

| Program | Checks |
|---|---|
| test_crypto | SHA-1, HMAC, PBKDF2, PRF, AES, key wrap, CCMP: published vectors |
| test_rtw | driver and scan against a register model of the chip |
| test_sta | joins, keys and data against the frames of a real WPA2 capture |
| test_data | the answers (`samples.c`), the Wi-Fi lookup's request (opt-outs, random BSSIDs, the 12 strongest) and answers, nearest towns, 648 offsets around summer-time changes of 9 zones from Python's zoneinfo, dates, texts |
| test_net | station + lwIP: DHCP, DNS, SNTP, HTTP to both servers, failures, rejoining |
| test_conn | `online.c`: stick plugged in late, location from the Wi-Fi lookup (the AP's BSSID in the request), weather and time zone, refresh after 15 minutes, lookup server gone (location kept), stick pulled out and back, location by hand (Sydney), networks not known then ip-api.com failing and recovering |

`make -C test preview` then `python3 tools/preview.py <CLOCK_FPGA/model>` - all pages and
panels in both languages and layouts, as PNG in `test/out/`.

## Licences

- OpenBSD/FreeBSD `urtwn`/`rtwn` ports (`rtl8188eu.c`, `rtl8188eu_reg.h`): ISC licence,
  notices in the files.
- Realtek firmware (`rtl8188eu_fw.c`, `tools/rtl8188eufw.bin`): `FIRMWARE_LICENSE.txt`.
- lwIP: BSD licence, `lwip/COPYING`. jsmn: MIT licence, in `jsmn.h`.
- Open Sans: SIL Open Font License 1.1, `FONT_LICENSE.txt`.
- Towns (GeoNames, CC BY 4.0) and country names (Unicode CLDR): `DATA_LICENSE.txt`.
