# Macintosh R2 timing engine and live integration candidate

This branch extends the December 15 hardware demonstration source with version 2 firmware instrumentation, loss-aware UART/UDP collection and a live Qt R2 summary. It is not a hardware-accepted release. See docs/LIVE_TRACE_EVENT_PROTOCOL.md for the actual event contract and limits.

Build: on Linux/macOS run sh build_host.sh, then python3 -m unittest discover -s tests -v. On Windows with GCC run build_host.cmd, then py -3 -m unittest discover -s tests -v. QNX: set QNX_SDP_DIR and run build_qnx.cmd. Rebuild STM32 firmware in STM32CubeIDE and Qt viewer in Qt Creator (Widgets and Network). All three targets must be rebuilt for version 2.

The QNX collector retains its executable name uart_collector_v1, and accepts v1/v2 frames. Use --fixture capture.bin for offline replay or --device /dev/ser2 for hardware; --cycles-per-us 16 is nominal and must be verified. Use --output decoded_events.csv for local CSV and --udp-host <PC IPv4> --udp-port 5005 for sequenced live transport. --udp-legacy enables the old three-field UDP format without network sequence tracking.

R2 strict offline tests remain separate. Run trace_metrics_v2 --live fixtures/live_config.csv decoded_events.csv 100000 for observed single-core CPU accounting. The live adapter accepts task switches, cycle markers, paired TIM7 interrupts, and loss records. It does not infer releases, deadlines or blocking reasons. Legacy TIMER_ISR markers cannot establish ISR duration. Idle classification depends on the actual firmware idle name. The Qt timeline retains the most recent 500 events; statistics accumulate within a collector session.

Historical evidence from the previous development stage: 22/22 local Pi UART loopback bytes, 12/12 R1 QNX smoke checks, 11/11 provisional UDP reception and 25 host regressions plus nine synthetic anomaly checks were documented before this branch. Xavier reported a hardware-to-Qt demonstration in December; these are not tests of this candidate. New host fixture tests are included; execution, STM32/Qt builds and QNX native acceptance remain to be recorded.

Project scope: no additional mutex/semaphore/queue instrumentation, priority-inheritance experiments, independent timer comparison or offline Qt statistics requirement. See docs/INTEGRATION_STATUS.md for historical context.


## Final source integration (2026-12-16)
The final scope, protocol, verified host/ARM results and target-only acceptance steps are recorded in [FINAL_SCOPE_AND_ACCEPTANCE.md](docs/FINAL_SCOPE_AND_ACCEPTANCE.md) and [LIVE_TRACE_EVENT_PROTOCOL.md](docs/LIVE_TRACE_EVENT_PROTOCOL.md). The host suite now has 40 passing tests. The historical handoff below/above should not be read as the current protocol specification.
