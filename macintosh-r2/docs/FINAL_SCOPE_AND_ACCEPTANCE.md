# CSI4900 — final scope and acceptance record
Date: 2026-12-16. Team: Xavier Darboux and Macintosh Chen.

## Supervisor-approved scope changes

The project member confirmed that all scope-change requests submitted to the supervisor were approved. The approved reductions cover queue/semaphore instrumentation and their anomaly cases, the priority-inheritance comparison/criterion, independent STM32 hardware-timer comparison, and offline Qt statistics. The source retains mutex instrumentation and the live timing analysis. Prior plan and correspondence remain the original record; this page records the member's approval confirmation, not a fabricated quotation from the supervisor.

## Implementation and evidence

| Requirement family | Source disposition | Evidence / limit |
|---|---|---|
| Four periodic tasks, scheduler trace | Implemented | ARM C0-C3 clean build/link; earlier physical pipeline reported working |
| Two periodic hardware ISR sources | TIM7 10 Hz + TIM2 5 Hz nominal, paired entry/exit | Clean ARM build; paired/nested host fixtures; actual interrupt frequencies and durations not measured on this revision |
| Mutex activity and blocked/ready transitions | Shared mutex; registered-mutex hooks; instrumented delay/ready events | ARM build, synthetic blocking/job fixture; actual target contention capture pending |
| UART framing, sequence and corruption | CRC-16, resynchronization, loss markers, multi-frame drain, fractional DWT conversion | Host replay and corruption/loss tests passed; actual baud/throughput must be checked |
| Live timing and deadlines | Explicit readiness/release, work completion, exclusive task/ISR/idle/unknown, job response/blocking/jitter, deadline warning | Host test with known deadline miss and blocked interval; no hardware deadline-miss run certified |
| Native QNX processing and Qt display | Collector-side R2, UDP source snapshots, receiver-side R2, two ISR lanes, wait/mutex and warning markers, controls and bounded history | Windows host collector and wire tests passed; current native QNX and Qt builds/deployment not run on available PC |
| Record/replay | Normalized CSV recording and time-paced replay; existing diagnostic exporters retained | Source implementation and prior host exporters; updated Qt recording/replay not runtime-tested |
| C0-C3 overhead study | Compile-time profiles and debugger-readable workload cycle counters, overload experiment flags | All four firmware profiles compiled and linked; physical measurements not yet recorded |
| Long-duration operation | Bounded native capture flag; no fixed 16-minute limit in live engine | Synthetic source duration of 1800 s passes; physical continuous 30-minute run not certified |
| End-to-end latency / bandwidth | Source and receiver metrics, source sequence/gap diagnostics; Qt receive-to-widget-update segment | Absolute STM32-to-screen latency needs common time reference or external measurement; no numerical physical result invented |
| Final demo and documentation | Working earlier physical path team-confirmed; architecture, test results, individual contribution and final report/presentation material | Actual demonstration recording and exact tested target revision must accompany final submission |

## Current local validation (2026-12-16)

Windows: clean GCC host build; **40/40 unittest cases passed**, including explicit lifecycle/deadline/blocked-time, multi-ISR exclusive accounting, binary v2 records, UART CRC recovery, sequenced UDP metric snapshots and 30-minute synthetic source-time accounting. This is not 30 minutes of physical operation.

ARM GNU 14.3.rel1: each of C0, C1, C2, C3 independently compiled all **44/44 translation units and linked**. The ELF files were not flashed. Text/data/BSS bytes:
- C0: 24176 / 96 / 43192
- C1: 25856 / 192 / 45752
- C2: 26208 / 192 / 45752
- C3: 26832 / 192 / 45864

These are build footprint figures, not runtime overhead. Existing hardware evidence: earlier Pi UART loopback 0/22 before correction and 22/22 after; earlier complete physical trace path team-confirmed. This does not certify the extended firmware or QNX/Qt runtime.

## Remaining target-only acceptance

Use the team hardware and native Qt/QNX kits. Keep the working earlier demo build available. Flash the updated firmware only with matching collector/viewer and confirmed wiring, clock and baud. Start with a short trace, then collect task/ISR/mutex events and one controlled deadline miss. Use CSI4900_OVERLOAD_EXPERIMENT=1 for long mutex hold and CSI4900_CPU_SPIN_ITERATIONS for calibrated CPU demand. Neither flag is a measured anomaly without a target run.

For C0-C3 use identical workloads, build settings, run length and initial state. Read debugWorkSamples, debugWorkCycleSum, debugWorkCycleMax and drop counters with target halted, document clock and profile. These are activation-span/cycle counters including scheduling and blocking, not exclusive CPU cycles. Compare means and maxima with C0; distinguish local drain from UART costs. For an actual 30-minute C3 run capture decoded events, R2 diagnostics, collector stderr, source overflow and GUI reception counters, and state the tested commit. If increasing baud, match firmware and QNX; report any overflow or missing frames.

For bandwidth derive rates from actual transmitted/captured bytes and elapsed wall time. For full end-to-end visualization latency use an agreed common-time or external capture procedure and state its uncertainty. The GUI's local update-delay segment is useful but not equivalent to source-to-screen latency. Do not present simulated timings or clean-build sizes as physical latency or overhead. A target experiment is necessary to claim these original retained evaluation requirements met.

## Reproduction

Run build_host.cmd and python -m unittest discover -s tests -v in macintosh-r2. Build ARM profiles with tools/build_arm_profiles.py --toolchain-bin PATH --out PATH. Build with the target SDP and Qt kit before deployment; consult LIVE_TRACE_EVENT_PROTOCOL.md. Use the older validated hardware demo if the extended version has not been accepted; label its revision accurately.
