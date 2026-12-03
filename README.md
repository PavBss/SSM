# Syntropic System Monitor

Syntropic System Monitor (SSM) is a Windows desktop utility for live resource monitoring, diagnostic session recording, and performance history review.

## Features

- Overview charts for CPU, memory, GPU, disks, and network interfaces.
- Searchable, sortable process table and PID/PPID tree with process details.
- SQLite history and diagnostic events, replay analysis, and JSON/CSV/HTML export.
- Rules for sustained CPU load, memory pressure, commit charge, disk activity, process outliers, and possible private-byte growth.
- 500–5000 ms sampling interval, bounded database and retention settings, Light and Dark themes.

SSM runs in user mode and does not require network access or administrator rights. Windows may restrict details for protected processes; unavailable values are shown as `N/A`. Diagnostic matches describe observed indicators and recommendations, not a confirmed root cause. See [architecture and limitations](docs/architecture.md).

<img width="1920" height="996" alt="изображение" src="https://github.com/user-attachments/assets/ee143a10-475a-4786-beb2-2e609be4ef4a" />

## Build

Supported target: Windows 10/11 x64, C++20, Qt 6 Widgets/Core/Sql, MinGW-w64, CMake, and Ninja. Development was tested with Qt 6.10.2 and MinGW 13.1.

Set `QT_ROOT` to the Qt MinGW kit directory installed on your computer, and make sure the `bin` directories for Qt and MinGW are on `PATH`:

```powershell
$env:QT_ROOT = "C:\path\to\Qt\6.x.x\mingw_64"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="$env:QT_ROOT"
cmake --build build --target ssm ssm_tests ssm_benchmark
ctest --test-dir build --output-on-failure
```

SQLite is provided by Qt's `QSQLITE` driver; no separate database service is needed.

## Run and distribute

Run `build\ssm.exe`. Data is stored in the current user's Windows application-data directory. A portable release must include the Qt libraries, the SQLite plugin, and the matching MinGW runtime. This repository does not include an automated packaging script.

## Benchmark

`ssm_benchmark.exe` runs the real UI and monitoring engine and measures process CPU as a share of all logical processors and working set:

```powershell
build\ssm_benchmark.exe --duration 60 --output benchmark.json
```

Measured results and their limits are documented in [docs/benchmark.md](docs/benchmark.md). Repeat measurements on the target computer; results are not universal guarantees.

## License

GPL-3.0-only. See [LICENSE](LICENSE).
