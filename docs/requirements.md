# Syntropic System Monitor — Requirements

## Product

Syntropic System Monitor (SSM) is a Windows 10/11 x64 desktop tool for observing system and process performance, recording diagnostic sessions, and investigating resource pressure. It must distinguish unavailable readings from zero and present correlations as possible explanations rather than proven causes.

## Runtime and build

- C++20, Qt Widgets, CMake and Ninja; Windows 10/11 x64; MinGW 64-bit.
- SQLite storage; GPL-3.0; English interface; no network access at runtime.
- User-mode operation with optional administrator rights; documented Windows APIs only.
- Collection interval: 500–5000 ms, default 1000 ms. Collection must not block the GUI.
- History and database size must be bounded. Release packaging must include required Qt libraries/plugins.

## Measurements

- CPU total and logical processors, processor identity and history.
- Physical memory, commit charge, per-process working set/private bytes, and kernel pools.
- GPU engine load and dedicated/shared memory through PDH/DXGI where the OS exposes them.
- Disk read/write throughput, activity and volume free space.
- Network throughput by interface.
- Processes: PID and creation time, parent, image/path, CPU, memory, threads, handles, and I/O; searchable, sortable list and process tree.

Use GetSystemTimes, GetProcessTimes, GlobalMemoryStatusEx, GetPerformanceInfo, GetProcessMemoryInfo, GetProcessIoCounters, CreateToolhelp32Snapshot, QueryFullProcessImageNameW, GetLogicalProcessorInformationEx, GetIfTable2, PDH and DXGI as appropriate. Do not add a driver or inject into other processes.

## Diagnostics and data

Detect sustained CPU pressure, low available memory/high commit, high disk activity, unusual process resource use, and possible memory growth over time. Events have timestamps, durations, severity and actionable recommendations. Save and re-analyze sessions. Export JSON, CSV and HTML.

## Interface

Provide Overview, Processes, Performance, Timeline, Sessions, Reports, System and Settings views. Use Qt Widgets, QPainter charts, QAbstractTableModel/QTableView tables, dark/light themes and DPI scaling.

## Quality and delivery

Use RAII, smart pointers and thread-safe bounded buffers. Handle API failures, process exit and device changes. Target ordinary CPU overhead below 1% and memory below 80 MB before long history; document measured results from a benchmark. Deliver README, license, documentation and a Release x64 packaging path.
