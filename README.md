# CSI4900 — FreeRTOS / QNX / Qt

Fall 2026 Honours Project: Real-Time FreeRTOS Trace Visualization and Timing Analysis on NUCLEO-L552ZE-Q using Raspberry Pi 4 / QNX 8 and a PC/Qt frontend.

**Team:** Xavier Darboux and Macintosh Chen.

## Project architecture

NUCLEO-L552ZE-Q / FreeRTOS → 3.3 V UART → Raspberry Pi 4B / QNX → Ethernet / UDP → PC / Qt.

The repository integrates Xavier's STM32/Qt baseline and Macintosh's R2 timing analysis, v2 transport, lifecycle/mutex and dual-ISR instrumentation, QNX metric snapshots, Qt display/record/replay controls, and C0-C3 evaluation profiles. On December 16 the Windows host build and 40/40 tests passed; all four ARM profiles compiled 44/44 translation units and linked. The earlier physical path worked, but the extended revision has not been flashed or accepted on native QNX/Qt. The approved scope and evidence limits are in [final scope and acceptance](macintosh-r2/docs/FINAL_SCOPE_AND_ACCEPTANCE.md). See [individual contributions and portfolio overview](README.txt), [Macintosh R2 metrics and diagnostics](macintosh-r2/README.md), and the [live protocol contract](macintosh-r2/docs/LIVE_TRACE_EVENT_PROTOCOL.md).

**Development policy:** use review branches and pull requests; do not commit credentials, host keys, QNX boot images, unreviewed hardware logs, or generated build directories.
