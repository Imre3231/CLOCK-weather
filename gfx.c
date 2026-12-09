/*******************************************************************************
 * gfx.c - drawing (gfx.h): UTF-8 fonts, the 320 x 240 setup screen, and the
 * anti-aliased 24-bit renderer of the 640 x 480 frame
 ******************************************************************************/
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "gfx.h"

/* ============================================================================
 * UTF-8 decoding and glyph lookup for the CLK_FONT tables
 * ========================================================================== */

uint16_t ClkFont_Next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint16_t c = p[0];

    if (c == 0u)
        return 0;
    if (c >= 0xE0u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u)
    {
        c = (uint16_t)(((c & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu));
        *s += 3;
    }
    else if (c >= 0xC0u && (p[1] & 0xC0u) == 0x80u)
    {
        c = (uint16_t)(((c & 0x1Fu) << 6) | (p[1] & 0x3Fu));
        *s += 2;
    }
    else
    {
        if (c >= 0x80u)
            c = '?';                            /* not UTF-8 */
        *s += 1;
    }
    return c;
}

/* ASCII is at the start of the tables; the rest by binary search */
static int find(const CLK_FONT *f, uint16_t c)
{
    int lo = 0, hi = f->count - 1, mid;

    if (c >= f->code[0] && c - f->code[0] < f->count && f->code[c - f->code[0]] == c)
        return c - f->code[0];
    while (lo <= hi)
    {
        mid = (lo + hi) / 2;
        if (f->code[mid] == c)
            return mid;
        if (f->code[mid] < c)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

const CLK_GLYPH *ClkFont_Glyph(const CLK_FONT *f, uint16_t c)
{
    int i = find(f, c);

    if (i < 0)
        i = find(f, '?');
    return &f->glyph[i < 0 ? 0 : i];
}

int ClkFont_Width(const CLK_FONT *f, const char *s)
{
    int      w = 0;
    uint16_t c;

    while ((c = ClkFont_Next(&s)) != 0u)
        w += ClkFont_Glyph(f, c)->advance;
    return w;
}

/* ============================================================================
 * Fills and anti-aliased text on the 320 x 240 RGB565 screen
 *
 * Text (UTF-8) is composed one row at a time in a coverage line buffer, so
 * ink that overhangs its advance (f, j, J ...) is kept. Each pixel is mapped
 * through a 16-step fg/bg colour ramp and written with VGA_WritePixel().
 * ========================================================================== */

#define R5(c)  (((uint32_t)(c) >> 11) & 0x1Fu)
#define G6(c)  (((uint32_t)(c) >> 5) & 0x3Fu)
#define B5(c)  ((uint32_t)(c) & 0x1Fu)

/* Colour i/n of the way from a to b */
static uint16_t mix(uint16_t a, uint16_t b, uint32_t i, uint32_t n)
{
    uint32_t j = n - i;

    return (uint16_t)((((R5(a) * j + R5(b) * i + n / 2u) / n) << 11) |
                      (((G6(a) * j + G6(b) * i + n / 2u) / n) << 5) |
                      ((B5(a) * j + B5(b) * i + n / 2u) / n));
}

/* Coverage of one glyph row band; box columns c0..c1-1 */
static void compose_row(uint8_t *cov, const CLK_FONT *f, const char *s,
                        int pen, int row, int c0, int c1)
{
    uint16_t ch;

    memset(cov, 0, (size_t)(c1 - c0));
    while ((ch = ClkFont_Next(&s)) != 0u)
    {
        const CLK_GLYPH *g = ClkFont_Glyph(f, ch);
        const uint8_t   *src;
        int              x, i;

        src = f->data + g->offset + row * ((g->ink_w + 1) >> 1);
        x   = pen + g->ink_x;
        for (i = 0; i < g->ink_w; i++, x++)
        {
            uint8_t a = (i & 1) ? (uint8_t)(src[i >> 1] & 0x0Fu) : (uint8_t)(src[i >> 1] >> 4);

            if (a && x >= c0 && x < c1)
            {
                uint8_t *p = &cov[x - c0];
                *p = (uint8_t)(*p + a > 15 ? 15 : *p + a);
            }
        }
        pen += g->advance;
    }
}

static void draw_box(int x, int y, int w, int h, const CLK_FONT *f, const char *s,
                     uint16_t fg, uint16_t top, uint16_t bottom, CLK_ALIGN align)
{
    static uint8_t cov[VGA_WIDTH];
    uint16_t ramp[16];
    uint16_t ramp_bg = 0;
    bool     ramp_ok = false;
    int      c0 = x < 0 ? -x : 0;
    int      c1 = x + w > VGA_WIDTH ? VGA_WIDTH - x : w;
    int      r0 = y < 0 ? -y : 0;
    int      r1 = y + h > VGA_HEIGHT ? VGA_HEIGHT - y : h;
    int      pen = 0, text_top = 0, text_rows = 0;
    int      r, c;

    if (c0 >= c1 || r0 >= r1)
    {
        return;
    }
    if (f != NULL && s != NULL && *s)
    {
        int tw = ClkGfx_TextWidth(f, s);

        pen       = align == CLK_ALIGN_CENTER ? (w - tw) / 2 : align == CLK_ALIGN_RIGHT ? w - tw : 0;
        text_top  = (h - f->height) / 2;
        text_rows = f->height;
    }

    for (r = r0; r < r1; r++)
    {
        uint16_t bg   = h > 1 ? mix(top, bottom, (uint32_t)r, (uint32_t)(h - 1)) : top;
        int      base = (y + r) * VGA_WIDTH + x;
        int      gr   = r - text_top;

        if (gr < 0 || gr >= text_rows)
        {
            for (c = c0; c < c1; c++)
            {
                VGA_WritePixel((uint32_t)(base + c), bg);
            }
            continue;
        }
        if (!ramp_ok || bg != ramp_bg)
        {
            uint32_t a;

            for (a = 0; a < 16u; a++)
            {
                ramp[a] = mix(bg, fg, a, 15);
            }
            ramp_bg = bg;
            ramp_ok = true;
        }
        compose_row(cov, f, s, pen, gr, c0, c1);
        for (c = c0; c < c1; c++)
        {
            VGA_WritePixel((uint32_t)(base + c), ramp[cov[c - c0]]);
        }
    }
}

int ClkGfx_TextWidth(const CLK_FONT *f, const char *s)
{
    return ClkFont_Width(f, s);
}

void ClkGfx_Fill(int x, int y, int w, int h, uint16_t color)
{
    draw_box(x, y, w, h, NULL, NULL, 0, color, color, CLK_ALIGN_LEFT);
}

void ClkGfx_FillGradient(int x, int y, int w, int h, uint16_t top, uint16_t bottom)
{
    draw_box(x, y, w, h, NULL, NULL, 0, top, bottom, CLK_ALIGN_LEFT);
}

void ClkGfx_Frame(int x, int y, int w, int h, uint16_t color)
{
    ClkGfx_Fill(x, y, w, 1, color);
    ClkGfx_Fill(x, y + h - 1, w, 1, color);
    ClkGfx_Fill(x, y + 1, 1, h - 2, color);
    ClkGfx_Fill(x + w - 1, y + 1, 1, h - 2, color);
}

void ClkGfx_Text(int x, int y, int w, int h, const CLK_FONT *f, const char *s,
                 uint16_t fg, uint16_t bg, CLK_ALIGN align)
{
    draw_box(x, y, w, h, f, s, fg, bg, bg, align);
}

void ClkGfx_TextOnGradient(int x, int y, int w, int h, const CLK_FONT *f, const char *s,
                           uint16_t fg, uint16_t top, uint16_t bottom, CLK_ALIGN align)
{
    draw_box(x, y, w, h, f, s, fg, top, bottom, align);
}

/* ============================================================================
 * Anti-aliased 24-bit drawing for the FPGA's 640 x 480 frame
 *
 * Shapes are signed distance functions evaluated at pixel centres; the
 * distance in frame pixels gives the coverage (a one-pixel ramp, wider with
 * G24_Soft). With the 3/4 squeeze a design distance is scaled by the length
 * of its direction vector in the frame. Gradients are dithered (4 x 4 Bayer)
 * so dark ones show no bands.
 * ========================================================================== */

static uint32_t band[G24_BAND * G24_W];     /* 0x00RRGGBB */
static uint8_t  mask[G24_BAND * G24_W];     /* shape coverage, 0..255 */

static int   clip_x0, clip_x1;              /* frame columns being rendered */
static int   band_y0, band_y1;              /* frame rows of the band */
static int   dx0, dx1, dy0, dy1;            /* mask area in use; empty if dx0 >= dx1 */
static bool  wide;
static float sx = 1.0f, isx = 1.0f;         /* design x -> frame x */
static float soft = 1.0f;
static void (*yield)(void);

static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

/* ------------------------------------------------------------------ helpers */

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline float fclamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Floor of v / 256, also for negative v (the FPGA's arithmetic shift) */
static inline int asr8(int v) { return v >= 0 ? v >> 8 : -((-v + 255) >> 8); }

uint32_t G24_Mix(uint32_t a, uint32_t b, int t)
{
    int r = (int)(a >> 16 & 255u), g = (int)(a >> 8 & 255u), bl = (int)(a & 255u);

    r  += asr8(((int)(b >> 16 & 255u) - r) * t);
    g  += asr8(((int)(b >> 8 & 255u) - g) * t);
    bl += asr8(((int)(b & 255u) - bl) * t);
    return (uint32_t)(r << 16 | g << 8 | bl);
}

/* Frame box of a design box, clipped to the band; false if empty */
static bool frame_box(float x0, float y0, float x1, float y1, int *fx0, int *fy0, int *fx1, int *fy1)
{
    *fx0 = imax(clip_x0, (int)floorf(x0 * sx));
    *fx1 = imin(clip_x1, (int)ceilf(x1 * sx));
    *fy0 = imax(band_y0, (int)floorf(y0));
    *fy1 = imin(band_y1, (int)ceilf(y1));
    if (*fx0 >= *fx1 || *fy0 >= *fy1)
        return false;
    if (dx0 >= dx1)
    {
        dx0 = *fx0; dx1 = *fx1; dy0 = *fy0; dy1 = *fy1;
    }
    else
    {
        dx0 = imin(dx0, *fx0); dx1 = imax(dx1, *fx1);
        dy0 = imin(dy0, *fy0); dy1 = imax(dy1, *fy1);
    }
    return true;
}

static inline uint8_t *mask_at(int x, int y) { return &mask[(y - band_y0) * G24_W + x]; }

/* Coverage of a pixel at frame distance d (negative inside) */
static inline int cover(float d)
{
    float c = 0.5f - d / soft;

    return c <= 0.0f ? 0 : c >= 1.0f ? 255 : (int)(c * 255.0f + 0.5f);
}

static inline void add(uint8_t *m, int c)
{
    if (c > *m)
        *m = (uint8_t)c;
}

/* Frame distance from a design distance d along the design direction (ux, uy) */
static inline float to_frame(float d, float ux, float uy, float len)
{
    if (!wide || len <= 0.0f)
        return d;
    return d * sqrtf(ux * ux * (sx * sx) + uy * uy) / len;
}

/* ------------------------------------------------------------------ render */

void G24_SetYield(void (*fn)(void))
{
    yield = fn;
}

bool G24_Render(int x, int y, int w, int h, bool wide_, G24_DRAW draw, const void *ctx, G24_SINK sink)
{
    int yy;

    wide = wide_;
    sx = wide ? 0.75f : 1.0f;
    isx = 1.0f / sx;
    clip_x0 = imax(0, x);
    clip_x1 = imin(G24_W, x + w);
    for (yy = y; yy < y + h; yy += G24_BAND)
    {
        band_y0 = yy;
        band_y1 = imin(yy + G24_BAND, y + h);
        memset(mask, 0, sizeof mask);
        dx0 = dx1 = 0;
        soft = 1.0f;
        draw(ctx);
        if (!sink(clip_x0, band_y0, clip_x1 - clip_x0, band_y1 - band_y0, &band[clip_x0], G24_W))
            return false;
        if (yield)
            yield();
    }
    return true;
}

bool  G24_Wide(void)            { return wide; }
float G24_DesignWidth(void)     { return G24_W * isx; }
float G24_ToDesign(int frame_x) { return (float)frame_x * isx; }

void G24_Soft(float px)
{
    soft = px < 0.25f ? 0.25f : px;
}

/* ------------------------------------------------------------------ backgrounds */

void G24_Gradient(uint32_t top, uint32_t bottom, float y0, float y1)
{
    int x, y;
    float span = (y1 > y0) ? y1 - y0 : 1.0f;

    for (y = band_y0; y < band_y1; y++)
    {
        /* 8.8 fixed point per channel, dithered */
        float t = fclamp(((float)y + 0.5f - y0) / span, 0.0f, 1.0f);
        int r = (int)(((top >> 16 & 255u) + t * ((float)(bottom >> 16 & 255u) - (float)(top >> 16 & 255u))) * 256.0f);
        int g = (int)(((top >> 8 & 255u) + t * ((float)(bottom >> 8 & 255u) - (float)(top >> 8 & 255u))) * 256.0f);
        int b = (int)(((top & 255u) + t * ((float)(bottom & 255u) - (float)(top & 255u))) * 256.0f);
        uint32_t *p = &band[(y - band_y0) * G24_W];

        for (x = clip_x0; x < clip_x1; x++)
        {
            int k = bayer[y & 3][x & 3] * 16 + 8;

            p[x] = (uint32_t)(imin(255, (r + k) >> 8) << 16 | imin(255, (g + k) >> 8) << 8 | imin(255, (b + k) >> 8));
        }
    }
}

void G24_ClockBackground(void)
{
    int x, y;

    for (y = band_y0; y < band_y1; y++)
    {
        uint32_t c = G24_Mix(0xFFFFFFu, 0xE9EEF3u, imin((y * 137) >> 8, 256));
        uint32_t *p = &band[(y - band_y0) * G24_W];

        for (x = clip_x0; x < clip_x1; x++)
            p[x] = c;
    }
}

/* ------------------------------------------------------------------ shapes */

static void disc(float cx, float cy, float r, bool cut)
{
    float m = 0.5f * soft * isx + 0.01f;
    float ro = r + m, ri = r - m;
    float ro2 = ro * ro, ri2 = ri > 0.0f ? ri * ri : -1.0f;
    int x0, y0, x1, y1, x, y;

    if (r <= 0.0f || !frame_box(cx - ro, cy - ro, cx + ro, cy + ro, &x0, &y0, &x1, &y1))
        return;
    for (y = y0; y < y1; y++)
    {
        float dy = (float)y + 0.5f - cy;
        uint8_t *m8 = mask_at(0, y);

        for (x = x0; x < x1; x++)
        {
            float dx = ((float)x + 0.5f) * isx - cx;
            float q = dx * dx + dy * dy;
            int c;

            if (q >= ro2)
                continue;
            if (q <= ri2)
                c = 255;
            else
            {
                float len = sqrtf(q);
                c = cover(to_frame(len - r, dx, dy, len));
            }
            if (cut)
                m8[x] = (uint8_t)imin(m8[x], 255 - c);
            else
                add(&m8[x], c);
        }
    }
}

void G24_Circle(float cx, float cy, float r) { disc(cx, cy, r, false); }
void G24_Cut(float cx, float cy, float r)    { disc(cx, cy, r, true); }

void G24_Ring(float cx, float cy, float r, float w)
{
    float hw = 0.5f * w, m = 0.5f * soft * isx + 0.01f;
    float ro = r + hw + m, ri = r - hw - m;
    float ro2 = ro * ro, ri2 = ri > 0.0f ? ri * ri : -1.0f;
    int x0, y0, x1, y1, x, y;

    if (!frame_box(cx - ro, cy - ro, cx + ro, cy + ro, &x0, &y0, &x1, &y1))
        return;
    for (y = y0; y < y1; y++)
    {
        float dy = (float)y + 0.5f - cy;
        uint8_t *m8 = mask_at(0, y);

        for (x = x0; x < x1; x++)
        {
            float dx = ((float)x + 0.5f) * isx - cx;
            float q = dx * dx + dy * dy, len;

            if (q >= ro2 || q <= ri2)
                continue;
            len = sqrtf(q);
            add(&m8[x], cover(to_frame(fabsf(len - r) - hw, dx, dy, len)));
        }
    }
}

void G24_Line(float ax, float ay, float bx, float by, float w)
{
    float hw = 0.5f * w, m = 0.5f * soft * isx + 0.01f;
    float ex = bx - ax, ey = by - ay, l2 = ex * ex + ey * ey;
    float inv = l2 > 0.0f ? 1.0f / l2 : 0.0f;
    int x0, y0, x1, y1, x, y;

    if (!frame_box(fminf(ax, bx) - hw - m, fminf(ay, by) - hw - m, fmaxf(ax, bx) + hw + m,
                   fmaxf(ay, by) + hw + m, &x0, &y0, &x1, &y1))
        return;
    for (y = y0; y < y1; y++)
    {
        float py = (float)y + 0.5f - ay;
        uint8_t *m8 = mask_at(0, y);

        for (x = x0; x < x1; x++)
        {
            float px = ((float)x + 0.5f) * isx - ax;
            float t = fclamp((px * ex + py * ey) * inv, 0.0f, 1.0f);
            float vx = px - t * ex, vy = py - t * ey;
            float q = vx * vx + vy * vy, len;

            if (q >= (hw + m) * (hw + m))
                continue;
            len = sqrtf(q);
            add(&m8[x], cover(to_frame(len - hw, vx, vy, len)));
        }
    }
}

void G24_RRect(float x, float y, float w, float h, float r)
{
    float m = 0.5f * soft * isx + 0.01f;
    float hx = 0.5f * w, hy = 0.5f * h, cx = x + hx, cy = y + hy;
    int x0, y0, x1, y1, px, py;

    r = fminf(r, fminf(hx, hy));
    if (w <= 0.0f || h <= 0.0f || !frame_box(x - m, y - m, x + w + m, y + h + m, &x0, &y0, &x1, &y1))
        return;
    for (py = y0; py < y1; py++)
    {
        float qy = fabsf((float)py + 0.5f - cy) - (hy - r);
        uint8_t *m8 = mask_at(0, py);

        for (px = x0; px < x1; px++)
        {
            float qx = fabsf(((float)px + 0.5f) * isx - cx) - (hx - r);
            float d;

            if (qx > 0.0f && qy > 0.0f)
            {
                float len = sqrtf(qx * qx + qy * qy);
                d = to_frame(len - r, qx, qy, len);
            }
            else if (qx > qy)
                d = (qx - r) * sx;
            else
                d = qy - r;
            add(&m8[px], cover(d));
        }
    }
}

void G24_Poly(const float *xy, int n)
{
    float nx[8], ny[8], c[8];
    float area = 0.0f, m = 0.5f * soft + 0.01f;
    float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
    int i, x0, y0, x1, y1, x, y;

    if (n < 3 || n > 8)
        return;
    for (i = 0; i < n; i++)
    {
        int j = (i + 1) % n;

        area += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
        bx0 = fminf(bx0, xy[2 * i]); bx1 = fmaxf(bx1, xy[2 * i]);
        by0 = fminf(by0, xy[2 * i + 1]); by1 = fmaxf(by1, xy[2 * i + 1]);
    }
    for (i = 0; i < n; i++)                 /* outward unit normals, in the frame */
    {
        int j = (i + 1) % n;
        float ex = (xy[2 * j] - xy[2 * i]) * sx, ey = xy[2 * j + 1] - xy[2 * i + 1];
        float len = sqrtf(ex * ex + ey * ey);

        if (len <= 0.0f)
            len = 1.0f;
        nx[i] = (area > 0.0f ? ey : -ey) / len;
        ny[i] = (area > 0.0f ? -ex : ex) / len;
        c[i] = nx[i] * xy[2 * i] * sx + ny[i] * xy[2 * i + 1];
    }
    if (!frame_box(bx0 - m * isx, by0 - m, bx1 + m * isx, by1 + m, &x0, &y0, &x1, &y1))
        return;
    for (y = y0; y < y1; y++)
    {
        float fy = (float)y + 0.5f;
        uint8_t *m8 = mask_at(0, y);

        for (x = x0; x < x1; x++)
        {
            float fx = (float)x + 0.5f, d = -1e9f;

            for (i = 0; i < n; i++)
                d = fmaxf(d, nx[i] * fx + ny[i] * fy - c[i]);
            add(&m8[x], cover(d));
        }
    }
}

void G24_Area(const float *xs, const float *ys, int n, float base)
{
    float top = base, bottom = base;
    int i, k = 0, x0, y0, x1, y1, x, y;

    if (n < 2)
        return;
    for (i = 0; i < n; i++)
    {
        top = fminf(top, ys[i]);
        bottom = fmaxf(bottom, ys[i]);
    }
    if (!frame_box(xs[0], top, xs[n - 1], bottom, &x0, &y0, &x1, &y1))
        return;
    for (x = x0; x < x1; x++)
    {
        float fx = ((float)x + 0.5f) * isx, t, yc, a, b;

        if (fx < xs[0] || fx > xs[n - 1])
            continue;
        while (k < n - 2 && fx > xs[k + 1])
            k++;
        t = (xs[k + 1] > xs[k]) ? (fx - xs[k]) / (xs[k + 1] - xs[k]) : 0.0f;
        yc = ys[k] + t * (ys[k + 1] - ys[k]);
        a = fminf(yc, base);
        b = fmaxf(yc, base);
        for (y = y0; y < y1; y++)
        {
            float cov = fminf((float)y + 1.0f, b) - fmaxf((float)y, a);

            if (cov > 0.0f)
                add(mask_at(x, y), cov >= 1.0f ? 255 : (int)(cov * 255.0f + 0.5f));
        }
    }
}

/* ------------------------------------------------------------------ text */

const CLK_FONT *G24_Font(int font)
{
    return font24[font][wide ? 1 : 0];
}

float G24_TextWidth(int font, const char *s)
{
    return (float)ClkFont_Width(G24_Font(font), s) * isx;
}

void G24_Text(float x, float y, int font, const char *s, G24_ALIGN align)
{
    const CLK_FONT *f = G24_Font(font);
    int w = ClkFont_Width(f, s);
    int pen = (int)floorf(x * sx + 0.5f) - (align == G24_CENTER ? w / 2 : align == G24_RIGHT ? w : 0);
    int top = (int)floorf(y + 0.5f) - f->baseline;
    int r0 = imax(band_y0, top), r1 = imin(band_y1, top + f->height);
    uint16_t ch;
    int fx0, fy0, fx1, fy1;

    if (r0 >= r1 || !frame_box((float)pen * isx, (float)r0, (float)(pen + w + 2 * f->height) * isx,
                               (float)r1, &fx0, &fy0, &fx1, &fy1))
        return;
    while ((ch = ClkFont_Next(&s)) != 0u)
    {
        const CLK_GLYPH *g = ClkFont_Glyph(f, ch);
        int gx = pen + g->ink_x, row_bytes = (g->ink_w + 1) >> 1, r, c;

        if (g->ink_w && gx < clip_x1 && gx + g->ink_w > clip_x0)
        {
            for (r = r0; r < r1; r++)
            {
                const uint8_t *src = f->data + g->offset + (uint32_t)((r - top) * row_bytes);
                uint8_t *m8 = mask_at(0, r);

                for (c = 0; c < g->ink_w; c++)
                {
                    int v = (c & 1) ? (src[c >> 1] & 15) : (src[c >> 1] >> 4);
                    int px = gx + c;

                    if (v && px >= clip_x0 && px < clip_x1)
                    {
                        add(&m8[px], v * 17);
                        dx0 = imin(dx0, px);
                        dx1 = imax(dx1, px + 1);
                    }
                }
            }
        }
        pen += g->advance;
    }
}

/* ------------------------------------------------------------------ paint */

/* Paints the mask: colour top..bottom and alpha a0..a1 from row y0 to row y1 */
static void paint(uint32_t top, uint32_t bottom, int a0, int a1, float y0, float y1)
{
    int x, y;

    if (dx0 >= dx1)
        return;
    for (y = dy0; y < dy1; y++)
    {
        uint8_t  *m8 = mask_at(0, y);
        uint32_t *p = &band[(y - band_y0) * G24_W];
        float     t = (y1 > y0) ? fclamp(((float)y + 0.5f - y0) / (y1 - y0), 0.0f, 1.0f) : 0.0f;
        uint32_t  col = (top == bottom) ? top : G24_Mix(top, bottom, (int)(t * 256.0f));
        int       alpha = a0 + (int)((float)(a1 - a0) * t + 0.5f);
        int       cr = (int)(col >> 16 & 255u), cg = (int)(col >> 8 & 255u), cb = (int)(col & 255u);

        for (x = dx0; x < dx1; x++)
        {
            int a = m8[x], r, g, b;
            uint32_t c;

            if (!a)
                continue;
            m8[x] = 0;
            a = (a * alpha + 127) / 255;
            a += a >> 7;                        /* 0..256 */
            c = p[x];
            r = (int)(c >> 16 & 255u); g = (int)(c >> 8 & 255u); b = (int)(c & 255u);
            r += ((cr - r) * a) >> 8;
            g += ((cg - g) * a) >> 8;
            b += ((cb - b) * a) >> 8;
            p[x] = (uint32_t)(r << 16 | g << 8 | b);
        }
    }
    dx0 = dx1 = 0;
}

void G24_Fill(uint32_t rgb, uint8_t alpha)
{
    paint(rgb, rgb, alpha, alpha, 0.0f, 0.0f);
}

void G24_FillV(uint32_t top, uint32_t bottom, float y0, float y1, uint8_t alpha)
{
    paint(top, bottom, alpha, alpha, y0, y1);
}

void G24_FillFade(uint32_t rgb, uint8_t a0, uint8_t a1, float y0, float y1)
{
    paint(rgb, rgb, a0, a1, y0, y1);
}
