/* CID 1280x480 map + HUD. Land/water black+lightness; accent #ff5d00. */

#include "speeduntrap_ui.h"
#include "radar_fonts.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) >> 3) & 0x1F)))

#define HUD_X 28
#define HUD_TITLE_PX 22
#define HUD_LAB_PX 14
#define HUD_UNIT_PX 17
#define HUD_MLAB_PX 12
#define HUD_MVAL_PX 15
#define HUD_FOOT_PX 11
#define HUD_LCD_LG 48
#define HUD_LCD_SM 38
#define HUD_GAP 16
#define HUD_AFTER 12
#define HUD_START_Y 38
#define HUD_FOOT_Y 456
#define HUD_PANEL_A 184 /* 0.72 * 255, same as web HUD.bg */

static uint16_t *g_fb;
static int g_w, g_h;
static double g_lat, g_lon, g_hdg;
static int g_have_hdg;
static double g_meters = 1600.0;
static double g_meters_tgt = 1600.0;
static int g_hairline;
#define METERS_MIN 400.0
#define METERS_MAX 8000.0
#define ATLAS_W 2560
#define ATLAS_H 960
#define ATLAS_PAINT_MAX 32
#define FAR_MPP 3.125
#define NEAR_MPP 0.8

typedef struct {
    uint16_t *px;
    int w, h;
    double mpp, lat, lon;
    int hairline;
    int npaint;
    int ptx[ATLAS_PAINT_MAX];
    int pty[ATLAS_PAINT_MAX];
} Atlas;

static Atlas g_far, g_near;
static int g_zoom_lock, g_zoom_ox, g_zoom_oy;
static Atlas *g_zoom_from;

static const uint16_t COL_LAND = RGB565(40, 40, 40);
static const uint16_t COL_PANEL = RGB565(16, 12, 10);
static const uint16_t COL_WATER = RGB565(22, 22, 22);
static const uint16_t COL_LO = RGB565(74, 74, 74);
static const uint16_t COL_AR = RGB565(96, 96, 96);
static const uint16_t COL_HW = RGB565(255, 93, 0); /* #ff5d00 */
static const uint16_t COL_CASE = RGB565(0, 0, 0);
static const uint16_t COL_HOT = RGB565(255, 93, 0);
static const uint16_t COL_GREY = RGB565(176, 176, 176);
static const uint16_t COL_GHOST = RGB565(69, 32, 12); /* #45200c */
static const uint16_t COL_CAR = RGB565(255, 93, 0);
static const uint16_t COL_CAR_EDGE = RGB565(0, 0, 0);
static const uint16_t COL_PIN = RGB565(200, 72, 0);
static const uint16_t COL_RING = RGB565(64, 64, 64);

static void plot(int x, int y, uint16_t c)
{
    if ((unsigned)x >= (unsigned)g_w || (unsigned)y >= (unsigned)g_h)
        return;
    g_fb[y * g_w + x] = c;
}

static uint16_t mix565(uint16_t dst, uint16_t src, unsigned a)
{
    unsigned ia, dr, dg, db, sr, sg, sb;

    if (a >= 255)
        return src;
    if (a == 0)
        return dst;
    ia = 255 - a;
    dr = (dst >> 11) & 31;
    dg = (dst >> 5) & 63;
    db = dst & 31;
    sr = (src >> 11) & 31;
    sg = (src >> 5) & 63;
    sb = src & 31;
    dr = (dr * ia + sr * a) / 255;
    dg = (dg * ia + sg * a) / 255;
    db = (db * ia + sb * a) / 255;
    return (uint16_t)((dr << 11) | (dg << 5) | db);
}

static void plot_a(int x, int y, uint16_t c, unsigned a)
{
    if ((unsigned)x >= (unsigned)g_w || (unsigned)y >= (unsigned)g_h || a == 0)
        return;
    g_fb[y * g_w + x] = mix565(g_fb[y * g_w + x], c, a);
}

static void fill_rect(int x, int y, int w, int h, uint16_t c)
{
    int i, j;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_w) w = g_w - x;
    if (y + h > g_h) h = g_h - y;
    if (w <= 0 || h <= 0)
        return;
    for (j = 0; j < h; j++) {
        uint16_t *row = g_fb + (y + j) * g_w + x;
        for (i = 0; i < w; i++)
            row[i] = c;
    }
}

static int seg_skip(int x0, int y0, int x1, int y1)
{
    int xmin = x0 < x1 ? x0 : x1;
    int xmax = x0 > x1 ? x0 : x1;
    int ymin = y0 < y1 ? y0 : y1;
    int ymax = y0 > y1 ? y0 : y1;

    if (xmax < -4 || xmin > g_w + 4 || ymax < -4 || ymin > g_h + 4)
        return 1;
    if (xmax - xmin > g_w * 2 || ymax - ymin > g_h * 2)
        return 1;
    return 0;
}

static int clip_t(double *t0, double *t1, double p, double q)
{
    double r;
    if (p == 0.0)
        return q >= 0.0;
    r = q / p;
    if (p < 0.0) {
        if (r > *t1)
            return 0;
        if (r > *t0)
            *t0 = r;
    } else {
        if (r < *t0)
            return 0;
        if (r < *t1)
            *t1 = r;
    }
    return 1;
}

static int clip_line(int *x0, int *y0, int *x1, int *y1)
{
    double dx = (double)(*x1 - *x0);
    double dy = (double)(*y1 - *y0);
    double t0 = 0.0, t1 = 1.0;

    if (!clip_t(&t0, &t1, -dx, (double)*x0))
        return 0;
    if (!clip_t(&t0, &t1, dx, (double)(g_w - 1 - *x0)))
        return 0;
    if (!clip_t(&t0, &t1, -dy, (double)*y0))
        return 0;
    if (!clip_t(&t0, &t1, dy, (double)(g_h - 1 - *y0)))
        return 0;
    if (t1 < 1.0) {
        *x1 = *x0 + (int)(t1 * dx);
        *y1 = *y0 + (int)(t1 * dy);
    }
    if (t0 > 0.0) {
        *x0 = *x0 + (int)(t0 * dx);
        *y0 = *y0 + (int)(t0 * dy);
    }
    return 1;
}

static void plot_cov(int x, int y, uint16_t c, double cov)
{
    int a;

    if (cov <= 0.0)
        return;
    if (cov >= 1.0) {
        plot_a(x, y, c, 255);
        return;
    }
    a = (int)(cov * 255.0 + 0.5);
    if (a > 0)
        plot_a(x, y, c, (unsigned)a);
}

static double cover1d(int i, double lo, double hi)
{
    double a = (double)i;
    double b = a + 1.0;
    double s = lo > a ? lo : a;
    double e = hi < b ? hi : b;
    double v = e - s;

    if (v <= 0.0)
        return 0.0;
    return v > 1.0 ? 1.0 : v;
}

static void fill_disk_r(double cx, double cy, double rad, uint16_t c)
{
    int x, y, x0, x1, y0, y1;

    if (rad < 0.25)
        rad = 0.25;
    x0 = (int)floor(cx - rad - 1.0);
    x1 = (int)ceil(cx + rad + 1.0);
    y0 = (int)floor(cy - rad - 1.0);
    y1 = (int)ceil(cy + rad + 1.0);
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            double dx = (x + 0.5) - cx;
            double dy = (y + 0.5) - cy;
            double d = sqrt(dx * dx + dy * dy);
            double cov = rad + 0.5 - d;
            if (cov > 1.0)
                cov = 1.0;
            plot_cov(x, y, c, cov);
        }
    }
}

static void line_aa_w(int x0, int y0, int x1, int y1, uint16_t c, double w)
{
    int steep, x, capx0, capy0, capx1, capy1;
    double dx, dy, grad, y, half;

    if (w < 1.0)
        w = 1.0;
    if (!clip_line(&x0, &y0, &x1, &y1))
        return;
    capx0 = x0;
    capy0 = y0;
    capx1 = x1;
    capy1 = y1;
    steep = abs(y1 - y0) > abs(x1 - x0);
    if (steep) {
        int t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        int t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    dx = (double)(x1 - x0);
    dy = (double)(y1 - y0);
    grad = dx == 0.0 ? 0.0 : dy / dx;
    y = (double)y0;
    half = w * 0.5;
    for (x = x0; x <= x1; x++) {
        double yb = y - half;
        double yt = y + half;
        int yi0 = (int)floor(yb);
        int yi1 = (int)ceil(yt);
        int yi;
        for (yi = yi0; yi <= yi1; yi++) {
            double cov = cover1d(yi, yb, yt);
            if (steep)
                plot_cov(yi, x, c, cov);
            else
                plot_cov(x, yi, c, cov);
        }
        y += grad;
    }
    if (w >= 1.5) {
        fill_disk_r((double)capx0, (double)capy0, half, c);
        fill_disk_r((double)capx1, (double)capy1, half, c);
    }
}

static void line(int x0, int y0, int x1, int y1, uint16_t c)
{
    line_aa_w(x0, y0, x1, y1, c, 1.0);
}

static void line_w(int x0, int y0, int x1, int y1, uint16_t c, int w)
{
    line_aa_w(x0, y0, x1, y1, c, w < 1 ? 1.0 : (double)w);
}

static void merc(double lat, double lon, double *x, double *y)
{
    double s = sin(lat * M_PI / 180.0);
    *x = (lon + 180.0) / 360.0;
    *y = 0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * M_PI);
}

static void to_screen(double lat, double lon, int *px, int *py)
{
    double cx, cy, x, y, mpp, mperx, latr;

    merc(g_lat, g_lon, &cx, &cy);
    merc(lat, lon, &x, &y);
    mpp = g_meters / (double)g_w;
    latr = g_lat * M_PI / 180.0;
    mperx = 40075016.686 * cos(latr);
    *px = (int)(g_w / 2.0 + ((x - cx) * mperx) / mpp);
    *py = (int)(g_h / 2.0 + ((y - cy) * 40075016.686) / mpp);
}

static void blit_glyph(int x, int y, const RadarGlyph *g, uint16_t c)
{
    int i, j;

    if (!g || !g->bits || !g->w || !g->h)
        return;
    x += g->xoff;
    y += g->yoff;
    for (j = 0; j < (int)g->h; j++) {
        const unsigned char *row = g->bits + j * g->w;
        for (i = 0; i < (int)g->w; i++) {
            unsigned a = row[i];
            if (a)
                plot_a(x + i, y + j, c, a);
        }
    }
}

static int dseg_ix(int ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch == '~')
        return 10;
    return -1;
}

static int lcd_cell(const RadarGlyph *set)
{
    return (set[10].adv * 104 + 50) / 100;
}

static int draw_lcd(int x, int y, const char *text, int cells,
                    const RadarGlyph *set, uint16_t color)
{
    int cell = lcd_cell(set);
    int n, start, i;

    n = (int)strlen(text ? text : "");
    start = cells - n;
    if (start < 0)
        start = 0;
    for (i = 0; i < cells; i++) {
        int cx = x + i * cell;
        int ix;

        blit_glyph(cx, y, &set[10], COL_GHOST);
        if (i >= start) {
            ix = dseg_ix((unsigned char)text[i - start]);
            if (ix >= 0 && ix <= 9)
                blit_glyph(cx, y, &set[ix], color);
        }
    }
    return cells * cell;
}

static const RadarGlyph *mich_at(const RadarGlyph *set, int ch)
{
    if (ch < 32 || ch > 126)
        return 0;
    return &set[ch - 32];
}

static int track_em(int px, int hundredths)
{
    return (px * hundredths + 50) / 100;
}

static int measure_label(const RadarGlyph *set, const char *s, int tracking)
{
    int w = 0, n = 0;

    for (; s && *s; s++) {
        const RadarGlyph *g = mich_at(set, (unsigned char)*s);
        w += g ? g->adv : set[0].adv;
        n++;
    }
    if (n > 1)
        w += tracking * (n - 1);
    return w;
}

static int draw_label(int x, int y, const char *s, const RadarGlyph *set,
                      uint16_t c, int tracking)
{
    int cx = x;

    for (; s && *s; s++) {
        const RadarGlyph *g = mich_at(set, (unsigned char)*s);
        if (g)
            blit_glyph(cx, y, g, c);
        cx += g ? g->adv : set[0].adv;
        if (s[1])
            cx += tracking;
    }
    return cx - x;
}

typedef struct {
    int dummy;
} DrawCtx;

static uint32_t rd_u16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static int32_t rd_i32(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)v;
}

static void draw_tile(const uint8_t *data, uint32_t len, void *ctx)
{
    uint32_t n, i, o = 2;
    int pass;

    (void)ctx;
    if (len < 2)
        return;
    n = rd_u16(data);
    /* No black casing — it baked a contour that survived every zoom. */
    for (pass = 1; pass < 2; pass++) {
        o = 2;
        for (i = 0; i < n && o + 3 <= len; i++) {
            uint8_t kind = data[o];
            uint32_t npts = rd_u16(data + o + 1);
            uint32_t need = 3 + npts * 8;
            uint32_t p, k;
            int x0, y0, x1, y1;
            uint16_t col;
            int wid;

            if (o + need > len)
                break;
            if (kind <= 2) {
                col = kind == 2 ? COL_HW : (kind == 1 ? COL_AR : COL_LO);
                if (g_hairline)
                    wid = kind >= 1 ? 2 : 1;
                else
                    wid = kind == 2 ? 3 : (kind == 1 ? 2 : 1);
            } else {
                col = COL_WATER;
                wid = 1;
            }
            if (pass == 0 && kind <= 2) {
                col = COL_CASE;
                wid += 1;
            } else if (pass == 0) {
                o += need;
                continue;
            }
            for (k = 1; k < npts; k++) {
                p = o + 3 + (k - 1) * 8;
                to_screen(rd_i32(data + p + 4) / 1e6, rd_i32(data + p) / 1e6, &x0, &y0);
                to_screen(rd_i32(data + p + 12) / 1e6, rd_i32(data + p + 8) / 1e6, &x1, &y1);
                if (seg_skip(x0, y0, x1, y1))
                    continue;
                if (wid <= 1)
                    line(x0, y0, x1, y1, col);
                else
                    line_w(x0, y0, x1, y1, col, wid);
            }
            o += need;
        }
    }
}

#define GEO_MAX 32

typedef struct {
    int tx, ty;
    int nseg;
    int32_t emin, emax, nmin, nmax;
    int32_t *xy;
    uint8_t *kind;
} GeoTile;

static GeoTile g_geo[GEO_MAX];
static int g_ngeo;
static int g_geo_set;
static int g_geo_logn = -1;
static double g_geo_olat, g_geo_olon, g_geo_coslat;

static void geo_ll_cm(double lat, double lon, int32_t *e, int32_t *n)
{
    *e = (int32_t)((lon - g_geo_olon) * (11132000.0 * g_geo_coslat));
    *n = (int32_t)((lat - g_geo_olat) * 11132000.0);
}

static void geo_clear_one(GeoTile *g)
{
    free(g->xy);
    free(g->kind);
    memset(g, 0, sizeof(*g));
}

static void geo_clear_all(void)
{
    int i;

    for (i = 0; i < GEO_MAX; i++)
        geo_clear_one(&g_geo[i]);
    g_ngeo = 0;
}

static void geo_origin(double lat, double lon)
{
    g_geo_olat = lat;
    g_geo_olon = lon;
    g_geo_coslat = cos(lat * M_PI / 180.0);
    g_geo_set = 1;
}

static int geo_bake(GeoTile *g, int tx, int ty, const uint8_t *data, uint32_t len)
{
    uint32_t n, i, o, npts, need, k, p;
    int nseg = 0, s;
    int32_t e0, n0, e1, n1;

    geo_clear_one(g);
    g->tx = tx;
    g->ty = ty;
    g->emin =  2147483647;
    g->emax = -2147483647;
    g->nmin =  2147483647;
    g->nmax = -2147483647;
    if (!data || len < 2)
        return 0;
    n = rd_u16(data);
    o = 2;
    for (i = 0; i < n && o + 3 <= len; i++) {
        npts = rd_u16(data + o + 1);
        need = 3 + npts * 8;
        if (o + need > len)
            break;
        if (npts >= 2) {
            if (nseg > 80000 - (int)(npts - 1))
                break;
            nseg += (int)(npts - 1);
        }
        o += need;
    }
    if (nseg <= 0)
        return 0;
    g->xy = (int32_t *)malloc((size_t)nseg * 4u * sizeof(int32_t));
    g->kind = (uint8_t *)malloc((size_t)nseg);
    if (!g->xy || !g->kind) {
        geo_clear_one(g);
        return 0;
    }
    o = 2;
    s = 0;
    for (i = 0; i < n && o + 3 <= len; i++) {
        uint8_t kind = data[o];
        npts = rd_u16(data + o + 1);
        need = 3 + npts * 8;
        if (o + need > len)
            break;
        for (k = 1; k < npts && s < nseg; k++) {
            p = o + 3 + (k - 1) * 8;
            geo_ll_cm(rd_i32(data + p + 4) / 1e6, rd_i32(data + p) / 1e6, &e0, &n0);
            geo_ll_cm(rd_i32(data + p + 12) / 1e6, rd_i32(data + p + 8) / 1e6, &e1, &n1);
            g->xy[s * 4 + 0] = e0;
            g->xy[s * 4 + 1] = n0;
            g->xy[s * 4 + 2] = e1;
            g->xy[s * 4 + 3] = n1;
            g->kind[s] = kind;
            if (e0 < g->emin) g->emin = e0;
            if (e1 < g->emin) g->emin = e1;
            if (e0 > g->emax) g->emax = e0;
            if (e1 > g->emax) g->emax = e1;
            if (n0 < g->nmin) g->nmin = n0;
            if (n1 < g->nmin) g->nmin = n1;
            if (n0 > g->nmax) g->nmax = n0;
            if (n1 > g->nmax) g->nmax = n1;
            s++;
        }
        o += need;
    }
    g->nseg = s;
    return 1;
}

static void geo_sync(void)
{
    int i, n, tx, ty, gi, nused = 0, segs = 0;
    const uint8_t *data;
    uint32_t len;
    int32_t e, ncm;
    int used[GEO_MAX];

    if (!g_geo_set)
        geo_origin(g_lat, g_lon);
    else {
        geo_ll_cm(g_lat, g_lon, &e, &ncm);
        if (e > 2000000 || e < -2000000 || ncm > 2000000 || ncm < -2000000) {
            geo_clear_all();
            geo_origin(g_lat, g_lon);
        }
    }

    memset(used, 0, sizeof(used));
    n = speeduntrap_cache_n();
    for (i = 0; i < n; i++) {
        int have = 0, empty = -1;
        if (!speeduntrap_cache_slot(i, &tx, &ty, &data, &len) || !data)
            continue;
        for (gi = 0; gi < GEO_MAX; gi++) {
            if (g_geo[gi].xy && g_geo[gi].tx == tx && g_geo[gi].ty == ty) {
                used[gi] = 1;
                have = 1;
                break;
            }
            if (empty < 0 && !g_geo[gi].xy)
                empty = gi;
        }
        if (have)
            continue;
        if (empty < 0)
            continue;
        if (geo_bake(&g_geo[empty], tx, ty, data, len))
            used[empty] = 1;
    }
    for (gi = 0; gi < GEO_MAX; gi++) {
        if (g_geo[gi].xy && !used[gi])
            geo_clear_one(&g_geo[gi]);
        if (g_geo[gi].xy) {
            nused++;
            segs += g_geo[gi].nseg;
        }
    }
    g_ngeo = nused;
    if (nused != g_geo_logn) {
        g_geo_logn = nused;
        printf("map: vectors %d tiles %d segs (scale in RAM)\n", nused, segs);
    }
}

static void geo_draw(void)
{
    int i, s, x0, y0, x1, y1;
    int32_t ce, cn, he, hn;
    int64_t sc;
    uint8_t kind;
    uint16_t col;
    const int32_t *xy;
    GeoTile *g;

    geo_ll_cm(g_lat, g_lon, &ce, &cn);
    sc = (int64_t)((g_w * 65536.0) / (g_meters * 100.0));
    if (sc < 1)
        sc = 1;
    he = (int32_t)(g_meters * 70.0);
    hn = (int32_t)(g_meters * 70.0 * (double)g_h / (double)g_w);
    for (i = 0; i < GEO_MAX; i++) {
        g = &g_geo[i];
        xy = g->xy;
        if (!xy)
            continue;
        if (g->emax < ce - he || g->emin > ce + he ||
            g->nmax < cn - hn || g->nmin > cn + hn)
            continue;
        for (s = 0; s < g->nseg; s++) {
            kind = g->kind[s];
            x0 = g_w / 2 + (int)(((int64_t)(xy[s * 4 + 0] - ce) * sc) >> 16);
            y0 = g_h / 2 - (int)(((int64_t)(xy[s * 4 + 1] - cn) * sc) >> 16);
            x1 = g_w / 2 + (int)(((int64_t)(xy[s * 4 + 2] - ce) * sc) >> 16);
            y1 = g_h / 2 - (int)(((int64_t)(xy[s * 4 + 3] - cn) * sc) >> 16);
            if (seg_skip(x0, y0, x1, y1))
                continue;
            if (kind <= 2)
                col = kind == 2 ? COL_HW : (kind == 1 ? COL_AR : COL_LO);
            else
                col = COL_WATER;
            line(x0, y0, x1, y1, col);
        }
    }
}

static void shade_panel(int w)
{
    int x, y;

    if (w > g_w)
        w = g_w;
    if (w < 1)
        return;
    for (y = 0; y < g_h; y++) {
        uint16_t *row = g_fb + y * g_w;
        for (x = 0; x < w; x++)
            row[x] = mix565(row[x], COL_PANEL, HUD_PANEL_A);
    }
}

static void fill_disk(int cx, int cy, int rad, uint16_t c)
{
    fill_disk_r((double)cx, (double)cy, rad < 1 ? 1.0 : (double)rad, c);
}

static void draw_hud(const RadarPoint *p, double dist, double speed)
{
    char digits[16];
    const char *via = (p && p->via[0] && p->via[0] != '-') ? p->via : "-";
    const char *brand = (p && p->fab[0] && p->fab[0] != '-') ? p->fab : "-";
    const char *model = (p && p->model[0] && p->model[0] != '-') ? p->model : "-";
    const char *footer = "MENU hide    OPTION x3 show";
    int x = HUD_X;
    int y = HUD_START_Y;
    int panel_w, lcd_w, unit_y;
    int tr_title = track_em(HUD_TITLE_PX, 10);
    int tr_lab = track_em(HUD_LAB_PX, 16);
    int tr_lab_tight = track_em(HUD_LAB_PX, 10);
    int tr_unit = track_em(HUD_UNIT_PX, 8);
    int tr_mlab = track_em(HUD_MLAB_PX, 16);
    int tr_mval = track_em(HUD_MVAL_PX, 8);
    int tr_foot = track_em(HUD_FOOT_PX, 12);

    panel_w = x + measure_label(mich_foot, footer, tr_foot) + x;
    shade_panel(panel_w);

    draw_label(x, y, "SPEED TRAP", mich_title, COL_HOT, tr_title);
    y += HUD_TITLE_PX + HUD_AFTER;

    if (dist >= 0)
        snprintf(digits, sizeof(digits), "%.0f", dist);
    else
        digits[0] = '\0';
    lcd_w = draw_lcd(x, y, digits, 5, dseg_lg, COL_HOT);
    unit_y = y + (HUD_LCD_LG - HUD_UNIT_PX) / 2;
    draw_label(x + lcd_w + 10, unit_y, "m", mich_unit, COL_HOT, tr_unit);
    y += HUD_LCD_LG + HUD_GAP;

    draw_label(x, y, "SPEED LIMIT", mich_lab, COL_GREY, tr_lab);
    y += HUD_LAB_PX + HUD_AFTER;
    snprintf(digits, sizeof(digits), "%d", p ? p->leves : 0);
    lcd_w = draw_lcd(x, y, digits, 3, dseg_sm, COL_HOT);
    unit_y = y + (HUD_LCD_SM - HUD_LAB_PX) / 2;
    draw_label(x + lcd_w + 10, unit_y, "km/h", mich_lab, COL_HOT, tr_lab_tight);
    y += HUD_LCD_SM + HUD_GAP;

    draw_label(x, y, "SPEED", mich_lab, COL_GREY, tr_lab);
    y += HUD_LAB_PX + HUD_AFTER;
    if (speed >= 0)
        snprintf(digits, sizeof(digits), "%.0f", speed);
    else
        digits[0] = '\0';
    lcd_w = draw_lcd(x, y, digits, 3, dseg_sm, COL_HOT);
    unit_y = y + (HUD_LCD_SM - HUD_LAB_PX) / 2;
    draw_label(x + lcd_w + 10, unit_y, "km/h", mich_lab, COL_HOT, tr_lab_tight);
    y += HUD_LCD_SM + HUD_GAP;

    draw_label(x, y, "ROAD", mich_mlab, COL_GREY, tr_mlab);
    y += HUD_MLAB_PX + HUD_AFTER;
    draw_label(x, y, via, mich_mval, COL_GREY, tr_mval);
    y += HUD_MVAL_PX + HUD_GAP;

    draw_label(x, y, "RADAR", mich_mlab, COL_GREY, tr_mlab);
    y += HUD_MLAB_PX + HUD_AFTER;
    draw_label(x, y, brand, mich_mval, COL_GREY, tr_mval);
    y += HUD_MVAL_PX + HUD_AFTER;
    draw_label(x, y, model, mich_mval, COL_GREY, tr_mval);

    draw_label(x, HUD_FOOT_Y, footer, mich_foot, COL_GREY, tr_foot);
}

static double edge_dist(double ax, double ay, double bx, double by,
                       double x, double y)
{
    double dx = bx - ax, dy = by - ay;
    double len = sqrt(dx * dx + dy * dy);

    if (len < 1e-6)
        return 0.0;
    return (dx * (y - ay) - dy * (x - ax)) / len;
}

static void fill_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c)
{
    int minx, maxx, miny, maxy, x, y;
    double s, cx, cy;

    minx = x0; if (x1 < minx) minx = x1; if (x2 < minx) minx = x2;
    maxx = x0; if (x1 > maxx) maxx = x1; if (x2 > maxx) maxx = x2;
    miny = y0; if (y1 < miny) miny = y1; if (y2 < miny) miny = y2;
    maxy = y0; if (y1 > maxy) maxy = y1; if (y2 > maxy) maxy = y2;
    cx = (x0 + x1 + x2) / 3.0;
    cy = (y0 + y1 + y2) / 3.0;
    s = edge_dist((double)x0, (double)y0, (double)x1, (double)y1, cx, cy) < 0.0
            ? -1.0
            : 1.0;
    minx -= 1;
    miny -= 1;
    maxx += 1;
    maxy += 1;
    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            double px = x + 0.5, py = y + 0.5;
            double d0 = s * edge_dist((double)x0, (double)y0, (double)x1, (double)y1, px, py);
            double d1 = s * edge_dist((double)x1, (double)y1, (double)x2, (double)y2, px, py);
            double d2 = s * edge_dist((double)x2, (double)y2, (double)x0, (double)y0, px, py);
            double m = d0 < d1 ? d0 : d1;
            double cov;
            if (d2 < m)
                m = d2;
            if (m >= 0.5) {
                plot(x, y, c);
                continue;
            }
            cov = m + 0.5;
            plot_cov(x, y, c, cov);
        }
    }
}

static void draw_car(void)
{
    /* OEM map/guidance rotates with (heading - 90) before sin/cos
     * (NavigationGuidanceViewer_NV: FUN_084504a4(h - 90); Positioning
     * FUN_080e84d0(h - 90)). Compass 0=N becomes math 0=E. Same 90° CCW
     * on this north-up CID. */
    double hdg = g_hdg - 90.0;
    double rad = hdg * M_PI / 180.0;
    int cx = g_w / 2, cy = g_h / 2;
    int pts[4][2];
    int local[4][2] = {{0, 22}, {14, -16}, {0, -8}, {-14, -16}};
    int i;

    for (i = 0; i < 4; i++) {
        double lr = (double)local[i][0], lf = (double)local[i][1];
        pts[i][0] = cx + (int)(sin(rad) * lf + cos(rad) * lr);
        pts[i][1] = cy + (int)(-cos(rad) * lf + sin(rad) * lr);
    }
    fill_tri(pts[0][0], pts[0][1], pts[1][0], pts[1][1], pts[2][0], pts[2][1], COL_CAR);
    fill_tri(pts[0][0], pts[0][1], pts[2][0], pts[2][1], pts[3][0], pts[3][1], COL_CAR);
    line(pts[0][0], pts[0][1], pts[1][0], pts[1][1], COL_CAR_EDGE);
    line(pts[1][0], pts[1][1], pts[2][0], pts[2][1], COL_CAR_EDGE);
    line(pts[2][0], pts[2][1], pts[3][0], pts[3][1], COL_CAR_EDGE);
    line(pts[3][0], pts[3][1], pts[0][0], pts[0][1], COL_CAR_EDGE);
}

int speeduntrap_view_ring(void)
{
    int r = (int)(g_meters / 2200.0);

    if (r < 1)
        r = 1;
    if (r > 2)
        r = 2;
    return r;
}

void speeduntrap_zoom(int delta)
{
    double m = g_meters_tgt;
    int n = delta > 0 ? delta : -delta;

    if (n <= 0)
        return;
    while (n--) {
        if (delta > 0)
            m *= 0.92;
        else
            m *= 1.087;
    }
    if (m < METERS_MIN)
        m = METERS_MIN;
    if (m > METERS_MAX)
        m = METERS_MAX;
    if (m == g_meters_tgt)
        return;
    g_meters_tgt = m;
    printf("map: zoom %.0f m across CID\n", g_meters_tgt);
}

int speeduntrap_zoom_tick(void)
{
    double d = g_meters_tgt - g_meters;

    if (d > -0.8 && d < 0.8) {
        if (g_meters == g_meters_tgt)
            return 0;
        g_meters = g_meters_tgt;
        return 1;
    }
    g_meters += d * 0.35;
    return 1;
}

static double dist_m(double lat0, double lon0, double lat1, double lon1)
{
    double dlat = (lat1 - lat0) * 111320.0;
    double dlon = (lon1 - lon0) * 111320.0 * cos(lat0 * M_PI / 180.0);

    return sqrt(dlat * dlat + dlon * dlon);
}

static int atlas_has(const Atlas *a, int tx, int ty)
{
    int i;

    for (i = 0; i < a->npaint; i++) {
        if (a->ptx[i] == tx && a->pty[i] == ty)
            return 1;
    }
    return 0;
}

static void atlas_mark(Atlas *a, int tx, int ty)
{
    if (a->npaint >= ATLAS_PAINT_MAX)
        return;
    a->ptx[a->npaint] = tx;
    a->pty[a->npaint] = ty;
    a->npaint++;
}

static void atlas_clear_px(Atlas *a)
{
    int i, n;

    if (!a->px)
        return;
    n = a->w * a->h;
    for (i = 0; i < n; i++)
        a->px[i] = COL_LAND;
    a->npaint = 0;
}

static int atlas_alloc(Atlas *a, double mpp, int hairline)
{
    size_t bytes = (size_t)ATLAS_W * (size_t)ATLAS_H * sizeof(uint16_t);

    if (a->px)
        return 0;
    a->px = (uint16_t *)malloc(bytes);
    if (!a->px)
        return -1;
    a->w = ATLAS_W;
    a->h = ATLAS_H;
    a->mpp = mpp;
    a->hairline = hairline;
    a->lat = 0;
    a->lon = 0;
    atlas_clear_px(a);
    return 0;
}

static void atlas_to_px(const Atlas *a, double lat, double lon, int *px, int *py)
{
    double cx, cy, x, y, mperx, latr;

    merc(a->lat, a->lon, &cx, &cy);
    merc(lat, lon, &x, &y);
    latr = a->lat * M_PI / 180.0;
    mperx = 40075016.686 * cos(latr);
    *px = (int)(a->w / 2.0 + ((x - cx) * mperx) / a->mpp);
    *py = (int)(a->h / 2.0 + ((y - cy) * 40075016.686) / a->mpp);
}

static void atlas_bind(Atlas *a)
{
    g_fb = a->px;
    g_w = a->w;
    g_h = a->h;
    g_lat = a->lat;
    g_lon = a->lon;
    g_meters = (double)a->w * a->mpp;
    g_hairline = a->hairline;
}

static void atlas_paint_tile(Atlas *a, const uint8_t *data, uint32_t len)
{
    uint16_t *old_fb = g_fb;
    int ow = g_w, oh = g_h, ohair = g_hairline;
    double olat = g_lat, olon = g_lon, om = g_meters;

    atlas_bind(a);
    draw_tile(data, len, NULL);
    g_fb = old_fb;
    g_w = ow;
    g_h = oh;
    g_lat = olat;
    g_lon = olon;
    g_meters = om;
    g_hairline = ohair;
}

static void atlas_recenter(Atlas *a, double lat, double lon, double lim_m)
{
    if (!a->px)
        return;
    if (a->npaint == 0) {
        a->lat = lat;
        a->lon = lon;
        return;
    }
    if (dist_m(a->lat, a->lon, lat, lon) < lim_m)
        return;
    a->lat = lat;
    a->lon = lon;
    atlas_clear_px(a);
    printf("map: atlas recenter %.5f %.5f  mpp=%.2f\n", lat, lon, a->mpp);
}

static uint16_t atlas_px(const Atlas *a, int x, int y)
{
    if ((unsigned)x >= (unsigned)a->w || (unsigned)y >= (unsigned)a->h)
        return COL_LAND;
    return a->px[y * a->w + x];
}

static Atlas *atlas_pick(void)
{
    double near_w = (double)ATLAS_W * NEAR_MPP;

    /* Use the sheet that already covers this zoom — switch while the
     * knob moves, not after it settles. */
    if (g_near.px && g_near.npaint > 0 && g_meters <= near_w * 0.95)
        return &g_near;
    if (g_far.px && g_far.npaint > 0)
        return &g_far;
    if (g_near.px && g_near.npaint > 0)
        return &g_near;
    return NULL;
}

static void blit_atlas(const Atlas *a)
{
    int x, y, ox, oy, k16, sx, row_sx, row_sy;
    double k;

    atlas_to_px(a, g_lat, g_lon, &ox, &oy);
    if (speeduntrap_zoom_busy() && g_zoom_from == a) {
        if (!g_zoom_lock) {
            g_zoom_ox = ox;
            g_zoom_oy = oy;
            g_zoom_lock = 1;
        }
        ox = g_zoom_ox;
        oy = g_zoom_oy;
    } else {
        g_zoom_from = (Atlas *)a;
        g_zoom_ox = ox;
        g_zoom_oy = oy;
        g_zoom_lock = speeduntrap_zoom_busy();
    }
    k = (g_meters / (double)g_w) / a->mpp;
    if (k < 0.02)
        k = 0.02;
    if (k > 32.0)
        k = 32.0;
    k16 = (int)(k * 65536.0);
    for (y = 0; y < g_h; y++) {
        row_sy = (oy << 16) + (y - g_h / 2) * k16;
        row_sx = (ox << 16) + (0 - g_w / 2) * k16;
        sx = row_sx;
        for (x = 0; x < g_w; x++) {
            g_fb[y * g_w + x] = atlas_px(a, sx >> 16, row_sy >> 16);
            sx += k16;
        }
    }
}

int speeduntrap_atlas_pump(double lat, double lon)
{
    int i, n, tx, ty, ctx, cty, dtx, dty;
    const uint8_t *data;
    uint32_t len;

    if (atlas_alloc(&g_far, FAR_MPP, 1) != 0)
        return 0;
    (void)atlas_alloc(&g_near, NEAR_MPP, 0);
    atlas_recenter(&g_far, lat, lon, 1800.0);
    if (g_near.px)
        atlas_recenter(&g_near, lat, lon, 400.0);

    n = speeduntrap_cache_n();
    for (i = 0; i < n; i++) {
        if (!speeduntrap_cache_slot(i, &tx, &ty, &data, &len) || !data)
            continue;
        if (atlas_has(&g_far, tx, ty))
            continue;
        atlas_paint_tile(&g_far, data, len);
        atlas_mark(&g_far, tx, ty);
        if (g_far.npaint == 1 || (g_far.npaint % 8) == 0)
            printf("map: atlas far %d tiles\n", g_far.npaint);
        return 1;
    }
    if (!g_near.px)
        return 0;
    speeduntrap_tile_of(lat, lon, &ctx, &cty);
    for (i = 0; i < n; i++) {
        if (!speeduntrap_cache_slot(i, &tx, &ty, &data, &len) || !data)
            continue;
        dtx = tx - ctx;
        dty = ty - cty;
        if (dtx < 0) dtx = -dtx;
        if (dty < 0) dty = -dty;
        if (dtx > 1 || dty > 1)
            continue;
        if (atlas_has(&g_near, tx, ty))
            continue;
        atlas_paint_tile(&g_near, data, len);
        atlas_mark(&g_near, tx, ty);
        if (g_near.npaint == 1 || g_near.npaint >= 9)
            printf("map: atlas near %d tiles\n", g_near.npaint);
        return 1;
    }
    return 0;
}

void speeduntrap_atlas_free(void)
{
    free(g_far.px);
    if (g_near.px && g_near.px != g_far.px)
        free(g_near.px);
    memset(&g_far, 0, sizeof(g_far));
    memset(&g_near, 0, sizeof(g_near));
    g_zoom_lock = 0;
    g_zoom_from = NULL;
    geo_clear_all();
    g_geo_set = 0;
    g_geo_logn = -1;
}

static Atlas *atlas_for_view(void)
{
    return atlas_pick();
}

int speeduntrap_zoom_busy(void)
{
    double d = g_meters_tgt - g_meters;

    return (d > 0.8 || d < -0.8);
}

static void draw_range_ring(void)
{
    int cx = g_w / 2, cy = g_h / 2;
    int rx, ry, rpx, i, n = 72;
    double range_m = (double)radar_range_m();

    to_screen(g_lat + range_m / 111320.0, g_lon, &rx, &ry);
    rpx = ry > cy ? ry - cy : cy - ry;
    if (rpx < 8)
        rpx = 8;
    for (i = 0; i < n; i++) {
        double a0, a1;
        int x0, y0, x1, y1;

        if ((i / 2) & 1)
            continue;
        a0 = (double)i * (2.0 * M_PI / (double)n);
        a1 = (double)(i + 1) * (2.0 * M_PI / (double)n);
        x0 = cx + (int)(cos(a0) * rpx);
        y0 = cy + (int)(sin(a0) * rpx);
        x1 = cx + (int)(cos(a1) * rpx);
        y1 = cy + (int)(sin(a1) * rpx);
        line(x0, y0, x1, y1, COL_RING);
    }
}

void speeduntrap_render(uint16_t *fb, int w, int h,
                        double lat, double lon, double hdg, int have_hdg,
                        double speed_kmh, const RadarPoint *hit, double dist,
                        const RadarPoint *pts, int npts, int hit_i,
                        int with_map)
{
    int i, px, py;
    double vis_m, latm, lonm;

    g_fb = fb;
    g_w = w;
    g_h = h;
    g_lat = lat;
    g_lon = lon;
    g_have_hdg = have_hdg;
    g_hdg = have_hdg ? hdg : 0.0;
    g_hairline = 0;

    fill_rect(0, 0, w, h, COL_LAND);
    if (with_map) {
        geo_sync();
        geo_draw();
    }

    if (with_map) {
        draw_range_ring();
        vis_m = g_meters * 0.7;
        latm = vis_m / 111320.0;
        lonm = vis_m / (111320.0 * cos(lat * M_PI / 180.0) + 1e-9);
        for (i = 0; i < npts; i++) {
            double dlat, dlon;
            int radp;
            if (pts[i].lat > lat + latm || pts[i].lat < lat - latm)
                continue;
            if (pts[i].lon > lon + lonm || pts[i].lon < lon - lonm)
                continue;
            dlat = (pts[i].lat - lat) * 111320.0;
            dlon = (pts[i].lon - lon) * 111320.0 * cos(lat * M_PI / 180.0);
            if (dlat * dlat + dlon * dlon > vis_m * vis_m)
                continue;
            to_screen(pts[i].lat, pts[i].lon, &px, &py);
            radp = (i == hit_i) ? 7 : 4;
            fill_disk(px, py, radp, i == hit_i ? COL_HOT : COL_PIN);
        }
    }
    draw_car();
    if (hit)
        draw_hud(hit, dist, speed_kmh);
}
