/* See canvas.h. The Draw module doesn't anti-alias, so the screen's lines and areas are
   worked out here, a pixel's coverage at a time, in a 32bpp sprite; text is the Font Manager's.
   RISC OS port, copyright David Sharp 2026. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <kernel.h>
#include <swis.h>
#include "canvas.h"

#define MAXFONTS 48
static const char *const face_name[FACES] = {"Homerton.Medium", "Homerton.Bold", "Homerton.Medium"};

struct canvas {
    int w, h;                       /* OS units */
    int file;                       /* a Draw file? */
    /* screen */
    int eig, pw, ph;
    int *area;                      /* sprite area */
    int *sprite;
    uint32_t *px;
    unsigned char *mask;            /* a line's coverage: all 0 between lines */
    short *top, *bot;               /* the rows it touches in each column */
    int save[4];
    /* fonts, kept while the canvas lives */
    struct { int face, size, handle; } font[MAXFONTS];
    int nfonts;
    /* Draw file */
    unsigned char *f;
    int len, max, bad;
};

static unsigned mix(unsigned under, unsigned col, float a) {
    int r = 0, i;

    for (i = 0; i < 24; i += 8) {
        float u = (under >> i) & 255, v = (col >> i) & 255;
        r |= (int)(u + (v - u) * a + 0.5f) << i;
    }
    return r;
}

static unsigned bgr(unsigned c) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16; }

/* --- the Draw file ------------------------------------------------------------- */

static void *room(canvas *c, int n) {
    void *p;

    if (c->len + n > c->max) {
        unsigned char *q = realloc(c->f, c->max = (c->len + n) * 2);
        if (!q) { c->bad = 1; c->max = c->len; return NULL; }
        c->f = q;
    }
    p = c->f + c->len;
    memset(p, 0, n);
    c->len += n;
    return p;
}
static void word(canvas *c, int v) { int *p = room(c, 4); if (p) *p = v; }
static void du(canvas *c, float x, float y) { word(c, (int)(x * 256)); word(c, (int)(y * 256)); }

static int path_start(canvas *c, float x0, float y0, float x1, float y1, unsigned fill, unsigned line, float width) {
    int at = c->len;

    word(c, 2); word(c, 0);
    du(c, x0 - width, y0 - width); du(c, x1 + width, y1 + width);
    word(c, (int)fill); word(c, (int)line);
    word(c, (int)(width * 256));
    word(c, 1 | 1 << 2 | 1 << 4);   /* round joins and caps */
    return at;
}
static void path_end(canvas *c, int at) {
    word(c, 0);
    if (!c->bad) ((int *)(c->f + at))[1] = c->len - at;
}
static void curve(canvas *c, float a, float b, float d, float e, float f, float g) {
    word(c, 6); du(c, a, b); du(c, d, e); du(c, f, g);
}

/* --- set up ------------------------------------------------------------------------ */

canvas *canvas_drawfile(int w, int h) {
    canvas *c = calloc(1, sizeof *c);
    int i, *size;

    if (!c) return NULL;
    c->w = w; c->h = h; c->file = 1;
    word(c, 0x77617244); word(c, 201); word(c, 0);
    memcpy(room(c, 12) ? c->f + 12 : (void *)c->save, "iPerf3      ", 12);
    du(c, 0, 0); du(c, w, h);
    /* the font table: numbers 1 and 2 */
    i = c->len;
    word(c, 0); word(c, 0);
    {
        char t[40]; int n = 0, k;
        for (k = 0; k < 2; k++) {
            t[n++] = (char)(k + 1);
            strcpy(t + n, face_name[k]);
            n += (int)strlen(face_name[k]) + 1;
        }
        while (n & 3) t[n++] = 0;
        { void *p = room(c, n); if (p) memcpy(p, t, n); }
    }
    if (c->bad) { canvas_free(c); return NULL; }
    size = (int *)(c->f + i);
    size[1] = c->len - i;
    return c;
}

canvas *canvas_screen(int w, int h) {
    canvas *c = calloc(1, sizeof *c);
    int xe = 1, ye = 1, bytes, dpi;

    if (!c) return NULL;
    _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 4, &xe);
    _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 5, &ye);
    c->w = w; c->h = h;
    c->eig = xe < ye ? xe : ye;     /* square pixels, whatever the screen's are */
    c->pw = (w + (1 << c->eig) - 1) >> c->eig;
    c->ph = (h + (1 << c->eig) - 1) >> c->eig;
    bytes = 16 + 44 + c->pw * c->ph * 4;
    c->area = malloc(bytes);
    c->mask = calloc(c->ph, c->pw);
    c->top = malloc(c->pw * 2 * sizeof *c->top); c->bot = c->top ? c->top + c->pw : NULL;
    if (!c->area || !c->mask || !c->top) { canvas_free(c); return NULL; }
    dpi = 180 >> c->eig;
    c->area[0] = bytes; c->area[1] = 1; c->area[2] = 16; c->area[3] = bytes;
    c->sprite = c->area + 4;
    memset(c->sprite, 0, 44);
    c->sprite[0] = bytes - 16;
    memcpy(c->sprite + 1, "graph", 5);
    c->sprite[4] = c->pw - 1; c->sprite[5] = c->ph - 1;
    c->sprite[7] = 31;
    c->sprite[8] = c->sprite[9] = 44;
    c->sprite[10] = 6 << 27 | dpi << 14 | dpi << 1 | 1;
    c->px = (uint32_t *)(c->sprite + 11);
    return c;
}

void canvas_free(canvas *c) {
    int i;

    if (!c) return;
    for (i = 0; i < c->nfonts; i++) _swix(Font_LoseFont, _IN(0), c->font[i].handle);
    free(c->area); free(c->mask); free(c->top); free(c->f); free(c);
}

void canvas_begin(canvas *c) {
    if (!c->file)                   /* output to the sprite, for the Font Manager */
        _swix(OS_SpriteOp, _INR(0, 3) | _OUTR(0, 3), 512 + 60, c->area, c->sprite, 0,
              &c->save[0], &c->save[1], &c->save[2], &c->save[3]);
}
void canvas_end(canvas *c) {
    if (!c->file) _swix(OS_SpriteOp, _INR(0, 3), c->save[0], c->save[1], c->save[2], c->save[3]);
}

const void *canvas_file(canvas *c, int *size) { *size = c->len; return c->bad ? NULL : c->f; }

void canvas_plot(canvas *c, int x, int y) {
    int scale[4], size = 0;
    static unsigned char *table;
    static int have;

    if (_swix(Wimp_ReadPixTrans, _INR(0, 2) | _INR(6, 7), 512, c->area, c->sprite, scale, 0) != NULL) return;
    /* a table for this mode's colours; none is needed between 32bpp modes of one kind */
    if (_swix(ColourTrans_GenerateTable, _INR(0, 5) | _OUT(4), c->area, c->sprite, -1, -1, 0, 1, &size) == NULL && size > 0) {
        if (size > have) { free(table); table = malloc(size); have = table ? size : 0; }
        if (!table || _swix(ColourTrans_GenerateTable, _INR(0, 5), c->area, c->sprite, -1, -1, table, 1) != NULL) size = 0;
    } else size = 0;
    _swix(OS_SpriteOp, _INR(0, 7), 512 + 52, c->area, c->sprite, x, y, 0, scale, size ? table : 0);
}

/* --- shapes ------------------------------------------------------------------------- */

static void blend(uint32_t *p, unsigned b, float a) {
    int k = (int)(a * 256 + 0.5f);
    uint32_t d = *p, rb, g;

    if (k <= 0) return;
    if (k >= 256) { *p = b; return; }
    rb = d & 0xFF00FF; g = d & 0xFF00;
    rb = (rb + ((((b & 0xFF00FF) - rb) * k) >> 8)) & 0xFF00FF;
    g = (g + ((((b & 0xFF00) - g) * k) >> 8)) & 0xFF00;
    *p = rb | g;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void cv_box(canvas *c, float x0, float y0, float x1, float y1, float r, unsigned col, float alpha, unsigned under) {
    if (c->file) {
        int at = path_start(c, x0, y0, x1, y1, bgr(mix(under, col, alpha)) << 8, 0xFFFFFFFF, 0);
        float k = r * 0.4477f;
        word(c, 2); du(c, x0 + r, y0);
        word(c, 8); du(c, x1 - r, y0); if (r > 0) curve(c, x1 - k, y0, x1, y0 + k, x1, y0 + r);
        word(c, 8); du(c, x1, y1 - r); if (r > 0) curve(c, x1, y1 - k, x1 - k, y1, x1 - r, y1);
        word(c, 8); du(c, x0 + r, y1); if (r > 0) curve(c, x0 + k, y1, x0, y1 - k, x0, y1 - r);
        word(c, 8); du(c, x0, y0 + r); if (r > 0) curve(c, x0, y0 + k, x0 + k, y0, x0 + r, y0);
        word(c, 5);
        path_end(c, at);
    } else {
        float s = 1.0f / (1 << c->eig), a0 = x0 * s, a1 = x1 * s, b0 = c->ph - y1 * s, b1 = c->ph - y0 * s;
        int x, y, xa = (int)floorf(a0), xb = (int)ceilf(a1), ya = (int)floorf(b0), yb = (int)ceilf(b1);
        unsigned b = bgr(col);
        r *= s;
        if (xa < 0) xa = 0;
        if (ya < 0) ya = 0;
        if (xb > c->pw) xb = c->pw;
        if (yb > c->ph) yb = c->ph;
        for (y = ya; y < yb; y++)
            for (x = xa; x < xb; x++) {
                float cx = x + 0.5f, cy = y + 0.5f, cov;
                /* clear of the corners and edges, a row is one colour from here to the right-hand edge */
                if (alpha >= 1 && x >= a0 + 1 && y >= b0 + 1 && y + 2 <= b1) {
                    int in = y + 1 > b0 + r && y < b1 - r, stop = (int)(in ? a1 - 1 : a1 - r - 1);
                    if ((in || x >= a0 + r) && x < stop) {
                        uint32_t *q = c->px + y * c->pw + x, *e = c->px + y * c->pw + (stop < xb ? stop : xb);
                        x += (int)(e - q) - 1;
                        while (q < e) *q++ = b;
                        continue;
                    }
                }
                float dx = cx < a0 + r ? a0 + r - cx : cx > a1 - r ? cx - (a1 - r) : 0;
                float dy = cy < b0 + r ? b0 + r - cy : cy > b1 - r ? cy - (b1 - r) : 0;
                if (r > 0 && dx > 0 && dy > 0) cov = clampf(r + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
                else cov = clampf(fminf(cx - a0, a1 - cx) + 0.5f, 0, 1) * clampf(fminf(cy - b0, b1 - cy) + 0.5f, 0, 1);
                blend(c->px + y * c->pw + x, b, cov * alpha);
            }
    }
}

void cv_line(canvas *c, const pt *p, int n, float width, unsigned col, float alpha, unsigned under) {
    int i;

    if (n < 1) return;
    if (c->file) {
        float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
        int at;
        for (i = 1; i < n; i++) {
            x0 = fminf(x0, p[i].x); x1 = fmaxf(x1, p[i].x);
            y0 = fminf(y0, p[i].y); y1 = fmaxf(y1, p[i].y);
        }
        at = path_start(c, x0, y0, x1, y1, 0xFFFFFFFF, bgr(mix(under, col, alpha)) << 8, width);
        word(c, 2); du(c, p[0].x, p[0].y);
        for (i = 1; i < n; i++) { word(c, 8); du(c, p[i].x, p[i].y); }
        if (n == 1) { word(c, 8); du(c, p[0].x + 0.01f, p[0].y); }
        path_end(c, at);
    } else {
        /* Each pixel's coverage is from its distance to the nearest part of the line; the most of
           any part wins, so joins don't show */
        float s = 1.0f / (1 << c->eig), r = fmaxf(width * s / 2, 0.5f);
        int x, y, bx0 = c->pw, bx1 = 0, by0 = c->ph, by1 = 0;
        unsigned b = bgr(col);
        for (i = 0; i < n; i++) {
            float ax = p[i].x * s, ay = c->ph - p[i].y * s;
            bx0 = (int)fminf(bx0, floorf(ax - r - 1)); bx1 = (int)fmaxf(bx1, ceilf(ax + r + 1));
            by0 = (int)fminf(by0, floorf(ay - r - 1)); by1 = (int)fmaxf(by1, ceilf(ay + r + 1));
        }
        if (bx0 < 0) bx0 = 0;
        if (by0 < 0) by0 = 0;
        if (bx1 > c->pw) bx1 = c->pw;
        if (by1 > c->ph) by1 = c->ph;
        if (bx0 >= bx1 || by0 >= by1) return;
        for (x = bx0; x < bx1; x++) { c->top[x] = (short)by1; c->bot[x] = (short)by0; }
        for (i = 0; i < (n > 1 ? n - 1 : 1); i++) {
            const pt *q = n > 1 ? p + i + 1 : p + i;
            float ax = p[i].x * s, ay = c->ph - p[i].y * s, dx = q->x * s - ax, dy = c->ph - q->y * s - ay;
            float len2 = dx * dx + dy * dy;
            int xa = (int)floorf(fminf(ax, ax + dx) - r - 1), xb = (int)ceilf(fmaxf(ax, ax + dx) + r + 1);
            int ya = (int)floorf(fminf(ay, ay + dy) - r - 1), yb = (int)ceilf(fmaxf(ay, ay + dy) + r + 1);
            if (xa < bx0) xa = bx0;
            if (ya < by0) ya = by0;
            if (xb > bx1) xb = bx1;
            if (yb > by1) yb = by1;
            for (x = xa; x < xb; x++) {
                if (ya < c->top[x]) c->top[x] = (short)ya;
                if (yb > c->bot[x]) c->bot[x] = (short)yb;
            }
            for (y = ya; y < yb; y++)
                for (x = xa; x < xb; x++) {
                    float ex = x + 0.5f - ax, ey = y + 0.5f - ay;
                    float t = len2 > 0 ? clampf((ex * dx + ey * dy) / len2, 0, 1) : 0;
                    float d;
                    int v;
                    unsigned char *m = c->mask + y * c->pw + x;
                    ex -= t * dx; ey -= t * dy;
                    d = ex * ex + ey * ey;
                    if (d >= (r + 0.5f) * (r + 0.5f)) continue;
                    v = (int)(clampf(r + 0.5f - sqrtf(d), 0, 1) * 255);
                    if (v > *m) *m = (unsigned char)v;
                }
        }
        for (x = bx0; x < bx1; x++)
            for (y = c->top[x]; y < c->bot[x]; y++) {
                unsigned char *m = c->mask + y * c->pw + x;
                if (*m) { blend(c->px + y * c->pw + x, b, *m * alpha / 255); *m = 0; }
            }
    }
}

void cv_dot(canvas *c, float x, float y, float r, unsigned col, float alpha, unsigned under) {
    if (c->file) cv_box(c, x - r, y - r, x + r, y + r, r, col, alpha, under);
    else { pt p = {x, y}; cv_line(c, &p, 1, r * 2, col, alpha, under); }
}

void cv_area(canvas *c, const pt *p, int n, float base, float top, unsigned col, float a_top, unsigned under) {
    int i;

    if (n < 2 || top <= base) return;
    if (c->file) {
        /* Bands, each the part of the area between two heights, in its own colour */
        enum { BANDS = 32 };
        int b;
        for (b = 0; b < BANDS; b++) {
            float lo = base + (top - base) * b / BANDS, hi = base + (top - base) * (b + 1) / BANDS;
            int at, any = 0;
            for (i = 0; i < n; i++) any |= p[i].y > lo;
            if (!any) break;
            at = path_start(c, p[0].x, lo, p[n - 1].x, hi, bgr(mix(under, col, a_top * (b + 0.5f) / BANDS)) << 8, 0xFFFFFFFF, 0);
            word(c, 2); du(c, p[0].x, lo);
            for (i = 0; i < n; i++) {
                word(c, 8); du(c, p[i].x, clampf(p[i].y, lo, hi));
                if (i + 1 < n) {        /* where the line crosses the band's edges */
                    float ya = p[i].y, yb = p[i + 1].y, e[2];
                    int k;
                    e[0] = ya < yb ? lo : hi; e[1] = ya < yb ? hi : lo;
                    for (k = 0; k < 2; k++)
                        if ((ya < e[k]) != (yb < e[k]) && ya != yb) {
                            word(c, 8);
                            du(c, p[i].x + (p[i + 1].x - p[i].x) * (e[k] - ya) / (yb - ya), e[k]);
                        }
                }
            }
            word(c, 8); du(c, p[n - 1].x, lo);
            word(c, 5);
            path_end(c, at);
        }
    } else {
        float s = 1.0f / (1 << c->eig), yb = c->ph - base * s, yt = c->ph - top * s, *line = malloc(c->pw * sizeof *line);
        int x, y, xa = (int)ceilf(p[0].x * s - 0.5f), xb = (int)floorf(p[n - 1].x * s - 0.5f), bot = (int)yb, high;
        unsigned b = bgr(col), brb = b & 0xFF00FF, bg = b & 0xFF00;
        if (!line) return;
        if (xa < 0) xa = 0;
        if (xb >= c->pw) xb = c->pw - 1;
        if (bot > c->ph) bot = c->ph;
        for (x = xa, i = 0, high = bot; x <= xb; x++) {
            float X = (x + 0.5f) / s, f;
            while (i + 2 < n && p[i + 1].x < X) i++;
            f = p[i + 1].x > p[i].x ? clampf((X - p[i].x) / (p[i + 1].x - p[i].x), 0, 1) : 0;
            line[x] = fmaxf(c->ph - (p[i].y + (p[i + 1].y - p[i].y) * f) * s, 0);
            if (line[x] < high) high = (int)line[x];
        }
        for (y = high; y < bot; y++) {
            float a = a_top * clampf((yb - y - 0.5f) / (yb - yt), 0, 1);
            uint32_t *q = c->px + y * c->pw + xa, k = (uint32_t)(a * 256 + 0.5f), krb = brb * k, kg = bg * k, l = 256 - k;
            for (x = xa; x <= xb; x++, q++) {
                if (line[x] <= y) *q = ((((*q & 0xFF00FF) * l + krb) >> 8) & 0xFF00FF) | ((((*q & 0xFF00) * l + kg) >> 8) & 0xFF00);
                else if (line[x] < y + 1) blend(q, b, a * (y + 1 - line[x]));
            }
        }
        free(line);
    }
}

/* --- text ------------------------------------------------------------------------------ */

static int font(canvas *c, int face, float size) {
    int i, h = 0, s = (int)(size * 16 + 0.5f), dpi = c->file ? 0 : 180 >> c->eig;

    for (i = 0; i < c->nfonts; i++)
        if (c->font[i].face == face && c->font[i].size == s) return c->font[i].handle;
    if (c->nfonts == MAXFONTS ||
        _swix(Font_FindFont, _INR(1, 5) | _OUT(0), face_name[face], s, s, dpi, dpi, &h) != NULL) return 0;
    c->font[c->nfonts].face = face; c->font[c->nfonts].size = s; c->font[c->nfonts++].handle = h;
    return h;
}

/* Large text: the Font Manager only anti-aliases up to a configured size (FontMax2), so take the
   letters' outlines from it, as Draw paths, and fill them here. */
typedef struct { float x0, y0, x1, y1; int up; } edge;
typedef struct { edge *e; int n, max; } edges;

static void add_edge(edges *g, float x0, float y0, float x1, float y1) {
    edge *e;
    if (y0 == y1) return;
    if (g->n == g->max) {
        edge *q = realloc(g->e, (g->max ? g->max * 2 : 512) * sizeof *q);
        if (!q) return;
        g->e = q; g->max = g->max ? g->max * 2 : 512;
    }
    e = g->e + g->n++;
    if (y0 < y1) { e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1; e->up = 1; }
    else { e->x0 = x1; e->y0 = y1; e->x1 = x0; e->y1 = y0; e->up = -1; }
}

#define ROWS 5                      /* samples down a pixel; across, coverage is exact */
static void fill_edges(canvas *c, const edges *g, unsigned col, int even_odd) {
    float lo = 1e9f, hi = -1e9f, *cov = malloc((c->pw + 2) * sizeof *cov);
    struct { float x; int up; } hit[128], t;
    int i, j, k, y, n;

    if (!cov) return;
    for (i = 0; i < g->n; i++) { lo = fminf(lo, g->e[i].y0); hi = fmaxf(hi, g->e[i].y1); }
    for (y = (int)clampf(floorf(lo), 0, c->ph); y < (int)clampf(ceilf(hi), 0, c->ph); y++) {
        memset(cov, 0, (c->pw + 2) * sizeof *cov);
        for (k = 0; k < ROWS; k++) {
            float sy = y + (k + 0.5f) / ROWS;
            int wind = 0;
            for (i = n = 0; i < g->n && n < 128; i++) {
                const edge *e = g->e + i;
                if (sy < e->y0 || sy >= e->y1) continue;
                hit[n].x = e->x0 + (e->x1 - e->x0) * (sy - e->y0) / (e->y1 - e->y0);
                hit[n++].up = e->up;
            }
            for (i = 1; i < n; i++) for (j = i; j > 0 && hit[j].x < hit[j - 1].x; j--) { t = hit[j]; hit[j] = hit[j - 1]; hit[j - 1] = t; }
            for (i = 0; i + 1 < n; i++) {
                float a = clampf(hit[i].x, 0, c->pw), b = clampf(hit[i + 1].x, 0, c->pw);
                wind += hit[i].up;
                if (!(even_odd ? wind & 1 : wind)) continue;
                for (j = (int)a; j < b; j++) cov[j] += (fminf(b, j + 1) - fmaxf(a, j)) / ROWS;
            }
        }
        for (i = 0; i < c->pw; i++) if (cov[i] > 0.003f) blend(c->px + y * c->pw + i, bgr(col), fminf(cov[i], 1));
    }
    free(cov);
}

static int big_text(canvas *c, float x, float y, int face, float size, unsigned col, const char *s) {
    int h = font(c, face, size), bytes = 0, *b, *o, *end;
    float k = 1.0f / 256 / (1 << c->eig), px = 0, py = 0, mx = 0, my = 0;
    edges g = {0, 0, 0};
    int even_odd = 0;

    if (!h) return 0;
    bytes = 4096 + 4096 * (int)strlen(s);
    if ((b = calloc(1, bytes)) == NULL) return 0;
    b[0] = 0; b[1] = bytes - 8;     /* the end marker, and the room there is */
    if (_swix(Font_SwitchOutputToBuffer, _INR(0, 1), 0, b) != NULL) { free(b); return 0; }
    _swix(Font_Paint, _INR(0, 4), h, s, 1 << 4 | 1 << 8, 0, 0);
    _swix(Font_SwitchOutputToBuffer, _INR(0, 1) | _OUT(1), 0, 0, &end);
    if (end <= b || (char *)end > (char *)b + bytes) { free(b); return 0; }
#define X(v) (x / (1 << c->eig) + (v) * k)
#define Y(v) (c->ph - y / (1 << c->eig) - (v) * k)
    for (o = b; o < end && o[1] > 0; o += o[1] / 4) {
        int *q = o + 10, *stop = o + o[1] / 4;      /* past the bounding box, colours, width and style */
        if (o[0] != 2) continue;
        even_odd = o[9] & 0x40;
        while (q < stop && *q != 0) {
            float ax, ay;
            int i;
            switch (*q & 255) {
            case 2: if (px != mx || py != my) add_edge(&g, px, py, mx, my); mx = px = X(q[1]); my = py = Y(q[2]); q += 3; break;
            case 8: ax = X(q[1]); ay = Y(q[2]); add_edge(&g, px, py, ax, ay); px = ax; py = ay; q += 3; break;
            case 6: {
                float x1 = X(q[1]), y1 = Y(q[2]), x2 = X(q[3]), y2 = Y(q[4]), x3 = X(q[5]), y3 = Y(q[6]), x0 = px, y0 = py;
                for (i = 1; i <= 12; i++) {
                    float t = i / 12.0f, u = 1 - t;
                    ax = u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3;
                    ay = u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3;
                    add_edge(&g, px, py, ax, ay); px = ax; py = ay;
                }
                q += 7; break;
            }
            case 5: add_edge(&g, px, py, mx, my); px = mx; py = my; q++; break;
            default: q = stop; break;
            }
        }
        add_edge(&g, px, py, mx, my); px = mx; py = my;
    }
#undef X
#undef Y
    if (g.n) fill_edges(c, &g, col, even_odd);
    free(g.e); free(b);
    return g.n > 0;
}

float cv_width(canvas *c, int face, float size, const char *s) {
    int h = font(c, face, size), mp = 0;

    if (!h) return 0;
    _swix(Font_ScanString, _INR(0, 4) | _OUT(3), h, s, 1 << 8, 0x7FFFFFFF, 0x7FFFFFFF, &mp);
    return mp / 400.0f;
}

float cv_text(canvas *c, float x, float y, int face, float size, int align, unsigned col, unsigned under, const char *s) {
    float w = cv_width(c, face, size, s);

    if (align) x -= align == ALIGN_RIGHT ? w : w / 2;
    if (!*s) return 0;
    if (c->file) {
        int at = c->len, n = ((int)strlen(s) + 4) & ~3;
        char *t;
        word(c, 1); word(c, 0);
        du(c, x, y - size * 0.6f); du(c, x + w, y + size * 2.2f);
        word(c, (int)(bgr(col) << 8)); word(c, (int)(bgr(under) << 8));
        word(c, face == FACE_BOLD ? 2 : 1);
        word(c, (int)(size * 640)); word(c, (int)(size * 640));
        du(c, x, y);
        if ((t = room(c, n)) != NULL) strcpy(t, s);
        if (!c->bad) ((int *)(c->f + at))[1] = c->len - at;
    } else if (size >= 20 && big_text(c, x, y, face, size, col, s)) {
        /* done */
    } else {
        int h = font(c, face, size);
        if (!h) return 0;
        _swix(ColourTrans_SetFontColours, _INR(0, 3), h, bgr(under) << 8, bgr(col) << 8, 14);
        /* OS units, this handle, and blended with what's there */
        _swix(Font_Paint, _INR(0, 4), h, s, 1 << 4 | 1 << 8 | 1 << 11, (int)(x + 0.5f), (int)(y + 0.5f));
    }
    return w;
}
