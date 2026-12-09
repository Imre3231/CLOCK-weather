# CLOCK - Windows 7 style clock, FPGA side

The FPGA half of the Windows 7 clock. `CLOCK` replaces GFX3D_TOP (same parameters and ports)
and draws the clock at 640 x 480, 24-bit, anti-aliased, into the SDRAM frame at address 0.
The PIC32 program (WIN7_CLOCK.X) sends it the time once a second, and rectangles of its own
pixels that the module writes into the frame: the side panels and the forecast pages.

| 4:3, 12-hour, Monday first (the PIC's defaults) | 16:9, 24-hour, as a wide monitor shows it |
|---|---|
| ![4:3](screens/screen_43.png) | ![16:9](screens/screen_169.png) |
| **Before the first packet** | **SDRAM test failed** |
| ![waiting](screens/screen_wait.png) | ![SDRAM failed](screens/screen_sdram.png) |
| **Hungarian, with the PIC's panels** | |
| ![magyar](screens/screen_hu_panels.png) | |

The first four are the RTL's own frames, read back from the SDRAM model in the system bench.
The last is the bit-exact model's frame with the PIC's panel rectangles (the bench checks the
RTL against the model with rectangles too).

## Dropping it in

1. In ISE, add `CLOCK.v` to the project and remove GFX3D_TOP's sources. Keep `async_fifo`:
   CLOCK uses it as GFX3D_TOP did.
2. Select `CLOCK.v` in the hierarchy, then *Design Utilities > Create Schematic Symbol*.
3. In the schematic, replace the GFX3D_TOP symbol with CLOCK. The pins are the same, so the
   nets stay as they are.
4. Build WIN7_CLOCK.X. In run mode the PIC sets MODE_VGA high (640 x 480) and sends a packet
   each second. ENTER sends RUN=0, waits 50 ms and goes back to its 320 x 240 setup screen.

The parameters keep GFX3D_TOP's names and defaults (CLK_FREQ_HZ = 50 MHz, FIFO_*).
DmaReq, DmaAddr and DmaLen are driven 0. WrIdle, DmaData, DmaValid, CAL_LAT and WR_LOST are
not used.

## What it draws

| | 4:3 | 16:9 |
|---|---|---|
| Dial | centre (336, 212), radius 170 px | centre (320, 212), drawn 3/4 as wide |
| Digital time | centred under the dial, rows 394-457 | the same |
| Calendar | x 4-163, y 135-326 | x 18-177, y 123-314 |
| Open Sans | days 11 px, header 12 px, time 30 px | 13, 14 and 30 px, 3/4 as wide |

- 16:9: the frame stays 640 x 480. The monitor stretches it, so everything is drawn 3/4 as
  wide to look round there.
- Calendar: "November, 2012" between the arrows, the weekday row, six weeks. Days of the other
  months are grey; today is in the light-blue box. The week starts on Monday or Sunday, as set
  on the PIC (default Monday).
- Time: `8:38:02 AM` (12-hour) or `08:38:02` (24-hour).
- Hungarian (flag HU): "2026. december" in the header, the weekday names H K Sze Cs P Szo V
  centred over their columns, "SDRAM-teszt hiba".
- Until the first packet: the dial without hands and "Waiting for the time from the PIC32".
  If SDRAM_ctrl's power-up test failed (POST_FAIL not 0), "SDRAM test failed" replaces the
  time.

## The packet

17 bytes from `clock_link.c`, sent while DREQ is high:

| Byte | Field |
|---|---|
| 0-3 | A5 5A C3 3C (sync) |
| 4 | flags: bit 0 RUN, 1 WIDE (16:9), 2 H12, 3 MONDAY, 4 HU (Hungarian texts) |
| 5-7 | hour 0-23, minute, second |
| 8-10 | day, month 1-12, year 0-99 |
| 11 | weekday, 0 = Sunday |
| 12 | lead: days of the previous month before the 1st, week start applied (1-7) |
| 13-14 | days in this month, days in the previous month |
| 15 | sequence number |
| 16 | check: bytes 4-16 add up to 0 |

A packet with a bad sum or a field out of range is dropped. A sync restarts reception, so a
lost byte costs one packet.

| Packet | Drawn | Time |
|---|---|---|
| first, flags changed, or first after RUN=0 | the whole frame | 24 ms |
| new second | the dial and the time (4:3: 149,244 words) | 11 ms |
| new date | the dial, the time and the calendar | 15 ms |
| unchanged | nothing | |
| RUN=0 | stops the frame being drawn at once | |

A change of WIDE, H12, MONDAY or HU redraws the whole frame.
Times are from the system bench with DVI_TOP reading the frame. They include composing the
text: 2 ms for the whole canvas, 0.5 ms for the time alone. A packet that arrives during a
frame waits, and a newer one replaces it. There is
one frame buffer, so for one display frame a redraw can show half the old picture and half
the new, as with GFX3D_TOP.

## Rectangles

The PIC's own pixels, written over the frame:

| Byte | Field |
|---|---|
| 0-3 | A5 5A C3 3B (sync) |
| 4-11 | x0, y0, w, h: 16 bits each, high byte first |
| 12 | check: bytes 4-12 add up to 0 |
| 13- | R, G, B of each pixel, row by row |

- A rectangle is taken only if its check is right, w and h are not 0 and it lies inside
  640 x 480; otherwise the bytes are ignored until the next sync.
- Its pixels are written only while the module draws nothing: after the frame being drawn
  and any packet waiting. Until then they stay in the input FIFO: the module stops reading it,
  the FIFO fills up and DREQ goes low, so the PIC waits (it checks DREQ every 30 bytes; the
  FIFO takes 128 more after DREQ drops).
- A rectangle whose bytes stop for 0.1 s (`T_ABORT`) is given up; the next sync starts afresh.
- The clock overwrites only what it draws: the dial and the time each second, the calendar
  on a new date, everything on a full redraw. The PIC puts its panels where only the
  background is drawn and sends them again after each full redraw. For a page it sends RUN=0
  first, so the clock draws nothing until the next RUN=1 packet (a full redraw).
- About 5 MB/s from the PIC: a full 640 x 480 page is 921,600 bytes, about 0.2 s.

## How it draws

```
SPI bytes -> async_fifo -> w7_rx (packets, rectangles) -> w7_ctrl (frames)
  w7_ctrl -> w7_text: text canvas, 64K x 8 block RAM
          -> w7_out: rectangle scan -> w7_pix, 57 clocks -> 512-word FIFO -> SDRAM WR port
  w7_rx's rectangle pixels -> w7_out's FIFO (when the scan is idle) -> SDRAM WR port
```

- w7_pix works out each pixel on its own, one a clock. Three vectoring CORDICs give the radius
  and angle from the dial centre and the radii from the drop shadow's and the glass
  highlight's centres. From those come signed distances to the bezel, ticks, dots, the three
  tapered hands and the cap; coverage anti-aliasing over a one-pixel ramp; the hands' soft
  shadows. 13 blends lay the layers in the Windows 7 colours, the text canvas last.
- w7_text writes the strings into the canvas from 16-level Open Sans glyph ROMs. It measures
  each string, places it (left, right or centred) and keeps the higher coverage where
  glyphs overlap.
- w7_out writes a word at most every 3 clocks, while !WrFull, as gfx_wr_arb does.

| Module | Job |
|---|---|
| CLOCK | top: reset, SDRAM ready (DmaRdy, POST_FAIL), input FIFO |
| w7_rx | packet and rectangle parser, checks, flow control (hold) |
| w7_ctrl | frame scheduler, hand vectors (sine ROM), layout constants |
| w7_text, w7_dec | text canvas composer |
| w7_canvas | 64K x 8 dual-port RAM |
| w7_out | rectangle scan, credits, FIFO, SDRAM writes |
| w7_pix, w7_cordic, w7_cstep, w7_hand, w7_blend, w7_dly | the pixel pipeline |
| w7_glyph_rom, w7_met_rom, w7_str_rom, w7_sin_rom, w7_font_hb | glyphs, metrics, strings, quarter sine |

## Resources

Yosys 0.33 `synth_xilinx -family xc6s` (`syn/synth.ys`), async_fifo not counted. ISE's
numbers will differ somewhat.

| | CLOCK | XC6SLX150 |
|---|---|---|
| LUTs | 7.3K + 417 as shift registers | 92K |
| Flip-flops | 6.5K | 184K |
| DSP48A1 | 120 | 180 |
| Block RAM | 43 RAMB16 + 4 RAMB8 | 268 RAMB16 |

GFX4, for comparison: 148 DSP48A1, 159 RAMB16.

## Verification

The specification is a bit-exact Python model (`model/w7model.py`). The RTL is checked against
it pixel for pixel.

| Bench | What | Result |
|---|---|---|
| tb_pix | every pixel of a 4:3 and a 16:9 frame through w7_pix | 0 differences |
| tb_text | 16 canvases: waiting, SDRAM failed (English and Hungarian), 10 dates (4 in Hungarian) across both ratios, 12/24-hour and Monday/Sunday, 3 time-only updates | 0 differences |
| tb_clock | CLOCK with your SDRAM_ctrl, sdram_model and async_fifo_model and DVI_TOP's reads; 29 steps of packets and rectangles, the whole SDRAM frame compared after each | 27 frames, 0 differences; no SDRAM timing errors, no lost writes |
| tb_clock +fail | the SDRAM-failed screen and two frames after it | 3 frames, 0 differences |

tb_clock's steps: boot, first packet, a tick, midnight, an unchanged packet, flag changes,
RUN=0 then RUN=1, a bad checksum, three packets in a burst, RUN=0 during the text and during
the scan, a month with lead 7, 29 February; Hungarian and a tick in it; a panel; a rectangle
sent during a full redraw (it waits for the frame); RUN=0 and a full-screen page in bands of
40 rows, then back to the clock; a rectangle cut off (dropped after 0.1 s) followed by a time
packet; a bad rectangle header; rectangles at the frame's edges. Icarus 12 gives the same results as Verilator 5
on tb_pix and tb_text.

`G4S=/path/to/G4S sim/run.sh` runs everything with Verilator in about a minute.
`sim/run.sh icarus` uses Icarus; tb_clock is slow there (the SDRAM power-up test alone is
400 ms of simulated time). G4S is the GPU project: its `sim/sdram_model.v`,
`sim/async_fifo_model.v` and `fpga/SDRAM_ctrl.v`.

`tools/xst_check.py CLOCK.v` checks R1 (declared before use), R9 (no omitted input ports) and
signal arithmetic in a bit index or shift amount: 0 findings. Verilator -Wall finds nothing
structural: only widths, unused low bits of products and the unused inputs above.

Not built with ISE yet, so timing at 50 MHz is not checked. The longest paths (w7_text's
character choice, w7_ctrl's today-box arithmetic) are registered in steps; their values are
needed milliseconds later.

## First board run

1. Power-up, MODE_VGA high: after the SDRAM test, the waiting screen until the first packet.
2. PIC in run mode: the clock within a second; the second hand steps each second.
3. ENTER: the PIC's setup screen at 320 x 240. Leaving setup redraws the whole clock.
4. "SDRAM test failed": SDRAM_ctrl's POST_FAIL is not 0.
5. Still the waiting screen in run mode: no valid packets arrive. Check the SPI link (DREQ).
6. With the weather: the panels left and right of the dial within a second of the clock; the
   forecast pages replace the clock for 15 s every 3 minutes.

## Files

| Path | |
|---|---|
| `CLOCK.v` | everything in one file, for ISE (`tools/make_clock_v.py` joins `rtl/`) |
| `rtl/` | `clock_top.v` (CLOCK) and `w7_*.v`; `w7_roms.v` is generated |
| `model/` | `w7model.py` (bit-exact model), `fonts.json` (glyphs) |
| `tools/` | `w7_fonts.py` (Open Sans to `fonts.json`; needs the TTF and freetype-py), `w7_roms.py` (`fonts.json` to `rtl/w7_roms.v`), `make_clock_v.py`, `xst_check.py` |
| `sim/` | benches, vector generators (from the model), `run.sh` |
| `syn/` | the Yosys script |
| `screens/` | the pictures above |
| `FONT_LICENSE.txt` | Open Sans, SIL Open Font License 1.1 |
