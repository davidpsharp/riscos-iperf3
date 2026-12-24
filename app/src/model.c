/* See model.h.  RISC OS port, copyright David Sharp 2026. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cjson.h"
#include "model.h"

void test_clear(test *t) {
    sample *s = t->s;
    int max = t->max;

    memset(t, 0, sizeof *t);
    t->s = s; t->max = max;
    t->retransmits = -1;
    t->jitter = t->remote_cpu = -1;
    t->streams = 1;
}

static double num(const cJSON *o, const char *k, double none) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(i) ? i->valuedouble : none;
}
static const char *str(const cJSON *o, const char *k) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(i) ? i->valuestring : NULL;
}
static int is_true(const cJSON *o, const char *k) { return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, k)); }
static const cJSON *get(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

static void started(test *t, const cJSON *d) {
    const cJSON *ts = get(d, "test_start"), *to = get(d, "connecting_to"), *from = get(d, "accepted_connection");
    const cJSON *first = cJSON_GetArrayItem(get(d, "connected"), 0);
    const char *h;
    int server = t->server, reverse;

    test_clear(t);
    t->server = server || from;
    t->state = ST_RUNNING;
    h = str(to ? to : from ? from : first, to || from ? "host" : "remote_host");
    /* a server on an IPv6 socket gives IPv4 addresses as ::ffff:1.2.3.4 */
    if (h && !strncmp(h, "::ffff:", 7)) h += 7;
    snprintf(t->peer, sizeof t->peer, "%s", h ? h : "?");
    t->port = (int)num(to ? to : first, to ? "port" : "local_port", 0);
    h = str(ts, "protocol");
    t->udp = h && !strcmp(h, "UDP");
    t->streams = (int)num(ts, "num_streams", 1);
    t->duration = (int)num(ts, "duration", 0);
    t->target = num(ts, "target_bitrate", 0);
    t->bidir = num(ts, "bidir", 0) != 0;
    reverse = num(ts, "reverse", 0) != 0;
    t->sends = t->bidir || reverse == t->server;
    t->receives = t->bidir || reverse != t->server;
    {
        time_t now = time(NULL);
        strftime(t->when, sizeof t->when, "%d %b %Y %H:%M", localtime(&now));
    }
}

static void add_sum(sample *s, test *t, const cJSON *sum) {
    double bps = num(sum, "bits_per_second", 0), bytes = num(sum, "bytes", 0);

    if (is_true(sum, "sender")) {
        s->tx = bps; t->tx_bytes += bytes;
        if (get(sum, "retransmits")) t->retransmits = (t->retransmits < 0 ? 0 : t->retransmits) + (long)num(sum, "retransmits", 0);
    } else {
        s->rx = bps; t->rx_bytes += bytes;
        if (get(sum, "jitter_ms")) {
            s->jitter = (float)num(sum, "jitter_ms", 0); s->loss = (float)num(sum, "lost_percent", 0);
            t->jitter = s->jitter;
            t->lost += (long)num(sum, "lost_packets", 0); t->packets += (long)num(sum, "packets", 0);
            t->loss = t->packets ? 100.0 * t->lost / t->packets : 0;
        }
    }
}

static int interval(test *t, const cJSON *d) {
    const cJSON *sum = get(d, "sum"), *rev = get(d, "sum_bidir_reverse"), *st;
    sample s;
    int i = 0;
    double best, start;

    if (!sum || is_true(sum, "omitted")) return 0;
    memset(&s, 0, sizeof s);
    s.tx = s.rx = -1; s.jitter = s.loss = -1;
    start = num(sum, "start", 0);
    s.t = (float)num(sum, "end", 0);
    s.dur = (float)num(sum, "seconds", 0);
    add_sum(&s, t, sum);
    if (rev) add_sum(&s, t, rev);
    /* A server's last interval can be a fraction of a millisecond: count it, but don't plot it */
    if (t->n && s.dur < t->s[0].dur * 0.4f) return 1;
    cJSON_ArrayForEach(st, get(d, "streams"))
        if (i < MAX_STREAMS) s.stream[i++] = num(st, "bits_per_second", 0);
    if (t->n == t->max) {
        sample *q = realloc(t->s, (t->max ? t->max * 2 : 128) * sizeof *q);
        if (!q) return 0;
        t->s = q;
        t->max = t->max ? t->max * 2 : 128;
    }
    t->s[t->n++] = s;
    if (s.tx > t->tx_peak) t->tx_peak = s.tx;
    if (s.rx > t->rx_peak) t->rx_peak = s.rx;
    t->peak = t->tx_peak > t->rx_peak ? t->tx_peak : t->rx_peak;
    best = s.tx > s.rx ? s.tx : s.rx;
    if (t->n == 1 || best < t->low) t->low = best;
    (void)start;
    if (s.t > 0) { t->tx_avg = t->tx_bytes * 8 / s.t; t->rx_avg = t->rx_bytes * 8 / s.t; }
    return 1;
}

static void ended(test *t, const cJSON *d) {
    const cJSON *sent = get(d, "sum_sent"), *recv = get(d, "sum_received"), *st, *cpu;
    const cJSON *rsent = get(d, "sum_sent_bidir_reverse"), *rrecv = get(d, "sum_received_bidir_reverse");
    const cJSON *mine_in = t->bidir ? (t->server ? recv : rrecv) : recv, *mine_out = t->bidir ? (t->server ? rsent : sent) : sent;
    double v, rtts = 0;
    int nrtt = 0;

    if (t->state == ST_FAILED) return;
    if (!sent && !recv && !get(d, "sum")) return;     /* after an error it's empty */
    /* The receiving end's count is what got there, so it's the one to quote. A server has only its own. */
    if (t->sends && !t->server) {
        const cJSON *far = t->bidir ? recv : recv;
        if ((v = num(far, "bits_per_second", 0)) > 0) { t->tx_avg = v; t->tx_bytes = num(far, "bytes", t->tx_bytes); }
        else if ((v = num(mine_out, "bits_per_second", 0)) > 0) t->tx_avg = v;
    }
    if (t->receives && (v = num(mine_in, "bits_per_second", 0)) > 0) {
        t->rx_avg = v; t->rx_bytes = num(mine_in, "bytes", t->rx_bytes);
    }
    /* Whichever end sent on a system that counts retransmissions */
    if (get(sent, "retransmits") && !t->bidir) t->retransmits = (long)num(sent, "retransmits", 0);
    if (t->bidir && get(rsent, "retransmits")) t->retransmits = (long)num(rsent, "retransmits", 0);
    cJSON_ArrayForEach(st, get(d, "streams")) {
        v = num(get(st, "sender"), "mean_rtt", 0);
        if (v > 0) { rtts += v; nrtt++; }
    }
    if (nrtt) t->rtt = rtts / nrtt / 1000;
    if (t->udp) {
        const cJSON *u = t->bidir ? mine_in : recv ? recv : get(d, "sum");
        if (u && num(u, "packets", 0) > 0) {
            t->jitter = num(u, "jitter_ms", -1);
            t->lost = (long)num(u, "lost_packets", 0); t->packets = (long)num(u, "packets", 0);
            t->loss = num(u, "lost_percent", 0);
        }
    }
    cpu = get(d, "cpu_utilization_percent");
    /* RISC OS at the other end sends 0: it can't tell */
    if (cpu && (v = num(cpu, "remote_total", 0)) > 0) t->remote_cpu = v;
    t->state = ST_DONE;
}

int test_line(test *t, const char *line) {
    cJSON *j;
    const char *ev;
    const cJSON *d;
    int r = 1;

    while (*line == ' ' || *line == '\r') line++;
    if (*line != '{' || (j = cJSON_Parse(line)) == NULL) {
        /* before iperf3 starts (a missing module, say) there's only text */
        if (!strncmp(line, "iperf3: ", 8) && strstr(line, "error")) {
            snprintf(t->error, sizeof t->error, "%s", line + 8);
            t->state = ST_FAILED;
            return 1;
        }
        return 0;
    }
    ev = str(j, "event"); d = get(j, "data");
    if (!ev) r = 0;
    else if (!strcmp(ev, "start")) started(t, d);
    else if (!strcmp(ev, "interval")) r = interval(t, d);
    else if (!strcmp(ev, "end")) ended(t, d);
    else if (!strcmp(ev, "error")) {
        const char *m = cJSON_IsString(d) ? d->valuestring : "iperf3 reported an error", *why, *q;
        if (strstr(m, "unable to connect to server")) {
            /* iperf3's own is a long list of guesses, then the reason */
            for (why = m; (q = strstr(why, ": ")) != NULL; ) why = q + 2;
            if (strstr(why, "servname")) snprintf(t->error, sizeof t->error, "There's no computer of that name");
            else snprintf(t->error, sizeof t->error, "Couldn't connect (%s). Is iperf3 -s running there?", why);
        } else snprintf(t->error, sizeof t->error, "%s", m);
        t->state = ST_FAILED;
    } else r = 0;
    cJSON_Delete(j);
    return r;
}

void test_stopped(test *t) {
    int i;
    double v;

    *t->error = 0;
    t->state = ST_DONE;
    /* the last interval was cut short, so its speed means nothing */
    if (t->n > 1) t->n--;
    for (i = 0; i < t->n; i++) {
        v = t->s[i].tx > t->s[i].rx ? t->s[i].tx : t->s[i].rx;
        if (!i || v < t->low) t->low = v;
    }
}

float test_time(const test *t) { return t->n ? t->s[t->n - 1].t : 0; }

const char *test_direction(const test *t) { return t->bidir ? "Both ways" : t->sends ? "Sending" : "Receiving"; }

void fmt_rate(double bps, char *n, char *unit) {
    const char *u = "bps";
    if (bps >= 1e9) { bps /= 1e9; u = "Gbps"; }
    else if (bps >= 1e6) { bps /= 1e6; u = "Mbps"; }
    else if (bps >= 1e3) { bps /= 1e3; u = "Kbps"; }
    if (bps < 0) bps = 0;
    sprintf(n, bps < 9.995 ? "%.2f" : bps < 99.95 ? "%.1f" : "%.0f", bps);
    strcpy(unit, u);
}
void fmt_bytes(double b, char *out) {
    const char *u = "KB";
    b /= 1024;
    if (b >= 1024) { b /= 1024; u = "MB"; }
    if (b >= 1024) { b /= 1024; u = "GB"; }
    if (b >= 1024) { b /= 1024; u = "TB"; }
    sprintf(out, b < 9.995 ? "%.2f %s" : b < 99.95 ? "%.1f %s" : "%.0f %s", b, u);
}

typedef struct { char *p; size_t n, max; } out_t;
static void put(out_t *o, const char *f, ...) {
    va_list a;
    int k;
    va_start(a, f);
    k = vsnprintf(o->n < o->max ? o->p + o->n : NULL, o->n < o->max ? o->max - o->n : 0, f, a);
    va_end(a);
    if (k > 0) o->n += k;
}
/* These return the length needed, as snprintf does */
size_t test_csv(const test *t, char *buf, size_t size) {
    out_t o = {buf, 0, size};
    int i, k, ns = t->streams * (t->bidir ? 2 : 1);

    if (ns > MAX_STREAMS) ns = MAX_STREAMS;
    put(&o, "Seconds,Sending bps,Receiving bps");
    if (t->udp) put(&o, ",Jitter ms,Loss %%");
    if (ns > 1) for (k = 0; k < ns; k++) put(&o, ",Stream %d bps", k + 1);
    put(&o, "\n");
    for (i = 0; i < t->n; i++) {
        const sample *s = t->s + i;
        put(&o, "%.3f,", s->t);
        if (s->tx >= 0) put(&o, "%.0f", s->tx);
        put(&o, ",");
        if (s->rx >= 0) put(&o, "%.0f", s->rx);
        if (t->udp) { if (s->loss >= 0) put(&o, ",%.3f,%.3f", s->jitter, s->loss); else put(&o, ",,"); }
        if (ns > 1) for (k = 0; k < ns; k++) put(&o, ",%.0f", s->stream[k]);
        put(&o, "\n");
    }
    return o.n;
}
size_t test_text(const test *t, char *buf, size_t size) {
    out_t o = {buf, 0, size};
    char a[32], u[8];

    put(&o, "iPerf3 test, %s\n", t->when);
    put(&o, "%s %s, port %d\n", t->server ? "Server for" : "Client of", t->peer, t->port);
    put(&o, "%s, %s, %d stream%s, %.0f seconds\n", test_direction(t), t->udp ? "UDP" : "TCP", t->streams, t->streams == 1 ? "" : "s", test_time(t));
    if (t->sends) {
        fmt_rate(t->tx_avg, a, u); put(&o, "Sending:   average %s %s", a, u);
        fmt_rate(t->tx_peak, a, u); put(&o, ", peak %s %s", a, u);
        fmt_bytes(t->tx_bytes, a); put(&o, ", total %s\n", a);
    }
    if (t->receives) {
        fmt_rate(t->rx_avg, a, u); put(&o, "Receiving: average %s %s", a, u);
        fmt_rate(t->rx_peak, a, u); put(&o, ", peak %s %s", a, u);
        fmt_bytes(t->rx_bytes, a); put(&o, ", total %s\n", a);
    }
    if (t->retransmits >= 0) put(&o, "Retransmits: %ld\n", t->retransmits);
    if (t->rtt >= 0.01) put(&o, "Round trip: %.2f ms\n", t->rtt);
    if (t->udp && t->jitter >= 0) put(&o, "Jitter: %.3f ms, lost %ld of %ld (%.2f%%)\n", t->jitter, t->lost, t->packets, t->loss);
    if (t->remote_cpu >= 0) put(&o, "CPU at the other end: %.0f%%\n", t->remote_cpu);
    if (*t->error) put(&o, "Error: %s\n", t->error);
    return o.n;
}
