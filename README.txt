CSI 4900 | REAL-TIME TRACE VISUALIZATION AND TIMING ANALYSIS
University of Ottawa — Honours BSc Computer Science, Fall 2026
Team: Xavier Darboux and Zhixing (Macintosh) Chen
Supervisor: Mohamed Ali Ibrahim

PROJECT OVERVIEW
----------------
An embedded observability prototype connects an STM32 NUCLEO-L552ZE-Q
running FreeRTOS to a Raspberry Pi 4B running QNX 8, using a 3.3 V UART
link. The QNX collector validates and normalizes trace records, forwards
them over Ethernet/UDP, and a PC Qt/C++ application displays task
execution and interrupt activity.

MACINTOSH CHEN — INDIVIDUAL CONTRIBUTIONS
----------------------------------------
Primary focus: embedded systems integration, timing-analysis software,
trace reliability, and verification.

* QNX platform bring-up and troubleshooting: configured the Pi's remote
  development environment, investigated SSH recovery and persistent
  configuration, diagnosed UART2 device/pin and wiring issues, and
  documented reproducible recovery and test procedures.
* Portable timing analysis: developed the Macintosh R2 C11 metrics and
  diagnostics module, with single-core exclusive task/ISR/idle/unknown
  accounting, nested ISR handling, gap invalidation, and quality-aware
  results. Created normalized CSV fixtures and Qt-neutral export tools.
* Verification and test automation: contributed host regression cases,
  synthetic anomaly analysis, R1/R2 consistency tests and QNX AArch64
  cross-build procedures. Historical verification is listed below.
* Integration and reliability: reviewed Xavier's baseline implementation
  and contributed the v2 integration changes: paired TIM7 ISR hooks,
  cycle markers, interrupt-safe ring-buffer operations and overflow
  reporting; multi-frame UART parsing and fractional-cycle preservation;
  timestamped GAP records; session/sequence-aware UDP; and connection of
  live R2 summaries to the Qt viewer. These changes were developed in a
  separate review branch and merged through pull request #6.
* Technical communication: prepared architecture diagrams, integration
  documentation, presentation material and preliminary report content,
  explaining the difference between measured behavior and proposed
  functionality.

TEAM OWNERSHIP
--------------
Xavier implemented the baseline STM32/FreeRTOS application and trace
transport, QNX serial collector, initial Qt event viewer and subsequent
task timeline and timer-marker visualization, and conducted the physical
hardware demonstration. Macintosh's work extends and integrates these
components; it is not a claim of sole authorship of the entire system.
Protocol decisions, system integration and the final demonstration are
team responsibilities.

ENGINEERING EVIDENCE AND LIMITATIONS
------------------------------------
Historical project records document 22/22 bytes in a Pi UART2 loopback,
12/12 R1 native QNX smoke checks, 11/11 provisional UDP replay reception,
25 R2 host tests and 9 synthetic R1 anomaly cases, plus a successful
QNX AArch64 cross-build. These are earlier-stage results, not tests of
every change in the merged v2 revision.
The team reports that the physical end-to-end pipeline passed.
The exact tested software revision, measured ISR duration, clock
calibration, new regression results and fault-injection evidence have
not been independently recorded in this README. Live job-release,
deadline and blocking metrics are not inferred from cycle markers.
No guarantee of loss-free UDP delivery or hard end-to-end latency is
claimed.

TECHNOLOGIES AND EMPLOYMENT-RELEVANT SKILLS
-----------------------------------------
C11, C++17, Python, PowerShell, FreeRTOS, QNX 8, ARM Cortex-M,
STM32CubeIDE, Qt Widgets, QUdpSocket, UART, Ethernet/UDP, CRC-16,
embedded diagnostics, concurrency, cross-compilation, regression testing,
Git branching and code review.

REPOSITORY GUIDE
----------------
CSI4911/               STM32 firmware and instrumentation
macintosh-r2/          Timing analysis, collector, fixtures and tests
qt-udp-viewer/         Qt visualization and live R2 integration
macintosh-r2/docs/    Protocol and historical integration evidence

Key contribution history (Git commit prefixes):
  efb61c1  Isolated Macintosh R2 timing analysis and diagnostics
  2f48da7  Firmware v2 trace events and overflow reporting
  3a9b75c  UART collector, timestamp and UDP/R2 fixes
  23c39ca  Qt live R2 integration and protocol fixtures
  cc2ab79  Documentation and live accounting tests
  444aa8d  Merge into main (PR #6)

Build and deployment instructions:
  macintosh-r2/README.md
  macintosh-r2/docs/LIVE_TRACE_EVENT_PROTOCOL.md
  qt-udp-viewer/README.md

Updated 2026-12-15. Portfolio contribution summary; refer to source,
commits and test records for implementation details and evidence.
