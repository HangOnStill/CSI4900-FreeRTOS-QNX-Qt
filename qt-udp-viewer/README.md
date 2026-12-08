# CSI4900 Qt UDP Trace Viewer

This minimal Qt Widgets application listens for the QNX collector's normalized
UDP event lines on port 5005 and displays the most recent task-switch events.
It expects one ASCII datagram per line, in the form `timestamp_us,EVENT,id`.

## Build and run with Qt Creator

1. Open `qt-udp-viewer.pro` in Qt Creator.
2. Select the installed Qt 6.12.1 MinGW 64-bit kit and build the project.
3. Run the application. It must remain open while the QNX collector forwards
   events to the PC's Ethernet IP address on UDP port 5005.

The table displays the timestamp, event type, task ID/name, and sender address.
Only `SWITCH_IN`, `SWITCH_OUT`, and `GAP` records from the current collector
are accepted. The app keeps the latest 500 valid events in memory.
