# CSI4900 Qt UDP Trace Viewer

This minimal Qt Widgets application listens for the QNX collector's normalized
UDP event lines on port 5005 and displays the most recent task-switch events.
It expects one ASCII datagram per line, in the form `timestamp_us,EVENT,id`.

## Build and run with Qt Creator

1. Open `qt-udp-viewer.pro` in Qt Creator.
2. Select the installed Qt 6.12.1 MinGW 64-bit kit and build the project.
3. Run the application. It must remain open while the QNX collector forwards
   events to the PC's Ethernet IP address on UDP port 5005.

The upper panel is a live task-execution timeline. Each task has its own row,
with colored bars for intervals between `SWITCH_IN` and `SWITCH_OUT`. Time runs
left to right over the latest five seconds, and a separate TIM7 row marks timer
interrupts. A warning appears if GAP records were received. Drag the divider to
resize the timeline and event table.

The table displays the timestamp, event type, task/source, and sender address.
It accepts `SWITCH_IN`, `SWITCH_OUT`, `TIMER_ISR`, and `GAP` records from the
collector. `TIMER_ISR` marks the periodic STM32 TIM7 interrupt (once per
second); it is an event marker, not a measured interrupt duration. The app
keeps the latest 500 valid events in both views.
