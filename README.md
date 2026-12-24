# iperf3 for RISC OS, with !iPerf3

Measure how fast your network really is, from RISC OS.

![!iPerf3 showing a finished test, sending and receiving at once](docs/iperf3-both-ways.png)

*!iPerf3 on RISC OS 5 on RoMac simultaneously sending and receiving to a Synology NAS*

- **iperf3**: ESnet's network speed test, version 3.22.2, ported to RISC OS. It works with iperf3 on Windows, macOS,
  Linux and other RISC OS machines.
- **!iPerf3**: a desktop app for it, with a live graph and current, average and peak speeds.

**[Download !iPerf3](https://github.com/davidpsharp/riscos-iperf3/releases/latest)**, or install iPerf3 with PackMan from
David Sharp's source, `https://davidsharp.com/riscos/pkg`.

## What !iPerf3 does
- Sends, receives, or both at once, over TCP or UDP, with up to 16 streams.
- Runs as a server too, showing each test that arrives.
- Keeps a history, and saves the graph as a Draw file and the figures as CSV or text.
- Has dark and light colours.

## What you need
- RISC OS 5 on ARMv7 or later (Raspberry Pi 2 onwards).
- The SharedUnixLibrary and ARMEABISupport modules, which PackMan can install.
- Another computer running iperf3.

## Using it
1. On the other computer, run `iperf3 -s`.
2. Click on !iPerf3's icon on the icon bar and choose **Client**.
3. Type the other computer's name or address in the **Server** box.
4. Choose **Send**, **Receive** or **Both ways**, and click on **Start**.

![!iPerf3's setup window, with the choices for a test](docs/iperf3-setup.png)

*The setup window. The line above Start shows what's happening: here, the other computer is busy with someone else's test.*

If the speed is much lower than you expect and the other computer runs Tailscale, use its network address (such as
192.168.1.20) rather than its name: the name can lead through Tailscale's slower, encrypted connection.

To test the other way round, choose **Server** and click on **Start**. The window shows the address to give iperf3 on
the other computer: `iperf3 -c <address>`.

iperf3 itself is `<iPerf3$Dir>.iperf3`, for use in a TaskWindow or a script, with its usual options.

## Limits
- RISC OS can't report its own CPU load or TCP retransmissions, so those figures only come from the other end.
- IPv4 only.

## Building it
You need Docker. `riscos/build.sh` builds iperf3, `app/build.sh` builds the app and `app/package.sh` makes the zip in
`dist/`. `iperf/` is iperf 3.22.2 with the RISC OS changes marked in the source: this repository's first commit is iperf
unmodified, so `git diff $(git rev-list --max-parents=0 HEAD) -- iperf` shows the whole port. The scripts in `tests/` that
run on a RISC OS machine need Rorth's `ro-run`; `tests/model.sh` runs by itself.

## Licences
!iPerf3 and the RISC OS changes are copyright David Sharp 2026, under the [BSD 3-Clause licence](LICENCE). iperf3 is
copyright The Regents of the University of California and others: see [iperf/LICENSE](iperf/LICENSE). This port isn't
connected with or endorsed by ESnet.
