# Macintosh R2 — QNX timing metrics and diagnostics

**CSI 4900 (Fall 2026), integration candidate — not a finished end-to-end release.** This folder contains the Macintosh-side portable C11 timing engine, a normalized event CLI, Qt-neutral JSONL/CSV exporter, timer-comparison harness, synthetic fixtures and tests. Xavier's firmware/collector/Qt work is not contained here.

## Build and test

On Windows with GCC in PATH:

```powershell
cd macintosh-r2
cmd /c build_host.cmd
py -3 -m unittest tests.test_metrics_v2 tests.test_qt_export_v2 tests.test_timer_reference_v2 tests.test_r1_r2_consistency tests.test_uart_udp -v
.\build\trace_metrics_v2_host.exe .\fixtures\config.csv .\fixtures\r2_nested_gap.csv 100
```

On Linux/macOS with a C compiler: `sh build_host.sh` followed by `python3 -m unittest discover -s tests -v` (note that the tests also require the host binaries to have the published `.exe` names). For QNX 8 on Windows, set `QNX_SDP_DIR` to the installed SDK root and run `build_qnx.cmd` — this builds AArch64 but does not certify native execution.

## STM32 v1 UART collector

The standalone collector decodes the current 13-byte v1 trace records,
including task switches and the periodic TIM7 interrupt marker. It validates
frame CRC and frame-sequence continuity and writes normalized
`timestamp_us,EVENT,id` lines for `metrics_cli_v2`:

```sh
build/uart_collector_v1 --device /dev/ser2 --output decoded_events.csv --cycles-per-us 16
./build/trace_metrics_v2 fixtures/config.csv decoded_events.csv 10000
```

For the first live STM32 → QNX → Windows network test, start the Windows receiver
in PowerShell from this directory:

```powershell
.\tools\receive_udp_events.ps1 -Port 5005
```

Allow inbound UDP on port `5005` in Windows Firewall for the direct Ethernet
network if prompted. On QNX, forward each decoded normalized event as one
newline-terminated ASCII UDP datagram (while still printing it locally):

```sh
./build/uart_collector_v1 --device /dev/ser2 --cycles-per-us 16 \
  --udp-host 169.254.208.246 --udp-port 5005
```

Replace the example host with the Windows PC's current Ethernet IPv4 address.
Each datagram contains one existing `timestamp_us,EVENT,id` record, such as
`1200,SWITCH_IN,1` or `1000000,TIMER_ISR,1`. The same UDP options can be used with `--fixture` for a
host-side forwarding test. UDP has no delivery guarantee; this step verifies
basic forwarding and does not provide Qt integration or packet acknowledgments.

Offline binary replay is also available:

```sh
build/uart_collector_v1 --fixture capture.bin --output decoded_events.csv
```

Task hashes for `SensorTask`, `ControlTask`, `LoggerTask`, and
`CommunicationTask` are mapped to R2 task IDs 1–4. Unknown hashes receive
additional stable IDs in first-observed order. Live execution is still hardware-
dependent; native QNX serial and STM32 timing conversion must be verified on the
target.

## Scope and data contract

Input: **validated, timestamp-ordered normalized microsecond events**, with explicit GAP on missing/corrupt frame or source overflow. Supported tokens: RELEASE, SWITCH_IN, SWITCH_OUT, COMPLETE, BLOCK, UNBLOCK, ISR_ENTER, ISR_EXIT, GAP. The optional `IDLE,<id>` configuration describes an observed idle actor. Unknown CPU time is never fabricated as idle. ISR inclusive durations and exclusive execution time differ under nesting. CPU/task/ISR/idle/unknown exclusive time sums to each window length.

The STM32 trace includes task switches and a periodic TIM7 interrupt marker. It does not instrument task releases/completions, interrupt nesting/duration, or synchronization, so those metrics cannot be inferred. The R1 analyzer included here is a test/reference component, not a production UART collector. The initial UDP prototype forwards the existing normalized CSV event lines; any production schema or expanded Qt integration requires joint review.

Offline exports: `docs/Step10_Export_Qt_Diagnostics.py` emits versioned `diagnostics.jsonl`, statistics, warnings and utilization CSVs. These are not yet implemented as live Qt panels. `docs/Step11_Timing_Reference_Compare.py` uses paired marker intervals and subtracts reference read overhead, but currently only synthetic example data exists. `docs/Step12_Run_Anomaly_Matrix.py` runs nine synthetic violation checks.

## Verification

**PASS:** host GCC and QNX AArch64 cross-build (local development environment); 25 host regressions and nine R1 anomaly fixtures; 22/22 physical Pi GPIO UART2 loopback from previous local work; preexisting R1 12/12 QNX smoke and 11/11 provisional UDP reception.

**PENDING/NOT TESTED:** native R2 on QNX (last attempt produced `SSHException: No existing session`), any live NUCLEO→QNX→Qt trace, Xavier's live Qt statistics panels, firmware ISR/mutex/semaphore/queue hooks, independent hardware timer validation, C0–C3 and 30-minute stability evaluation.

See `docs/INTEGRATION_STATUS.md` and `docs/R2_FIRMWARE_EVENTS_PROPOSAL.md`. No passwords, host-key pins, generated binaries or Pi boot image are committed.
