# Live trace event additions

The STM32 frame keeps the existing `A5 5A` framing, 13-byte event records, and
CRC. Firmware now sends protocol version 2. The QNX collector continues to
accept version 1 frames as well as version 2.

| Wire type | Normalized event | Subject |
| --- | --- | --- |
| 1 | `SWITCH_IN` | Task ID |
| 2 | `SWITCH_OUT` | Task ID |
| 3 | `CYCLE_BEGIN` | Task ID |
| 4 | `CYCLE_END` | Task ID |
| 5 | `ISR_ENTER` | Interrupt ID (`7` is TIM7) |
| 6 | `ISR_EXIT` | Interrupt ID (`7` is TIM7) |
| 7 | `TRACE_LOSS` | Cumulative ring-buffer dropped-record count |

Each normalized event is forwarded as a UDP datagram in the existing
`timestamp_us,EVENT,id` format. A collector-detected damaged frame or
discontinuity is still represented by `GAP,-1`; a `TRACE_LOSS` event is
specifically a firmware ring-buffer overflow report.

TIM7 is configured as a separate 10 Hz demonstration interrupt. It is not the
1 kHz TIM6 HAL timebase or the FreeRTOS SysTick. Its handler records entry and
exit without calling FreeRTOS APIs or sending UART data. The task cycle markers
bracket the current periodic application tasks' GPIO-toggle work; they do not
represent deadline releases, blocking reasons, or a full job execution model.

The Qt timeline shows task scheduling intervals and interrupt entry/exit marks;
cycle markers are available in the event table. Interrupt marks are not drawn as
duration bars because this demonstration ISR is intentionally very short. A
trace-loss record or collector `GAP` invalidates the continuity of the
timeline.
