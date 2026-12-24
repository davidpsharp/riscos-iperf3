/* The results: the speed now, the other figures, and the graph.
   RISC OS port, copyright David Sharp 2026. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "view.h"

typedef struct { unsigned page, card, edge, grid, ink, soft, faint, tx, rx, warn; } theme_t;
static const theme_t themes[2] = {
    {0x0B1220, 0x131C2E, 0x24314A, 0x22304A, 0xF1F5F9, 0x9FB0C8, 0x64748B, 0x38BDF8, 0xFB923C, 0xF87171},
    {0xEEF2F7, 0xFFFFFF, 0xD5DDE8, 0xE2E8F0, 0x0F172A, 0x475569, 0x7C8BA1, 0x0284C7, 0xD9580B, 0xDC2626},
};

/* A round step giving 3 to 6 gridlines */
static double nice_step(double top) {
    double p = pow(10, floor(log10(top / 5.5))), m = top / 5.5 / p;
    return p * (m <= 1 ? 1 : m <= 2 ? 2 : m <= 2.5 ? 2.5 : m <= 5 ? 5 : 10);
}

static void card(canvas *c, const theme_t *k, float x0, float y0, float x1, float y1) {
    cv_box(c, x0, y0, x1, y1, 14, k->edge, 1, k->page);
    cv_box(c, x0 + 2, y0 + 2, x1 - 2, y1 - 2, 12, k->card, 1, k->page);
}

/* Text cut to fit, with an ellipsis */
static void fit(canvas *c, float x, float y, int face, float size, unsigned col, unsigned under, const char *s, float room) {
    char b[300];
    int n;
    snprintf(b, sizeof b - 4, "%s", s);
    for (n = (int)strlen(b); n > 1 && cv_width(c, face, size, b) > room; ) { n--; strcpy(b + n, "..."); }
    cv_text(c, x, y, face, size, ALIGN_LEFT, col, under, b);
}

/* The size that makes text this wide fit, in half points, so that few fonts are needed */
static float shrink(float size, float width, float room) {
    return width <= room || width <= 0 ? size : fmaxf(floorf(size * room / width * 2) / 2, 6);
}

static void tile(canvas *c, const theme_t *k, float x0, float y0, float x1, float y1, const char *label, const char *value, const char *unit) {
    float h = y1 - y0, size = fminf(17, h / 6.6f), x = x0 + 20, room = x1 - x0 - 40;
    card(c, k, x0, y0, x1, y1);
    cv_text(c, x, y1 - h * 0.36f, FACE_REGULAR, fminf(10, h / 11), ALIGN_LEFT, k->soft, k->card, label);
    size = shrink(size, cv_width(c, FACE_BOLD, size, value) + cv_width(c, FACE_REGULAR, size * 0.62f, unit), room - 8);
    x += cv_text(c, x, y0 + h * 0.22f, FACE_BOLD, size, ALIGN_LEFT, k->ink, k->card, value);
    cv_text(c, x + 8, y0 + h * 0.22f, FACE_REGULAR, size * 0.62f, ALIGN_LEFT, k->soft, k->card, unit);
}

/* A big speed. Returns where it ends. */
static void headline(canvas *c, const theme_t *k, float x, float y, float room, float size, unsigned col, const char *label, double bps) {
    char n[32], u[8], cut[40];
    fmt_rate(bps, n, u);
    if (bps < 0) { strcpy(n, "-"); *u = 0; }
    size = shrink(size, cv_width(c, FACE_BOLD, size, n) + cv_width(c, FACE_REGULAR, size * 0.4f, u), room - 14);
    cv_dot(c, x + 7, y + size * 2.5f + 16, 7, col, 1, k->card);
    if (cv_width(c, FACE_REGULAR, 11, label) > room - 20) {     /* "Sending, average": just "Sending" */
        snprintf(cut, sizeof cut, "%.*s", (int)strcspn(label, ", "), label);
        label = cut;
    }
    cv_text(c, x + 24, y + size * 2.5f + 8, FACE_REGULAR, 11, ALIGN_LEFT, k->soft, k->card, label);
    x += cv_text(c, x, y, FACE_BOLD, size, ALIGN_LEFT, col, k->card, n);
    cv_text(c, x + 14, y, FACE_REGULAR, size * 0.4f, ALIGN_LEFT, k->soft, k->card, u);
}

/* A smooth line through every point that never goes beyond its neighbours (a monotone cubic) */
#define SUB 6
static int smooth(const pt *p, int n, pt *out) {
    int i, j, m = 0;
    float *g;

    if (n < 3 || (g = malloc(n * sizeof *g)) == NULL) { memcpy(out, p, n * sizeof *p); return n; }
    for (i = 0; i < n; i++) {
        float a = i ? (p[i].y - p[i - 1].y) / (p[i].x - p[i - 1].x) : 0;
        float b = i < n - 1 ? (p[i + 1].y - p[i].y) / (p[i + 1].x - p[i].x) : 0;
        g[i] = i == 0 ? b : i == n - 1 ? a : a * b <= 0 ? 0 : 2 * a * b / (a + b);
    }
    for (i = 0; i < n - 1; i++)
        for (j = 0; j < SUB; j++) {
            float t = (float)j / SUB, h = p[i + 1].x - p[i].x, t2 = t * t, t3 = t2 * t;
            out[m].x = p[i].x + h * t;
            out[m++].y = (2 * t3 - 3 * t2 + 1) * p[i].y + (t3 - 2 * t2 + t) * h * g[i] + (3 * t2 - 2 * t3) * p[i + 1].y + (t3 - t2) * h * g[i + 1];
        }
    out[m++] = p[n - 1];
    free(g);
    return m;
}

static void graph(canvas *c, const theme_t *k, const test *t, float x0, float y0, float x1, float y1) {
    double top = t->peak > 0 ? t->peak * 1.08 : 1e6, step, v, unit;
    float span = t->duration > 0 ? t->duration : 10, tstep, gx0, gy0, gy1, loss_h = 0, now = test_time(t);
    const char *uname;
    char b[40];
    pt *p, *q;
    int i, way, n, ns = t->streams * (t->bidir ? 2 : 1), has_loss = 0;

    card(c, k, x0, y0, x1, y1);
    for (i = 0; i < t->n; i++) has_loss |= t->s[i].loss >= 0;
    if (span < now) span = now;
    step = nice_step(top);
    top = ceil(top / step) * step;
    unit = t->peak >= 1e9 ? 1e9 : top >= 1e6 ? 1e6 : 1e3;     /* the same as the figures above use */
    uname = unit == 1e9 ? "Gbps" : unit == 1e6 ? "Mbps" : "Kbps";
    gx0 = x0 + 92; x1 -= 32; gy1 = y1 - 72; gy0 = y0 + 58;
    if (has_loss) { loss_h = (gy1 - gy0) * 0.17f; gy0 += loss_h + 44; }
    if (gy1 - gy0 < 60 || x1 - gx0 < 100) return;

    /* the axes: up */
    cv_text(c, gx0, y1 - 44, FACE_REGULAR, 10, ALIGN_LEFT, k->soft, k->card, uname);
    for (v = 0; v <= top * 1.001; v += step) {
        float y = gy0 + (gy1 - gy0) * (float)(v / top);
        cv_box(c, gx0, y - 1, x1, y + 1, 0, k->grid, 1, k->card);
        sprintf(b, "%g", v / unit);
        cv_text(c, gx0 - 14, y - 9, FACE_REGULAR, 10, ALIGN_RIGHT, k->soft, k->card, b);
    }
    /* and along */
    tstep = span <= 12 ? 1 : span <= 25 ? 2 : span <= 65 ? 5 : span <= 130 ? 10 : span <= 330 ? 30 : span <= 660 ? 60 : (float)nice_step(span);
    while ((x1 - gx0) * tstep / span < 56) tstep *= 2;
    for (v = 0; v <= span * 1.001; v += tstep) {
        float x = gx0 + (x1 - gx0) * (float)(v / span);
        cv_box(c, x - 1, y0 + 52, x + 1, y0 + 58, 0, k->faint, 1, k->card);
        sprintf(b, v + tstep > span * 1.001 ? "%g s" : "%g", v);
        cv_text(c, x, y0 + 24, FACE_REGULAR, 10, ALIGN_CENTRE, k->soft, k->card, b);
    }
    /* the key */
    {
        float x = x1;
        for (way = 1; way >= 0; way--) {
            if (!(way ? t->receives : t->sends)) continue;
            strcpy(b, way ? "Receiving" : "Sending");
            x -= cv_width(c, FACE_REGULAR, 10, b);
            cv_text(c, x, y1 - 44, FACE_REGULAR, 10, ALIGN_LEFT, k->soft, k->card, b);
            cv_box(c, x - 40, y1 - 38, x - 12, y1 - 32, 3, way ? k->rx : k->tx, 1, k->card);
            x -= 68;
        }
    }
    if (!t->n) {
        cv_text(c, (gx0 + x1) / 2, (gy0 + gy1) / 2, FACE_REGULAR, 14, ALIGN_CENTRE, k->faint, k->card,
                t->state == ST_WAITING ? "Waiting for a test to arrive" : t->state == ST_CONNECTING ? "Connecting" :
                t->state == ST_FAILED ? "No results" : t->state == ST_IDLE ? "Set up a test and press Start" : "");
        return;
    }

    p = malloc((t->n + 1) * sizeof *p);
    q = malloc((t->n * SUB + SUB) * sizeof *q);
    if (p && q) {
        /* each stream, faintly, when there are a few */
        if (ns > 1 && ns <= MAX_STREAMS && t->streams > 1)
            for (n = 0; n < ns; n++) {
                int rx = t->bidir ? (n >= t->streams) != t->server : t->receives;
                for (i = 0; i < t->n; i++) {
                    p[i].x = gx0 + (x1 - gx0) * (t->s[i].t - t->s[i].dur / 2) / span;
                    p[i].y = gy0 + (gy1 - gy0) * (float)(t->s[i].stream[n] / top);
                }
                i = smooth(p, t->n, q);
                cv_line(c, q, i, 2.5f, rx ? k->rx : k->tx, 0.4f, k->card);
            }
        for (way = 1; way >= 0; way--) {        /* sending last, on top and thinner: both show where they agree */
            unsigned col = way ? k->rx : k->tx;
            if (!(way ? t->receives : t->sends)) continue;
            /* a point in the middle of each interval; the first and last reach out to its ends */
            for (i = n = 0; i < t->n; i++) {
                double y = way ? t->s[i].rx : t->s[i].tx;
                if (y < 0) continue;
                p[n].x = gx0 + (x1 - gx0) * (t->s[i].t - (i == t->n - 1 ? 0 : i == 0 ? t->s[i].dur : t->s[i].dur / 2)) / span;
                p[n++].y = gy0 + (gy1 - gy0) * (float)(y / top);
            }
            if (n == 1) { p[1] = p[0]; p[0].x = gx0; n = 2; }
            if (!n) continue;
            i = smooth(p, n, q);
            cv_area(c, q, i, gy0, gy1, col, t->bidir ? 0.34f : 0.5f, k->card);
            cv_line(c, q, i, 12, col, 0.16f, k->card);
            cv_line(c, q, i, t->bidir ? (way ? 9 : 4) : 5, col, 1, k->card);
            if (t->state == ST_RUNNING) {
                cv_dot(c, p[n - 1].x, p[n - 1].y, 15, col, 0.25f, k->card);
                cv_dot(c, p[n - 1].x, p[n - 1].y, 8, k->ink, 1, k->card);
                cv_dot(c, p[n - 1].x, p[n - 1].y, 5, col, 1, k->card);
            }
        }
    }
    free(p); free(q);

    /* datagrams lost, as bars below */
    if (has_loss) {
        float b0 = y0 + 58, worst = 1;
        for (i = 0; i < t->n; i++) if (t->s[i].loss > worst) worst = t->s[i].loss;
        sprintf(b, "Lost, %% (full height %.*f)", worst < 10 ? 1 : 0, worst);
        cv_text(c, gx0, b0 + loss_h + 8, FACE_REGULAR, 9, ALIGN_LEFT, k->soft, k->card, b);
        cv_box(c, gx0, b0 - 1, x1, b0 + 1, 0, k->grid, 1, k->card);
        for (i = 0; i < t->n; i++) {
            float a = gx0 + (x1 - gx0) * (t->s[i].t - t->s[i].dur) / span, e = gx0 + (x1 - gx0) * t->s[i].t / span;
            if (t->s[i].loss > 0) cv_box(c, a + 2, b0, e - 2, b0 + fmaxf(loss_h * t->s[i].loss / worst, 3), 0, k->warn, 0.9f, k->card);
        }
    }
}

void view_draw(canvas *c, const test *t, int w, int h, int theme, const char *own, int own_port) {
    const theme_t *k = &themes[theme == THEME_LIGHT];
    const float m = 24, g = 16;
    float y = h - m, top_h, x, tw, size;
    char b[200], v[40], u[12];
    const sample *last = t->n ? t->s + t->n - 1 : NULL;
    int done = t->state == ST_DONE || (t->state == ST_FAILED && t->n), i;
    unsigned dot;
    const char *status;

    cv_box(c, 0, 0, w, h, 0, k->page, 1, k->page);

    /* who with, and how it's going */
    status = t->state == ST_RUNNING ? "Running" : t->state == ST_DONE ? "Finished" : t->state == ST_CONNECTING ? "Connecting" :
             t->state == ST_WAITING ? "Waiting" : t->state == ST_FAILED ? "Stopped" : "Ready";
    dot = t->state == ST_RUNNING ? 0x34D399 : t->state == ST_FAILED ? k->warn : k->faint;
    x = w - m - cv_width(c, FACE_REGULAR, 11, status);
    cv_text(c, x, y - 28, FACE_REGULAR, 11, ALIGN_LEFT, k->soft, k->page, status);
    cv_dot(c, x - 16, y - 20, 7, dot, 1, k->page);
    if (*t->peer) snprintf(b, sizeof b, "%s %s", !t->server ? (t->bidir ? "To and from" : t->sends ? "To" : "From") : (t->bidir ? "With" : t->sends ? "To" : "From"), t->peer);
    else if (t->state == ST_WAITING) snprintf(b, sizeof b, "Server at %s, port %d", own, own_port);
    else strcpy(b, "iPerf3");
    fit(c, m, y - 30, FACE_BOLD, 15, k->ink, k->page, b, x - 60 - m);
    if (*t->peer) {
        i = snprintf(b, sizeof b, "%s, port %d   \xb7   %s   \xb7   %d stream%s", t->server ? "Server" : "Client", t->port, t->udp ? "UDP" : "TCP", t->streams, t->streams == 1 ? "" : "s");
        if (t->udp && t->target > 0) { fmt_rate(t->target, v, u); snprintf(b + i, sizeof b - i, " at %s %s", v, u); }
    } else strcpy(b, "Network speed, measured with iperf3");
    if (*t->error) snprintf(b, sizeof b, "%s", t->error);
    fit(c, m, y - 64, FACE_REGULAR, 10.5f, *t->error ? k->warn : k->soft, k->page, b, w - 2 * m);
    y -= 84;

    /* the big figures and the tiles */
    top_h = fminf(196, h * 0.24f);
    {
        float hw = (w - 2 * m) * (t->bidir ? 0.52f : 0.40f), gap = t->bidir ? hw / 2 : hw;
        const char *vals[4][3];
        char tb[4][2][40];
        double avg = t->sends && t->receives ? fmax(t->tx_avg, t->rx_avg) : t->sends ? t->tx_avg : t->rx_avg;
        card(c, k, m, y - top_h, m + hw, y);
        size = fminf(38, top_h / 5.2f);
        x = m + 24;
        for (i = 0; i < 2; i++) {
            double r;
            int none = !(t->sends || t->receives);
            if (!(i ? t->receives : t->sends) && !(none && i == 0)) continue;
            r = done ? (i ? t->rx_avg : t->tx_avg) : last ? (i ? last->rx : last->tx) : -1;
            snprintf(b, sizeof b, "%s%s", none ? "Speed" : i ? "Receiving" : done && t->udp && !t->server ? "Arrived" : "Sending", none ? "" : done ? ", average" : " now");
            headline(c, k, x, y - top_h + top_h * 0.2f, gap - 40, size, i ? k->rx : k->tx, b, r);
            x += gap;
        }
        /* average (lowest once the average is the headline), peak, total, time */
        vals[0][0] = done ? "Lowest" : "Average";
        vals[1][0] = "Peak"; vals[2][0] = "Transferred"; vals[3][0] = "Time";
        if (t->n) {
            fmt_rate(done ? t->low : avg, tb[0][0], tb[0][1]);
            fmt_rate(t->peak, tb[1][0], tb[1][1]);
            fmt_bytes(t->tx_bytes + t->rx_bytes, tb[2][0]);
            { char *sp = strchr(tb[2][0], ' '); strcpy(tb[2][1], sp + 1); *sp = 0; }
            sprintf(tb[3][0], "%.0f", test_time(t));
            if (t->duration > 0 && !done) sprintf(tb[3][1], "of %d s", t->duration); else strcpy(tb[3][1], "s");
        } else for (i = 0; i < 4; i++) { strcpy(tb[i][0], "-"); tb[i][1][0] = 0; }
        x = m + hw + g;
        tw = (w - m - x - g) / 2;
        for (i = 0; i < 4; i++) {
            float tx = x + (i & 1) * (tw + g), th = (top_h - g) / 2, ty = i < 2 ? y - th : y - top_h;
            tile(c, k, tx, ty, tx + tw, ty + th, vals[i][0], tb[i][0], tb[i][1]);
        }
    }
    y -= top_h + g;

    graph(c, k, t, m, m + 40, w - m, y);

    /* what else is known */
    b[0] = 0;
    i = 0;
#define ADD(...) i += snprintf(b + i, i < (int)sizeof b ? sizeof b - i : 0, __VA_ARGS__)
#define SEP (i ? "   \xb7   " : "")
    if (t->udp && t->jitter >= 0) ADD("%sJitter %.3f ms", SEP, t->jitter);
    if (t->udp && t->packets) ADD("%sLost %ld of %ld datagrams (%.2f%%)", SEP, t->lost, t->packets, t->loss);
    if (!t->udp && t->retransmits >= 0) ADD("%sRetransmits %ld", SEP, t->retransmits);
    if (t->rtt >= 0.01) ADD("%sRound trip %.2f ms", SEP, t->rtt);
    if (t->remote_cpu >= 0) ADD("%sCPU at the other end %.0f%%", SEP, t->remote_cpu);
    if (*t->when) ADD("%s%s", SEP, t->when);
    fit(c, m, m, FACE_REGULAR, 10, k->soft, k->page, b, w - 2 * m);
}

void view_grip(canvas *c, int w, int theme) {
    const theme_t *k = &themes[theme == THEME_LIGHT];
    int i, j;
    for (i = 0; i < 3; i++) for (j = 0; j <= i; j++) cv_dot(c, w - 28 + i * 9, 10 + j * 9, 2.2f, k->faint, 1, k->page);
}
