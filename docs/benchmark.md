# Performance Benchmark

## Method

`ssm_benchmark.exe` runs the real `MainWindow`, monitoring thread, and SQLite recording. Every 500 ms it reads process CPU times (`GetProcessTimes`) and working set (`GetProcessMemoryInfo`). CPU usage is normalized across all active logical processors; memory includes the GUI, collection, buffers, and SQLite. A temporary database is created in a separate directory and removed on exit.

Run the benchmark from a Release build:

```powershell
build-release\ssm_benchmark.exe --duration 60 --output benchmark.json
```

The `--duration` option accepts 10–600 seconds. The JSON output contains average and maximum measured CPU usage, average and maximum sampled working set, process high-water working set, interval measurements, and the number of logical processors.

## Results

Release x64, measured for 30 seconds. `ssm_benchmark.exe` ran from a portable directory containing the Qt DLLs and QSQLITE plugin. Qt used the `offscreen` platform plugin, so the measurement includes widget creation and operation but not actual on-screen rendering. CPU/RAM were sampled every 500 ms and system snapshots were collected every 1000 ms. SQLite recorded 30 snapshots.

| Condition | Result |
|---|---|
| OS / processor | Windows 10 Home 22H2 (19045); Intel Core i3-1115G4, 4 logical processors |
| Qt / MinGW, configuration | Qt 6.10.2, MinGW 13.1.0, Release x64 |
| Duration / snapshots | 30 s / 30; collected every 1000 ms |
| CPU, average / highest 500 ms interval (% of the whole machine) | 0.84% / 13.86% |
| Working set, average / maximum sample (MiB) | 36.09 / 37.42 |
| Maximum process high-water working set | 37.94 MiB |

Average CPU for the full run was below the 1% target, and maximum working set was below 80 MiB. The highest CPU interval occurred during benchmark startup; later measurements were usually around 0–1.6%. This was one short run with an offscreen window, not a guarantee for other computers or sustained workloads. The measurement does not cover a large database filling and pruning or long-term retention.
