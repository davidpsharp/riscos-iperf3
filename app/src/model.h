/* One iperf3 test, built up from its --json-stream output. No RISC OS calls: tested on the host.
   RISC OS port, copyright David Sharp 2026. */
#ifndef MODEL_H
#define MODEL_H
#include <stddef.h>

#define MAX_STREAMS 16
enum { ST_IDLE, ST_CONNECTING, ST_WAITING, ST_RUNNING, ST_DONE, ST_FAILED };

typedef struct {
    float t;                        /* the end of the interval, seconds */
    float dur;
    double tx, rx;                  /* bits per second; below 0: none that way */
    float jitter, loss;             /* UDP being received: ms and %; below 0: none */
    double stream[MAX_STREAMS];
} sample;

typedef struct {
    int state, server;
    char peer[80];
    int port;
    int udp, bidir, sends, receives;    /* from this machine's side */
    int streams, duration;
    double target;                  /* UDP rate asked for, bits per second */
    sample *s;
    int n, max;
    double tx_bytes, rx_bytes;      /* so far, or the final totals */
    double tx_avg, rx_avg, peak, tx_peak, rx_peak, low;
    long retransmits;               /* below 0: not known */
    double rtt;                     /* ms, 0: not known */
    double jitter;                  /* below 0: not known */
    long lost, packets;
    double loss;
    double remote_cpu;              /* %, below 0: not known */
    char error[256];
    char when[32];
} test;

void test_clear(test *t);
/* One line of output. Returns 1 if anything changed. */
int test_line(test *t, const char *line);
/* The user stopped it: not a failure */
void test_stopped(test *t);
float test_time(const test *t);
size_t test_csv(const test *t, char *buf, size_t size);
size_t test_text(const test *t, char *buf, size_t size);
void fmt_rate(double bps, char *num, char *unit);
void fmt_bytes(double bytes, char *out);
const char *test_direction(const test *t);
#endif
