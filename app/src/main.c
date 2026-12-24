/* !iPerf3: iperf3 on the desktop.

   iperf3 runs in a TaskWindow and this reads its --json-stream output from the TaskWindow's
   messages, so the desktop carries on during a test whatever iperf3 is doing. (Linking
   libiperf in would mean cutting its blocking calls up between polls.)

   There's no figure for this machine's own CPU load: RISC OS keeps no such count, and
   working it out by polling flat out would take time from the test it was measuring.

   RISC OS port, copyright David Sharp 2026. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <unixlib/local.h>
#include <kernel.h>
#include <swis.h>
#include "canvas.h"
#include "model.h"
#include "view.h"
#ifndef IPERF_APP_VERSION
#define IPERF_APP_VERSION "0.1.0"
#endif

const char *const __dynamic_da_name = "iPerf3 heap";
int __dynamic_da_max_size = 128 * 1024 * 1024;
int __riscosify_control = __RISCOSIFY_NO_PROCESS;      /* filenames here are RISC OS ones */

#define APP "iPerf3"
#define TASK_WORD 0x4B534154
enum { Null = 0, Redraw = 1, Open = 2, Close = 3, Click = 6, DragEnd = 7, Key = 8, MenuSel = 9, Msg = 17, MsgRec = 18, MsgAck = 19 };
enum { M_Quit = 0, M_DataSave = 1, M_DataSaveAck = 2, M_DataLoad = 3, M_DataLoadAck = 4, M_ClaimEntity = 15, M_DataRequest = 16,
       M_PaletteChange = 9, M_ModeChange = 0x400C1, M_TaskCloseDown = 0x400C3, M_MenuWarning = 0x400C0,
       M_TWInput = 0x808C0, M_TWOutput = 0x808C1, M_TWMorio = 0x808C3, M_TWMorite = 0x808C4, M_TWEgo = 0x808C2 };

#define I_TEXT 1u
#define I_SPRITE 2u
#define I_BORDER 4u
#define I_HC 8u
#define I_VC 0x10u
#define I_FILL 0x20u
#define I_IND 0x100u
#define I_RIGHT 0x200u
#define I_TYPE(n) ((unsigned)(n) << 12)
#define I_ESG(n) ((unsigned)(n) << 16)
#define I_SEL (1u << 21)
#define I_SHADE (1u << 22)
#define COL(f, b) ((unsigned)(f) << 24 | (unsigned)(b) << 28)

static int task, icon_handle, setup_w = -1, result_w = -1, info_w = -1, save_w = -1, hist_w = -1;
static int menu_x, open_menu;      /* 1: icon bar, 2: results */
static int quitting;
static char app_dir[256];

static test cur;
static canvas *cv;
static int cv_w, cv_h, stale = 1, theme;
static int draw_cs, draws, show_cs, show_max;               /* how long drawing takes: for ro-run peek */

/* the TaskWindow */
static int child, child_id = 0x69500000, stop_at, running, user_stop;
static char *line;
static int line_n, line_max, got_json;
static char last_text[200];

/* settings, saved between runs */
static struct { int server, dir, udp, theme; char host[80], port[8], secs[8], streams[8], rate[8]; } set =
    {0, 0, 0, 0, "", "5201", "30", "1", "100"};
static char own_addr[32] = "";

/* --- small helpers --------------------------------------------------------------------- */

static void report(const char *m) {
    _kernel_oserror e;
    e.errnum = 0;
    snprintf(e.errmess, sizeof e.errmess, "%s", m);
    _swix(Wimp_ReportError, _INR(0, 2), &e, 1, APP);
}
static int bad(_kernel_oserror *e) { if (e) report(e->errmess); return e != NULL; }
static int now_cs(void) { int t = 0; _swix(OS_ReadMonotonicTime, _OUT(0), &t); return t; }

typedef struct { int *b, n, max; } win_t;
static void w_start(win_t *w, int width, int height, unsigned flags, const char *title, int bg, int max) {
    int *b = calloc(22 + 8 * max, 4);
    unsigned char *c = (unsigned char *)(b + 8);
    w->b = b; w->n = 0; w->max = max;
    b[2] = width; b[3] = height; b[6] = -1; b[7] = (int)flags;
    c[0] = 7; c[1] = 2; c[2] = 7; c[3] = (unsigned char)bg; c[4] = 3; c[5] = 1; c[6] = 12;
    b[11] = -height; b[12] = width;
    b[14] = I_TEXT | I_HC | I_VC | I_IND | I_FILL;
    b[15] = 3 << 12;
    b[16] = 1;
    b[18] = (int)title; b[19] = -1; b[20] = 120;
}
static int w_icon(win_t *w, int x, int y, int wd, int ht, unsigned flags, char *text, const char *valid, int len) {
    int *i = w->b + 22 + 8 * w->n;
    if (w->n == w->max) return -1;
    i[0] = x; i[1] = -y - ht; i[2] = x + wd; i[3] = -y;       /* y down from the top */
    i[4] = (int)(flags | I_IND); i[5] = (int)text; i[6] = valid ? (int)valid : -1;
    i[7] = len ? len : (int)strlen(text) + 1;
    return w->n++;
}
static int w_make(win_t *w) {
    int h = -1;
    w->b[21] = w->n;
    bad(_swix(Wimp_CreateWindow, _IN(1) | _OUT(0), w->b, &h));
    free(w->b);
    return h;
}
static void icon_flags(int w, int i, unsigned eor, unsigned clear) {
    int b[4] = {w, i, (int)eor, (int)clear};
    _swix(Wimp_SetIconState, _IN(1), b);
}
static int ticked(int w, int i) {
    int b[10] = {w, i};
    _swix(Wimp_GetIconState, _IN(1), b);
    return (b[6] & (int)I_SEL) != 0;
}
static void open_centred(int w) {
    int b[9], sw = 0, sh = 0, xe = 1, ye = 1, ww, wh;
    b[0] = w;
    _swix(Wimp_GetWindowState, _IN(1), b);
    if (!(b[8] & 1 << 16)) {
        _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 11, &sw); _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 12, &sh);
        _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 4, &xe); _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 5, &ye);
        sw = (sw + 1) << xe; sh = (sh + 1) << ye;
        ww = b[3] - b[1]; wh = b[4] - b[2];
        b[1] = (sw - ww) / 2; b[3] = b[1] + ww;
        b[2] = (sh - wh) / 2 + 40; b[4] = b[2] + wh;
        b[5] = b[6] = 0;
    }
    b[7] = -1;
    _swix(Wimp_OpenWindow, _IN(1), b);
}

/* This machine's address: the one it would use to reach the outside. Nothing is sent. */
static void find_own(void) {
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(9); a.sin_addr.s_addr = inet_addr("192.0.2.1");
    strcpy(own_addr, "this machine");
    if (s < 0) return;
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(s, (struct sockaddr *)&a, &n) == 0 && a.sin_addr.s_addr)
        snprintf(own_addr, sizeof own_addr, "%s", inet_ntoa(a.sin_addr));
    close(s);
}

static FILE *choices(const char *leaf, const char *mode) {
    char p[300], d[256] = "";
    int n = 0;
    const char *var = *mode == 'r' ? "Choices$Path" : "Choices$Write";
    if (_swix(OS_ReadVarVal, _INR(0, 4) | _OUT(2), var, d, sizeof d - 1, 0, 3, &n) != NULL) return NULL;
    if (*mode == 'r') snprintf(p, sizeof p, "Choices:%s.%s", APP, leaf);
    else {
        d[n] = 0;
        snprintf(p, sizeof p, "%s.%s", d, APP);
        _swix(OS_File, _IN(0) | _IN(1) | _IN(4), 8, p, 0);
        snprintf(p, sizeof p, "%s.%s.%s", d, APP, leaf);
    }
    return fopen(p, mode);
}
static void save_choices(void) {
    FILE *f = choices("Choices", "w");
    if (!f) return;
    fprintf(f, "server %d\ndirection %d\nudp %d\nlight %d\nhost %s\nport %s\nseconds %s\nstreams %s\nrate %s\n", set.server, set.dir, set.udp,
            theme, set.host, set.port, set.secs, set.streams, set.rate);
    fclose(f);
}
static void load_choices(void) {
    FILE *f = choices("Choices", "r");
    char b[160], k[20], v[80];
    if (!f) return;
    while (fgets(b, sizeof b, f)) {
        *v = 0;
        if (sscanf(b, "%19s %79s", k, v) < 1) continue;
#define NUM(n, x) else if (!strcmp(k, n)) x = atoi(v)
#define STR(n, x) else if (!strcmp(k, n)) snprintf(x, sizeof x, "%s", v)
        if (0) ;
        NUM("server", set.server); NUM("direction", set.dir); NUM("udp", set.udp); NUM("light", theme);
        STR("host", set.host); STR("port", set.port); STR("seconds", set.secs); STR("streams", set.streams); STR("rate", set.rate);
    }
    fclose(f);
}

/* --- history ------------------------------------------------------------------------------- */

#define HIST_MAX 200
#define HIST_ROW 44
static struct { char when[32], peer[48], way[24]; double tx, rx, peak; } hist[HIST_MAX];
static int hist_n;
static char hist_title[120] = "iPerf3 history";

static void load_history(void) {
    FILE *f = choices("History", "r");
    char b[300];
    if (!f) return;
    while (fgets(b, sizeof b, f)) {
        if (hist_n == HIST_MAX) { memmove(hist, hist + 1, (HIST_MAX - 1) * sizeof *hist); hist_n--; }
        if (sscanf(b, "%31[^\t]\t%47[^\t]\t%23[^\t]\t%lf\t%lf\t%lf", hist[hist_n].when, hist[hist_n].peer, hist[hist_n].way,
                   &hist[hist_n].tx, &hist[hist_n].rx, &hist[hist_n].peak) == 6) hist_n++;
    }
    fclose(f);
}
static void hist_extent(void) {
    int e[4] = {0, 0, 1300, 0}, b[9];
    int h = (hist_n + 2) * HIST_ROW;
    e[1] = -(h < 600 ? 600 : h);
    _swix(Wimp_SetExtent, _INR(0, 1), hist_w, e);
    b[0] = hist_w;
    _swix(Wimp_GetWindowState, _IN(1), b);
    if (b[8] & 1 << 16) { _swix(Wimp_OpenWindow, _IN(1), b); _swix(Wimp_ForceRedraw, _INR(0, 4), hist_w, 0, e[1], 1300, 0); }
}
static void add_history(void) {
    FILE *f;
    if (hist_n == HIST_MAX) { memmove(hist, hist + 1, (HIST_MAX - 1) * sizeof *hist); hist_n--; }
    snprintf(hist[hist_n].when, 32, "%s", *cur.when ? cur.when : "-");
    snprintf(hist[hist_n].peer, 48, "%s", *cur.peer ? cur.peer : "-");
    snprintf(hist[hist_n].way, 24, "%s%s", test_direction(&cur), cur.udp ? ", UDP" : "");
    hist[hist_n].tx = cur.sends ? cur.tx_avg : -1; hist[hist_n].rx = cur.receives ? cur.rx_avg : -1; hist[hist_n].peak = cur.peak;
    if ((f = choices("History", "a")) != NULL) {
        fprintf(f, "%s\t%s\t%s\t%.0f\t%.0f\t%.0f\n", hist[hist_n].when, hist[hist_n].peer, hist[hist_n].way, hist[hist_n].tx, hist[hist_n].rx, hist[hist_n].peak);
        fclose(f);
    }
    hist_n++;
    hist_extent();
}
static void hist_text(int x, int y, const char *s) {
    _swix(Wimp_TextOp, _INR(0, 5), 2, s, -1, -1, x, y);
}
static void redraw_history(int *b) {
    int more = 0;
    _swix(Wimp_RedrawWindow, _IN(1) | _OUT(0), b, &more);
    while (more) {
        int ox = b[1] - b[5], oy = b[4] - b[6], i;
        for (i = -1; i < hist_n; i++) {
            int y = oy - (i + 2) * HIST_ROW + 8, x = ox + 20;
            char n[32], u[8], s[48];
            if (y > b[10] || y + HIST_ROW < b[8]) continue;
            _swix(Wimp_TextOp, _INR(0, 2), 0, i < 0 ? 0x99000000 : 0, 0xFFFFFF00);
            if (i < 0) {
                hist_text(x, y, "When"); hist_text(x + 320, y, "Other end"); hist_text(x + 590, y, "Direction");
                hist_text(x + 810, y, "Average"); hist_text(x + 1100, y, "Peak");
                continue;
            }
#define H hist[hist_n - 1 - i]
            hist_text(x, y, H.when); hist_text(x + 320, y, H.peer); hist_text(x + 590, y, H.way);
            if (H.tx >= 0 && H.rx >= 0) {
                char n2[32], u2[8];
                fmt_rate(H.tx, n, u); fmt_rate(H.rx, n2, u2);
                if (strcmp(u, u2)) snprintf(s, sizeof s, "%s %s / %s %s", n, u, n2, u2); else snprintf(s, sizeof s, "%s / %s %s", n, n2, u);
            } else { fmt_rate(H.tx >= 0 ? H.tx : H.rx, n, u); snprintf(s, sizeof s, "%s %s", n, u); }
            hist_text(x + 810, y, s);
            fmt_rate(H.peak, n, u); snprintf(s, sizeof s, "%s %s", n, u); hist_text(x + 1100, y, s);
        }
        _swix(Wimp_GetRectangle, _IN(1) | _OUT(0), b, &more);
    }
}

/* --- the results window ----------------------------------------------------------------------- */

static char result_title[120] = "iPerf3 results";

static void draw_view(int w, int h) {
    if (!cv || cv_w != w || cv_h != h) {
        canvas_free(cv);
        cv = canvas_screen(w, h);
        cv_w = w; cv_h = h; stale = 1;
    }
    if (cv && stale) {
        int t0 = now_cs();
        canvas_begin(cv);
        view_draw(cv, &cur, w, h, theme, own_addr, atoi(set.port));
        view_grip(cv, w, theme);
        canvas_end(cv);
        draw_cs += now_cs() - t0; draws++;
        stale = 0;
    }
}
static void redraw_result(int *b) {
    int more = 0;
    int st[9];
    st[0] = result_w;
    _swix(Wimp_GetWindowState, _IN(1), st);
    draw_view(st[3] - st[1], st[4] - st[2]);
    _swix(Wimp_RedrawWindow, _IN(1) | _OUT(0), b, &more);
    while (more) {
        if (cv) canvas_plot(cv, b[1] - b[5], b[2]);
        _swix(Wimp_GetRectangle, _IN(1) | _OUT(0), b, &more);
    }
}
/* Something changed: draw it afresh off screen, then put it all up at once */
static void refresh(void) {
    int b[11], more = 0, t0;
    stale = 1;
    b[0] = result_w;
    _swix(Wimp_GetWindowState, _IN(1), b);
    if (!(b[8] & 1 << 16)) return;
    t0 = now_cs();
    draw_view(b[3] - b[1], b[4] - b[2]);
    b[4] -= b[2]; b[3] -= b[1];
    b[1] = 0; b[2] = -b[4]; b[4] = 0;
    _swix(Wimp_UpdateWindow, _IN(1) | _OUT(0), b, &more);
    while (more) {
        if (cv) canvas_plot(cv, b[1] - b[5], b[2]);
        _swix(Wimp_GetRectangle, _IN(1) | _OUT(0), b, &more);
    }
    show_cs += now_cs() - t0; if (now_cs() - t0 > show_max) show_max = now_cs() - t0;
}
static void open_result(int *b) {
    static int lw, lh;
    _swix(Wimp_OpenWindow, _IN(1), b);
    _swix(Wimp_GetWindowState, _IN(1), b);
    if (b[3] - b[1] != lw || b[4] - b[2] != lh) {       /* all of it depends on the size */
        lw = b[3] - b[1]; lh = b[4] - b[2];
        _swix(Wimp_ForceRedraw, _INR(0, 4), result_w, 0, -lh, lw, 0);
    }
}

static void make_result(void) {
    win_t w;
    int sw = 0, sh = 0, h;
    _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 11, &sw); _swix(OS_ReadModeVariable, _INR(0, 1) | _OUT(2), -1, 12, &sh);
    (void)sw; (void)sh;
    w_start(&w, 1400, 1000, 0xAF000002u, result_title, 255, 1);
    w.b[15] = 10 << 12;                     /* double clicks and the like: just tell us */
    w.b[10] = 0; w.b[11] = -4000; w.b[12] = 7000; w.b[13] = 0;
    ((short *)w.b)[34] = 940; ((short *)w.b)[35] = 660;     /* no smaller */
    h = w_make(&w);
    result_w = h;
}

/* --- the setup window ---------------------------------------------------------------------------- */

static char setup_title[120] = "iPerf3";
static char status_text[120] = "", own_text[100] = "", start_text[12] = "Start";
static int i_client, i_server, i_host, i_port, i_send, i_recv, i_both, i_tcp, i_udp, i_rate, i_secs, i_streams, i_start, i_status, i_own;
static int i_dep[12], n_dep;                /* only for a client */

#define LABEL(x, y, wd, s) w_icon(&w, x, y, wd, 44, I_TEXT | I_VC | I_RIGHT | COL(7, 1), s, NULL, 0)
#define NOTE(x, y, wd, s) w_icon(&w, x, y, wd, 44, I_TEXT | I_VC | COL(7, 1), s, NULL, 0)
#define RADIO(x, y, wd, s, g) w_icon(&w, x, y, wd, 44, I_TEXT | I_SPRITE | I_VC | I_TYPE(11) | I_ESG(g) | COL(7, 1), s, "Sradiooff,radioon", 0)
#define FIELD(x, y, wd, s, a) w_icon(&w, x, y, wd, 52, I_TEXT | I_BORDER | I_VC | I_FILL | I_TYPE(15) | COL(7, 0), s, a, sizeof s)

static void make_setup(void) {
    win_t w;
    w_start(&w, 900, 620, 0x87000012u, setup_title, 1, 40);
    LABEL(20, 24, 180, "Act as");
    i_client = RADIO(220, 24, 200, "Client", 1); i_server = RADIO(440, 24, 220, "Server", 1);
    LABEL(20, 88, 180, "Server");
    i_host = FIELD(220, 84, 400, set.host, "Pptr_write,4;KTA;A~ ");
    LABEL(630, 88, 80, "Port");
    i_port = FIELD(724, 84, 150, set.port, "Pptr_write,4;KTA;A0-9");
    LABEL(20, 160, 180, "Direction");
    i_send = RADIO(220, 160, 180, "Send", 2); i_recv = RADIO(410, 160, 200, "Receive", 2); i_both = RADIO(620, 160, 240, "Both ways", 2);
    LABEL(20, 224, 180, "Protocol");
    i_tcp = RADIO(220, 224, 180, "TCP", 3); i_udp = RADIO(410, 224, 130, "UDP", 3);
    NOTE(545, 224, 40, "at");
    i_rate = FIELD(594, 220, 130, set.rate, "Pptr_write,4;KTA;A0-9."); NOTE(738, 224, 120, "Mbps");
    LABEL(20, 292, 180, "Run for");
    i_secs = FIELD(220, 288, 130, set.secs, "Pptr_write,4;KTA;A0-9"); NOTE(364, 292, 150, "seconds");
    LABEL(500, 292, 210, "Streams");
    i_streams = FIELD(724, 288, 150, set.streams, "Pptr_write,4;KTA;A0-9");
    i_own = w_icon(&w, 30, 372, 840, 44, I_TEXT | I_VC | I_HC | COL(7, 1), own_text, NULL, sizeof own_text);
    i_status = w_icon(&w, 24, 432, 852, 56, I_TEXT | I_BORDER | I_VC | I_HC | COL(7, 1), status_text, "R2", sizeof status_text);
    i_start = w_icon(&w, 640, 520, 236, 76, I_TEXT | I_BORDER | I_VC | I_HC | I_FILL | I_TYPE(3) | COL(7, 1), start_text, "R6,3", sizeof start_text);
    setup_w = w_make(&w);
    i_dep[n_dep++] = i_host; i_dep[n_dep++] = i_send; i_dep[n_dep++] = i_recv; i_dep[n_dep++] = i_both; i_dep[n_dep++] = i_tcp;
    i_dep[n_dep++] = i_udp; i_dep[n_dep++] = i_secs; i_dep[n_dep++] = i_streams;
}
static void show_setup(void) {
    int i;
    snprintf(own_text, sizeof own_text, set.server ? "Others connect to %s, port %s" : "This machine is %s", own_addr, set.port);
    icon_flags(setup_w, i_own, 0, 0);
    icon_flags(setup_w, i_client, set.server ? 0 : I_SEL, I_SEL); icon_flags(setup_w, i_server, set.server ? I_SEL : 0, I_SEL);
    icon_flags(setup_w, i_send, set.dir == 0 ? I_SEL : 0, I_SEL); icon_flags(setup_w, i_recv, set.dir == 1 ? I_SEL : 0, I_SEL);
    icon_flags(setup_w, i_both, set.dir == 2 ? I_SEL : 0, I_SEL);
    icon_flags(setup_w, i_tcp, set.udp ? 0 : I_SEL, I_SEL); icon_flags(setup_w, i_udp, set.udp ? I_SEL : 0, I_SEL);
    for (i = 0; i < n_dep; i++) icon_flags(setup_w, i_dep[i], set.server ? I_SHADE : 0, I_SHADE);
    icon_flags(setup_w, i_rate, set.server || !set.udp ? I_SHADE : 0, I_SHADE);
    strcpy(start_text, running ? "Stop" : "Start");
    icon_flags(setup_w, i_start, 0, 0);
}
static void read_setup(void) {
    set.server = ticked(setup_w, i_server);
    set.dir = ticked(setup_w, i_both) ? 2 : ticked(setup_w, i_recv) ? 1 : 0;
    set.udp = ticked(setup_w, i_udp);
}
static void status(const char *s) {
    snprintf(status_text, sizeof status_text, "%s", s);
    icon_flags(setup_w, i_status, 0, 0);
}
static void show_status(void) {
    char b[160], n[32], u[8];
    if (cur.state == ST_CONNECTING) snprintf(b, sizeof b, "Connecting to %s", set.host);
    else if (cur.state == ST_WAITING) strcpy(b, "Waiting for a test to arrive");
    else if (cur.state == ST_FAILED) snprintf(b, sizeof b, "%s", cur.error);
    else if (cur.state == ST_RUNNING || cur.state == ST_DONE) {
        fmt_rate(cur.sends ? cur.tx_avg : cur.rx_avg, n, u);
        snprintf(b, sizeof b, "%s: %s %s on average", cur.state == ST_DONE ? "Finished" : test_direction(&cur), n, u);
    } else strcpy(b, "Ready");
    status(b);
}

/* --- running iperf3 ----------------------------------------------------------------------------------- */

static void send_child(int action, const char *data, int n) {
    int m[64] = {0};
    if (!child) return;
    m[0] = (28 + n) & ~3; m[4] = action;
    if (action == M_TWInput) { m[5] = n; memcpy(m + 6, data, n); }
    _swix(Wimp_SendMessage, _INR(0, 2), Msg, m, child);
}
static void stop_test(void) {
    if (!running) return;
    user_stop = 1;
    send_child(M_TWInput, "\x1b", 1);       /* Escape: iperf3 tells the other end it's going */
    stop_at = now_cs() + 200;
}
static void ended_test(void) {
    running = child = stop_at = 0;
    if (user_stop && !cur.n) test_clear(&cur);
    if (cur.state == ST_RUNNING) { cur.state = cur.n ? ST_DONE : ST_FAILED; if (cur.n) add_history(); }
    if (cur.state == ST_CONNECTING) {
        cur.state = ST_FAILED;
        snprintf(cur.error, sizeof cur.error, "%s", *last_text ? last_text : "iperf3 stopped before the test began");
    }
    if (cur.state == ST_WAITING) cur.state = ST_IDLE;
    show_setup(); show_status(); refresh();
}
static void start_test(void) {
    char c[400], a[200] = "";
    int secs = atoi(set.secs), streams = atoi(set.streams), port = atoi(set.port), t = 0;

    if (running) return;
    if (port < 1 || port > 65535) { report("The port must be from 1 to 65535 (iperf3's is 5201)."); return; }
    if (!set.server) {
        if (!*set.host) { report("Type the name or address of the computer running iperf3 -s in the Server box."); return; }
        if (streams < 1 || streams > MAX_STREAMS) { report("The number of streams must be from 1 to 16."); return; }
        if (secs < 1 || secs > 86400) { report("The time must be from 1 to 86400 seconds."); return; }
        if (set.udp && atof(set.rate) <= 0) { report("UDP needs a speed to send at, in Mbps."); return; }
    }
    test_clear(&cur);
    cur.server = set.server;
    if (set.server) cur.state = ST_WAITING;
    else {
        cur.state = ST_CONNECTING;
        snprintf(cur.peer, sizeof cur.peer, "%s", set.host);
        cur.port = port; cur.udp = set.udp; cur.streams = streams; cur.duration = secs;
        cur.bidir = set.dir == 2; cur.sends = set.dir != 1; cur.receives = set.dir != 0;
        if (set.udp) { cur.target = atof(set.rate) * 1e6; snprintf(a, sizeof a, " -u -b %sM", set.rate); }
        snprintf(a + strlen(a), sizeof a - strlen(a), " -c %s -t %d -P %d%s", set.host, secs, streams, set.dir == 2 ? " --bidir" : set.dir == 1 ? " -R" : "");
    }
    child_id++;
    snprintf(c, sizeof c, "TaskWindow \"Run <iPerf3$Dir>.iperf3 -p %d -i %s --json-stream --forceflush%s\" -wimpslot 8192K -name \"iperf3\" -quit -task &%08X -txt &%08X",
             port, set.server || secs <= 120 ? "0.5" : "1", set.server ? " -s" : a, task, child_id);
    line_n = got_json = 0; *last_text = 0;
    user_stop = 0;
    running = 1;                            /* its first messages can come before StartTask returns */
    if (strlen(c) > 250) { report("That address is too long."); running = 0; cur.state = ST_IDLE; return; }
    if (bad(_swix(Wimp_StartTask, _IN(0) | _OUT(0), c, &t))) { running = 0; cur.state = ST_IDLE; }
    save_choices();
    show_setup(); show_status();
    open_centred(result_w);
    refresh();
}
static void take_output(const char *p, int n) {
    int changed = 0, was;
    while (n--) {
        char ch = *p++;
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (line_n + 2 > line_max) {
                char *q = realloc(line, line_max = line_max ? line_max * 2 : 4096);
                if (!q) return;
                line = q;
            }
            line[line_n++] = ch;
            continue;
        }
        if (!line_n) continue;
        line[line_n] = 0; line_n = 0;
        was = cur.state;
        if (user_stop && was == ST_DONE) continue;
        if (test_line(&cur, line)) changed = 1;
        else if (*line != '{') snprintf(last_text, sizeof last_text, "%s", line);
        if (user_stop && cur.state == ST_FAILED && cur.n) test_stopped(&cur);
        if (cur.state != was && cur.state == ST_DONE) add_history();
    }
    if (changed) { show_status(); refresh(); }
}

/* --- saving, by dragging, by path and through the clipboard ------------------------------------------------ */

enum { SAVE_DRAW, SAVE_CSV, SAVE_TEXT };
static const struct { int type; const char *leaf, *title; char sprite[12]; } kinds[3] = {
    {0xAFF, "Graph", "Save graph", "file_aff"}, {0xDFE, "Results", "Save CSV", "file_dfe"}, {0xFFF, "Report", "Save text", "file_fff"}};
static int saving_drag, save_kind, save_ref, own_clip, clip_ref, clip_kind;
static char save_name[256], save_title[120], save_sprite[12];
static int i_sfile, i_sname, i_sok;

static int make_data(int kind, const void **data, int *size, canvas **keep, char **mem) {
    *keep = NULL; *mem = NULL;
    if (kind == SAVE_DRAW) {
        int w = 1400, h = 1000;
        if (cv) { w = cv_w; h = cv_h; }
        if ((*keep = canvas_drawfile(w, h)) == NULL) return 0;
        view_draw(*keep, &cur, w, h, theme, own_addr, atoi(set.port));
        *data = canvas_file(*keep, size);
        return *data != NULL;
    }
    *size = (int)(kind == SAVE_CSV ? test_csv(&cur, NULL, 0) : test_text(&cur, NULL, 0));
    if ((*mem = malloc(*size + 1)) == NULL) return 0;
    if (kind == SAVE_CSV) test_csv(&cur, *mem, *size + 1); else test_text(&cur, *mem, *size + 1);
    *data = *mem;
    return 1;
}
static int write_file(int kind, const char *path) {
    const void *d; int n, ok = 0; canvas *k; char *m;
    if (make_data(kind, &d, &n, &k, &m)) ok = !bad(_swix(OS_File, _INR(0, 2) | _INR(4, 5), 10, path, kinds[kind].type, d, (const char *)d + n));
    else report("There isn't enough memory to save this.");
    canvas_free(k); free(m);
    return ok;
}
static void make_save(void) {
    win_t w;
    w_start(&w, 480, 192, 0x84000012u, save_title, 1, 4);
    i_sfile = w_icon(&w, 190, 12, 100, 88, I_SPRITE | I_HC | I_VC | I_TYPE(6) | COL(7, 1), save_sprite, NULL, sizeof save_sprite);
    w.b[22 + 6] = 1;                        /* its sprite is in the Wimp's pool */
    i_sname = w_icon(&w, 16, 116, 300, 52, I_TEXT | I_BORDER | I_VC | I_FILL | I_TYPE(15) | COL(7, 0), save_name, "Pptr_write,4;KTA;A~ ", sizeof save_name);
    i_sok = w_icon(&w, 336, 108, 128, 68, I_TEXT | I_BORDER | I_VC | I_HC | I_FILL | I_TYPE(3) | COL(7, 1), "Save", "R6,3", 0);
    save_w = w_make(&w);
}
static void prepare_save(int kind) {
    save_kind = kind;
    strcpy(save_name, kinds[kind].leaf); strcpy(save_title, kinds[kind].title); strcpy(save_sprite, kinds[kind].sprite);
}
static const char *leaf(const char *p) {
    const char *q = p + strlen(p);
    while (q > p && q[-1] != '.' && q[-1] != ':') q--;
    return q;
}
static void shut_menu(void) { _swix(Wimp_CreateMenu, _IN(1), -1); open_menu = 0; }
static void save_click(void) {
    if (!strchr(save_name, '.') && !strchr(save_name, ':')) { report("To save, drag the icon to a directory display."); return; }
    if (write_file(save_kind, save_name)) shut_menu();
}
static void drag_save(void) {
    int b[10], s[9];
    s[0] = save_w; _swix(Wimp_GetWindowState, _IN(1), s);
    b[0] = save_w; b[1] = i_sfile; _swix(Wimp_GetIconState, _IN(1), b);
    s[5] = s[1] - s[5]; s[6] = s[4] - s[6];
    b[2] += s[5]; b[4] += s[5]; b[3] += s[6]; b[5] += s[6];
    saving_drag = 1;
    _swix(DragASprite_Start, _INR(0, 4), 0xC5, 1, save_sprite, b + 2, 0);
}
static void drag_done(void) {
    int p[5], m[64] = {0};
    saving_drag = 0;
    _swix(DragASprite_Stop, 0);
    _swix(Wimp_GetPointerInfo, _IN(1), p);
    if (p[3] == save_w) return;
    snprintf((char *)(m + 11), 200, "%s", leaf(save_name));
    m[0] = (44 + (int)strlen((char *)(m + 11)) + 4) & ~3;
    m[4] = M_DataSave; m[5] = p[3]; m[6] = p[4]; m[7] = p[0]; m[8] = p[1];
    m[9] = 20000; m[10] = kinds[save_kind].type;
    _swix(Wimp_SendMessage, _INR(0, 3), Msg, m, p[3], p[4]);
    save_ref = m[2];
}
static void copy_clip(void) {
    int m[6] = {24, 0, 0, 0, M_ClaimEntity, 4};
    _swix(Wimp_SendMessage, _INR(0, 2), Msg, m, 0);
    own_clip = 1;
}
static void clip_request(int *m) {
    int r[64] = {0}, i;
    if (!own_clip || !(m[9] & 4)) return;
    /* a graph to a program that would rather have one, else the figures as text */
    clip_kind = SAVE_TEXT;
    for (i = 10; i < 60 && m[i] != -1; i++) if (m[i] == 0xAFF) { clip_kind = SAVE_DRAW; break; } else if (m[i] == 0xFFF) break;
    r[0] = 56; r[3] = m[2]; r[4] = M_DataSave;
    r[5] = m[5]; r[6] = m[6]; r[7] = m[7]; r[8] = m[8]; r[9] = 20000; r[10] = kinds[clip_kind].type;
    strcpy((char *)(r + 11), "iPerf3");
    _swix(Wimp_SendMessage, _INR(0, 2), Msg, r, m[1]);
    clip_ref = r[2];
}

/* --- menus and the info window ----------------------------------------------------------------------------- */

static char v_name[] = "iPerf3", v_what[] = "Network speed tests with iperf3", v_who[] = "\xa9 David Sharp 2026", v_iperf[] = "ESnet's iperf 3.22.2, ported by David Sharp",
            v_ver[] = IPERF_APP_VERSION;
static char info_title[120] = "About this program";
static void make_info(void) {
    static char *const l[5] = {"Name", "Purpose", "Author", "Uses", "Version"}, *const v[5] = {v_name, v_what, v_who, v_iperf, v_ver};
    win_t w;
    int i;
    w_start(&w, 880, 308, 0x84000012u, info_title, 1, 10);
    for (i = 0; i < 5; i++) {
        w_icon(&w, 0, 8 + i * 60, 160, 52, I_TEXT | I_VC | I_RIGHT | COL(7, 1), l[i], NULL, 0);
        w_icon(&w, 168, 8 + i * 60, 704, 52, I_TEXT | I_VC | I_HC | I_BORDER | I_FILL | COL(7, 1), v[i], "R2", 0);    /* as Edit's: grey, not to type in */
    }
    info_w = w_make(&w);
}

typedef struct { int f, sub; unsigned icon; char text[12]; } mitem;
static struct { char title[12]; unsigned char col[4]; int width, height, gap; mitem it[10]; } menu_bar, menu_res;
static char *mtext(const char *s) { char *p = malloc(strlen(s) + 1); return p ? strcpy(p, s) : p; }
static void mset(mitem *i, const char *s, int sub, int flags) {
    int *d = (int *)i->text;
    i->f = flags; i->sub = sub; i->icon = I_TEXT | I_FILL | I_IND | COL(7, 0);
    d[0] = (int)mtext(s); d[1] = -1; d[2] = (int)strlen(s) + 1;
}
static void make_menus(void) {
    int i;
    memcpy(menu_bar.title, "iPerf3\0\0\0\0\0\0", 12); memcpy(menu_res.title, "iPerf3\0\0\0\0\0\0", 12);
    menu_bar.col[0] = menu_res.col[0] = 7; menu_bar.col[1] = menu_res.col[1] = 2; menu_bar.col[2] = menu_res.col[2] = 7; menu_bar.col[3] = menu_res.col[3] = 0;
    menu_bar.width = menu_res.width = 280; menu_bar.height = menu_res.height = 44;
    mset(menu_bar.it + 0, "Info", info_w, 0); mset(menu_bar.it + 1, "Help...", -1, 0); mset(menu_bar.it + 2, "New test...", -1, 0);
    mset(menu_bar.it + 3, "Results...", -1, 0); mset(menu_bar.it + 4, "History...", -1, 2); mset(menu_bar.it + 5, "Quit", -1, 0x80);
    mset(menu_res.it + 0, "Save graph", save_w, 8); mset(menu_res.it + 1, "Save CSV", save_w, 8); mset(menu_res.it + 2, "Save text", save_w, 8);
    mset(menu_res.it + 3, "Copy", -1, 2); mset(menu_res.it + 4, "Light colours", -1, 2); mset(menu_res.it + 5, "New test...", -1, 0);
    mset(menu_res.it + 6, "Stop", -1, 0x80);
    (void)i;
}
static void show_menu(int which, int x, int y) {
    if (which == 2) {
        int i;
        menu_res.it[4].f = 2 | (theme ? 1 : 0);
        for (i = 0; i < 4; i++) menu_res.it[i].icon = (menu_res.it[i].icon & ~I_SHADE) | (cur.n ? 0 : I_SHADE);
        menu_res.it[6].icon = (menu_res.it[6].icon & ~I_SHADE) | (running ? 0 : I_SHADE);
    }
    open_menu = which; menu_x = x;
    _swix(Wimp_CreateMenu, _INR(1, 3), which == 1 ? (void *)&menu_bar : (void *)&menu_res, x - 64, which == 1 ? 96 + 6 * 44 : y);
}
static void menu_choice(int *b) {
    int p[5], which = open_menu;
    _swix(Wimp_GetPointerInfo, _IN(1), p);
    if (which == 1) switch (b[0]) {
        case 1: _swix(Wimp_StartTask, _IN(0), "Filer_Run <iPerf3$Dir>.!Help"); break;
        case 2: find_own(); show_setup(); show_status(); open_centred(setup_w); break;
        case 3: open_centred(result_w); break;
        case 4: hist_extent(); open_centred(hist_w); break;
        case 5: quitting = 1; break;
    } else if (which == 2) switch (b[0]) {
        case 0: case 1: case 2: prepare_save(b[0]); report("To save, drag the icon to a directory display."); break;
        case 3: copy_clip(); break;
        case 4: theme = !theme; save_choices(); refresh(); break;
        case 5: show_setup(); show_status(); open_centred(setup_w); break;
        case 6: stop_test(); break;
    }
    if (p[2] == 1 && !quitting) show_menu(which, menu_x, p[1]);
}

/* --- events ------------------------------------------------------------------------------------------------- */

static void click(int *b) {
    int x = b[0], y = b[1], but = b[2], w = b[3], i = b[4];
    if (w == -2) {
        if (but == 2) show_menu(1, x, y);
        else if (but == 1) open_centred(result_w);
        else { find_own(); show_setup(); show_status(); open_centred(setup_w); if (!set.server) _swix(Wimp_SetCaretPosition, _INR(0, 5), setup_w, i_host, 0, 0, -1, (int)strlen(set.host)); }
    } else if (w == setup_w && but != 2) {
        if (i == i_client || i == i_server || i == i_tcp || i == i_udp || i == i_send || i == i_recv || i == i_both) {
            icon_flags(setup_w, i, I_SEL, I_SEL);
            read_setup(); show_setup();
        } else if (i == i_start) {
            read_setup();
            if (running) stop_test(); else start_test();
        }
    } else if (w == result_w && but == 2) show_menu(2, x, y);
    else if (w == result_w) {
        /* the grip in the corner: a window without scroll bars has no resize icon of its own */
        int s[9], d[14] = {0};
        s[0] = w;
        _swix(Wimp_GetWindowState, _IN(1), s);
        if (x > s[3] - 40 && y < s[2] + 40) { d[0] = w; d[1] = 2; _swix(Wimp_DragBox, _IN(1), d); }
    }
    else if (w == save_w) {
        if (i == i_sfile && (but == 64 || but == 16)) drag_save();
        else if (i == i_sok && (but == 4 || but == 1)) save_click();
    }
}

static void message(int *b) {
    if (b[1] == task && b[4] != M_ClaimEntity) return;
    switch (b[4]) {
    case M_Quit: quitting = 1; break;
    case M_ModeChange: canvas_free(cv); cv = NULL; stale = 1; break;
    case M_TWEgo: if (running && b[5] == child_id) child = b[1]; break;     /* it says who it is: the id we gave it */
    case M_TWOutput:
        if (running && (!child || b[1] == child)) { if (!child) child = b[1]; take_output((char *)(b + 6), b[5]); }
        break;
    case M_TWMorio: if (child && b[1] == child) ended_test(); break;
    case M_TaskCloseDown: if (child && b[1] == child) ended_test(); break;
    case M_MenuWarning:
        if (open_menu == 2 && b[8] >= 0 && b[8] <= 2) prepare_save(b[8]);
        _swix(Wimp_CreateSubMenu, _INR(1, 3), b[5], b[6], b[7]);
        break;
    case M_DataSaveAck: {
        int kind = b[3] == save_ref && save_ref ? save_kind : b[3] == clip_ref && clip_ref ? clip_kind : -1;
        if (kind < 0) break;
        if (write_file(kind, (char *)(b + 11))) {
            b[3] = b[2]; b[4] = M_DataLoad; b[10] = kinds[kind].type;
            _swix(Wimp_SendMessage, _INR(0, 2), Msg, b, b[1]);
            if (b[3] && kind == save_kind && save_ref) shut_menu();
        }
        save_ref = clip_ref = 0;
        break;
    }
    case M_ClaimEntity: if (b[1] != task && b[5] & 4) own_clip = 0; break;
    case M_DataRequest: clip_request(b); break;
    }
}

/* -c host, -s, -p, -t, -P, -R, --bidir, -u, -b Mbps: as iperf3's, and the test starts at once */
static int arguments(int n, char **v) {
    int i, go = 0;
    for (i = 1; i < n; i++) {
        const char *a = v[i], *next = i + 1 < n ? v[i + 1] : "";
#define TAKE(x) (snprintf(x, sizeof x, "%s", next), i++)
        if (!strcmp(a, "-c")) { TAKE(set.host); set.server = set.dir = set.udp = 0; go = 1; strcpy(set.streams, "1"); }
        else if (!strcmp(a, "-s")) { set.server = 1; go = 1; }
        else if (!strcmp(a, "-p")) TAKE(set.port);
        else if (!strcmp(a, "-t")) TAKE(set.secs);
        else if (!strcmp(a, "-P")) TAKE(set.streams);
        else if (!strcmp(a, "-b")) TAKE(set.rate);
        else if (!strcmp(a, "-R")) set.dir = 1;
        else if (!strcmp(a, "--bidir")) set.dir = 2;
        else if (!strcmp(a, "-u")) set.udp = 1;
        else if (!strcmp(a, "--light")) theme = 1;
        else if (!strcmp(a, "--dark")) theme = 0;
    }
    return go;
}

int main(int argc, char **argv) {
    static const int msgs[] = {M_DataSave, M_DataSaveAck, M_DataLoad, M_DataLoadAck, M_ClaimEntity, M_DataRequest, M_ModeChange, M_TaskCloseDown, M_MenuWarning,
                               M_TWOutput, M_TWMorio, M_TWEgo, 0};
    int ic[9] = {-1, 0, 0, 68, 68, 0x1700301A}, b[64], go, ev;
    win_t w;

    if (bad(_swix(Wimp_Initialise, _INR(0, 3) | _OUT(1), 310, TASK_WORD, APP, msgs, &task))) return 1;
    snprintf(app_dir, sizeof app_dir, "<iPerf3$Dir>");
    memcpy(ic + 6, "!iperf3\0\0\0\0\0", 12);
    if (bad(_swix(Wimp_CreateIcon, _IN(1) | _OUT(0), ic, &icon_handle))) return 1;
    test_clear(&cur);
    load_choices(); load_history(); find_own();
    go = arguments(argc, argv);
    make_setup(); make_result(); make_save(); make_info();
    w_start(&w, 1300, 600, 0xBF000002u & ~(1u << 30) , hist_title, 0, 1);
    hist_w = w_make(&w); hist_extent();
    make_menus();
    if (setup_w < 0 || result_w < 0) return 1;
    if (go) start_test();

    while (!quitting) {
        _swix(Wimp_PollIdle, _INR(0, 2) | _OUT(0), 0, b, now_cs() + (stop_at ? 10 : 100), &ev);
        switch (ev) {
        case Null: if (stop_at && now_cs() - stop_at > 0) { send_child(M_TWMorite, "", 0); stop_at = 0; } break;
        case Redraw: if (b[0] == result_w) redraw_result(b); else if (b[0] == hist_w) redraw_history(b); break;
        case Open: if (b[0] == result_w) open_result(b); else _swix(Wimp_OpenWindow, _IN(1), b); break;
        case Close: _swix(Wimp_CloseWindow, _IN(1), b); break;
        case Click: click(b); break;
        case DragEnd: if (saving_drag) drag_done(); break;
        case Key:
            if (b[0] == setup_w && b[6] == 13) { read_setup(); if (!running) start_test(); }
            else if (b[0] == setup_w && b[6] == 27) _swix(Wimp_CloseWindow, _IN(1), b);
            else if (b[0] == save_w && b[6] == 13) save_click();
            else _swix(Wimp_ProcessKey, _IN(0), b[6]);
            break;
        case MenuSel: menu_choice(b); break;
        case Msg: case MsgRec: message(b); break;
        }
    }
    if (running) { send_child(M_TWInput, "\x1b", 1); send_child(M_TWMorite, "", 0); }
    canvas_free(cv);
    _swix(Wimp_CloseDown, _INR(0, 1), task, TASK_WORD);
    return 0;
}
