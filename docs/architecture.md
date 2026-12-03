# Architecture and Limitations

## Data flow

`WindowsSystemCollector` gathers a system snapshot through documented Win32, PDH, and DXGI APIs. `MonitorWorker` runs in a dedicated `QThread`: it polls the system, evaluates diagnostic rules, and writes snapshots and events to SQLite. Snapshots are sent to the GUI through queued signals; UI models and charts do not call system APIs.

`Core` contains snapshot types and counter-rate calculations. `Collectors` and `Platform` implement Windows data collection. `Monitoring` manages the sampling interval and bounded chart history. `Diagnostics` detects sustained conditions. `Storage` stores sessions in SQLite using transactions, WAL, retention, and a page-count limit. `Reporting` serializes reports. `UI` uses Qt model/view and draws history with `QPainter`.

Resource-card values fade smoothly over about 180 ms. The animation affects display only: snapshots, charts, diagnostics, and exports use the original measurements.

The GUI and monitoring thread each open their own SQLite connection; Qt SQL connections are not shared across threads. Measurement recording and diagnostics run in the monitoring thread. Session management, event loading, re-analysis, and export currently run synchronously in the GUI thread; very large saved sessions may temporarily delay the interface.

## Windows measurements

- Total CPU usage is calculated from `GetSystemTimes`; logical processor usage is read through PDH.
- RAM, commit charge, and kernel pools come from `GlobalMemoryStatusEx` and `GetPerformanceInfo`.
- Processes are enumerated through Toolhelp. CPU samples are matched by PID and creation time, so PID reuse does not attach old counters to a new process.
- Available GPU engine and disk counters are read through PDH. Counters depend on Windows and the driver; unavailable values remain `N/A`.
- DXGI enumerates hardware GPUs. `QueryVideoMemoryInfo` for the adapter and node 0 reports video-memory usage by the SSM process, not total memory used by all processes on the GPU.
- Network rates are calculated from interface octet deltas; the first sample after startup or an interface change is unavailable.
- A process may exit between enumeration and reading; protected processes may deny access to some fields.

When an API does not provide a measurement, the application leaves it empty or displays `N/A` instead of substituting zero. Collector errors are included in snapshots and exports.

## Diagnostics

`DiagnosticThresholds` define the duration for sustained high CPU usage, low available RAM combined with high commit, disk activity, and outlier processes. Private-byte growth is marked only as a possible leak. Session results depend on the sampling interval and API availability; they do not prove causation. Re-analysis applies the current rules to saved snapshots and replaces that session's events.

## Storage and reports

A working session is created at startup and closed on normal exit. By default, the database is limited to 512 MiB and retains data for 30 days; these values can be changed in Settings. Snapshots are saved in transactions. JSON stores unavailable measurements as `null`; CSV contains timestamps and primary and structured fields; HTML escapes user-provided text. Exports are written through an atomic file replacement.

Individual disks show free space by volume; read/write rates and activity come from the PDH `_Total` aggregate. These measurements alone do not identify which process caused the activity. Periodic API errors are visible in Timeline and session data.

## Build and distribution

Windows x64 with MinGW-w64 is supported. Build instructions are in the [README](../README.md). A portable release must include the Qt DLLs, QSQLITE plugin, and matching MinGW runtime. This repository does not include an automated packaging script.
