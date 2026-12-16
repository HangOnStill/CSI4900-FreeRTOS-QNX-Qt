# CSI4900 — FreeRTOS / QNX / Qt

Fall 2026 Honours Project: Real-Time FreeRTOS Trace Visualization and Timing Analysis on NUCLEO-L552ZE-Q using Raspberry Pi 4 / QNX 8 and a PC/Qt frontend.

**Team:** Xavier Darboux and Macintosh Chen.

## Project architecture

NUCLEO-L552ZE-Q / FreeRTOS → 3.3 V UART → Raspberry Pi 4B / QNX → Ethernet / UDP → PC / Qt.

The integrated main branch contains Xavier's STM32 and Qt baseline and the Macintosh R2 timing analysis and v2 trace integration. The team reports a successful physical pipeline demonstration; the exact tested revision and quantitative evidence for the merged v2 changes remain to be recorded. See [individual contributions and portfolio overview](README.txt), [Macintosh R2 metrics and diagnostics](macintosh-r2/README.md), and the [live protocol contract](macintosh-r2/docs/LIVE_TRACE_EVENT_PROTOCOL.md).

**Development policy:** use review branches and pull requests; do not commit credentials, host keys, QNX boot images, unreviewed hardware logs, or generated build directories.
