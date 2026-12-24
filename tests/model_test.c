/* Host test of the app's reading of real iperf3 output (tests/json).  Copyright David Sharp 2026. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "model.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", name, __LINE__, #x); bad = 1; } } while (0)
static test t;
static int feed(const char *name, int server, int stop_after) {
    char f[200]; static char l[70000]; FILE *h; int ends = 0;
    snprintf(f, sizeof f, "tests/json/%s.json", name); h = fopen(f, "r");
    if (!h) { printf("no %s\n", f); exit(1); }
    test_clear(&t); t.server = server;
    while (fgets(l, sizeof l, h)) { test_line(&t, l); if (strstr(l, "\"event\":\"end\"") && ++ends == stop_after) break; }
    fclose(h); return ends;
}
int main(void) {
    const char *name; char b[8000]; size_t n;
    feed(name = "send", 0, 0); CHECK(t.state == ST_DONE && t.sends && !t.receives && t.streams == 2 && t.n == 2);
    CHECK(t.tx_avg > 119e9 && t.tx_avg < 119.2e9 && t.retransmits == 4 && t.rtt > 0); CHECK(!strcmp(t.peer, "127.0.0.1") && t.port == 5298);
    n = test_csv(&t, b, sizeof b); CHECK(n == strlen(b)); test_text(&t, b, sizeof b); printf("%s\n", b);
    feed(name = "recv", 0, 0); CHECK(t.state == ST_DONE && !t.sends && t.receives && t.rx_avg > 1e9 && t.s[0].tx < 0);
    feed(name = "bidir", 0, 0); CHECK(t.state == ST_DONE && t.sends && t.receives && t.tx_avg > 1e9 && t.rx_avg > 1e9);
    feed(name = "udp", 0, 0); CHECK(t.udp && t.packets > 0 && t.jitter >= 0);
    feed(name = "udprecv", 0, 0); CHECK(t.udp && t.rx_avg > 9e6 && t.rx_avg < 1e7 && t.loss > 40 && t.loss < 51);
    feed(name = "server", 1, 1); CHECK(t.state == ST_DONE && t.server && t.receives && !t.sends && t.n == 2 && t.rx_avg > 100e9);
    feed(name = "server", 1, 2); CHECK(t.sends && !t.receives && t.tx_avg > 100e9);
    feed(name = "server", 1, 3); CHECK(t.bidir && t.tx_avg > 1e9 && t.rx_avg > 1e9);
    feed(name = "refused", 0, 0); CHECK(t.state == ST_FAILED && !strcmp(t.error, "Couldn't connect (Connection refused). Is iperf3 -s running there?"));
    feed(name = "send", 0, 0); test_stopped(&t); CHECK(t.state == ST_DONE && t.n == 1 && !*t.error);
    puts(bad ? "FAILED" : "model tests passed"); return bad;
}
