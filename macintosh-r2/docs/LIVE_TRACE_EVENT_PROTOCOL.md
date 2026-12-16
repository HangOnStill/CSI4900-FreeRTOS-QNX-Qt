# Live trace protocol v2 — final source integration

## Source and serial records

NUCLEO-L552ZE-Q runs four periodic FreeRTOS application tasks. STM32 UART TX goes to Raspberry Pi 4B/QNX RX with common ground and 3.3 V logic. Verify board pin mappings before connecting; do not wire while powered. QNX forwards to PC/Qt via Ethernet/UDP.

A5 5A sync, little-endian header, uint32 frame sequence, 13-byte event records, CRC-16/CCITT-FALSE. The collector accepts v1 and v2; v2 is required for paired ISR timing and lifecycle records. Event numbers:

| Type | Meaning |
|---:|---|
| 1, 2 | SWITCH_IN, SWITCH_OUT |
| 3, 4 | CYCLE_BEGIN, CYCLE_END |
| 5, 6 | ISR_ENTER, ISR_EXIT |
| 7 | TRACE_LOSS (cumulative source drop count) |
| 8 | legacy TIMER_ISR (occurrence only) |
| 9, 10 | RELEASE, COMPLETE |
| 11, 12 | BLOCK, UNBLOCK |
| 13, 14 | MUTEX_TAKE, MUTEX_GIVE |

IDs: Sensor=1, Control=2, Logger=3, Communication=4, IDLE=5. ISR IDs 7 (TIM7, 10 Hz nominal) and 2 (TIM2, 5 Hz nominal). Verify frequencies and IDs on the actual target. ISR entry/exit bracket the HAL handler; outer architectural exception entry/exit are excluded and instrumentation overhead is included. TIM6 HAL tick is intentionally not traced as a third ISR. Nominal task periods: 100, 250, 500, 10 ms respectively.

Job RELEASE is generated on initial readiness or readiness after the instrumented periodic delay; if no delay occurs, the explicit application cycle-start fallback records immediate self-release. CYCLE_END is an explicit application-work completion marker; it produces job metrics only when a valid RELEASE is present. COMPLETE is also accepted. BLOCK/UNBLOCK bracket instrumented waiting/delay and readiness; MUTEX_TAKE/GIVE are filtered to the registered demonstration mutex. Parameter 1 identifies the shared mutex; parameter 0 denotes work delay. The normalized three-field schema intentionally reports task identity rather than arbitrary mutex identity. No semaphore or queue-event expansion is claimed. Runnable switch-outs are counted separately from blocking and completion; they are not proof of involuntary preemption in arbitrary applications.

All producers and consumer pop preserve PRIMASK. The cumulative overflow marker is inserted when a slot becomes available; saturation at UINT32_MAX is possible. Frame sequence gaps, corrupt frames, source-loss markers and network gaps invalidate continuity. Carry fractional DWT cycles; one counter wrap between observations is supported. Ambiguous resets and long discontinuities do not justify fabricated elapsed time.

## Collector and display

Local CSV: timestamp_us,EVENT,id. Default event UDP: timestamp_us,EVENT,id,session,sequence. The session ID changes on collector restart; sequence starts at one. Receiver establishes the initial baseline and rejects late/duplicate arrivals. A forward gap is missing-at-arrival, not a permanent packet-loss proof. No retransmission. A final lost datagram cannot always be inferred from event packets alone.

Native QNX collector now runs the same R2 engine as the PC. Native collection emits optional local diagnostics through --metrics-output and sends source snapshots with normal sequenced UDP. Fixture replay opts in with --metrics-output or --udp-metrics. Snapshots do not consume event sequence numbers:

- M2,session,last_event_sequence,elapsed_us,task_us,isr_us,idle_us,unknown_us,warnings,deadline_misses
- M2_TASK,session,last_event_sequence,task_id,jobs,total_job_cpu_us,total_response_us,total_block_us,max_jitter_us,deadline_misses,invalid_jobs

Periodic snapshots and a final snapshot on orderly termination are best effort; they do not establish reliable delivery. Qt maintains receiver-side analysis separately from source snapshots. It has bounded recent event history (500 events), two ISR lanes, mutex/wait markers, warning markers, batched refresh, pause, zoom, clear, CSV recording and time-paced CSV replay. Legacy three-field mode cannot detect network sequence gaps; the old marker cannot establish ISR duration.

R2 --live reports exclusive CPU accounting (task, ISR, idle, unknown), matched ISR duration, and explicit lifecycle-based job CPU time, response, blocking and release-interval jitter. Nominal relative deadlines equal configured periods; default jitter warning threshold 2 ms is an engineering configuration, not an independently certified target bound. Deadline warnings occur on the first observed event beyond a valid release plus its deadline, not necessarily at the exact deadline instant. Unknown/GAP intervals invalidate active jobs/ISR state. Strict offline R2 behavior is preserved. Source and receiver clocks are not synchronized by this protocol; Qt's receiver-to-widget-update timing is a local segment, not STM32-to-screen latency.

## Build and acceptance

- Clean STM32 project or portable helper: macintosh-r2/tools/build_arm_profiles.py.
- QNX: macintosh-r2/build_qnx.cmd using configured QNX SDP. Qt: qt-udp-viewer.pro with Qt Widgets/Network.
- Firmware default baud 115200; CSI4900_TRACE_UART_BAUD can select a faster supported setting. QNX --baud must match. Confirm target support and sustainable throughput rather than assume it; 115200 may saturate with expanded instrumentation.
- Example native run (replace PC address, verify cycles/us and baud): uart_collector_v1 --device /dev/ser2 --cycles-per-us 16 --baud 115200 --output decoded_events.csv --metrics-output r2_metrics.txt --udp-host PC_IPV4 --udp-port 5005 --duration-sec 1800
- Host fixtures: build_host.cmd (Windows), then python -m unittest discover -s tests -v; trace_metrics_v2 --live fixtures/live_config.csv decoded_events.csv 100000.
- See FINAL_SCOPE_AND_ACCEPTANCE.md for scope, evidence and target measurements still required. Do not conflate the older working physical path with an acceptance run of these updated sources.
