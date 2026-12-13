# cake-adapt Monitor: live visualization only

Native Windows x64 MQTT viewer (Avalonia Fluent dark, .NET 10). Extract the ZIP
and run **CakeAdaptMonitor.exe**: runtime included, no Python or .NET install.

## Connect

| Item | Detail |
| --- | --- |
| Start | **Connect broker**, address, credentials, topic **cake-adapt/#** |
| TLS | on by default, port 8883 (off → 1883); optional custom CA PEM; trust, hostname and server-auth usage verified |
| Saves nothing | no CSV export, telemetry log or saved settings; broker details, history, events gone on close |
| Reconnect | automatic resubscribe while open |

## History mode

At start: **Watch live** or **Open history** (one per session; **Start over**
returns to the choice). A capture file given as argument ("Open with", drop on
the exe) opens history directly.

| Item | Detail |
| --- | --- |
| Input | one recorder capture: `<YYYY-MM-DD>/<router>.jsonl` or `.jsonl.gz`, lines with `tst`, `topic`, `payload`; progress and Cancel; invalid lines (cut-off last line) counted and skipped |
| Time | router `LOG_TIMESTAMP`; more than a day from `tst` → `tst` |
| Range strip | whole history (download per source, bufferbloat row); drag handles (≥ 1 min) or the shaded range; opens on the last hour |
| Charts | end at the range end; axis ticks fit the range (per minute for 5 min, hourly for 6 h, dates across midnight); automatic traces = most readings in range |
| Cards | peak in range and when; CAKE rate cards: last value |
| All metrics | exact min/mean/max/points over the range; Age hidden |
| Events | text records (INFO, SHAPER, warnings) in range |
| Memory | dashboard fields (rates, delays, CPU, memory, TCP queues, counters) at 1 s; others 1 min; text fields per minute (table shows the range end's minute) |
| Speed | range stats from 10 s / 1 min / 10 min summaries (exact at edges); points read only for drawn traces |
| Measured (2026-10-31) | 3.2–3.7 M records, 950–1,300 series a day: load 30–35 s, 110–120 MB, redraw ≤ about 10 ms for 5 min / 6 h / 24 h; strip follows the pointer, pages redraw once per UI cycle |

## Dashboard

| Feature | Behaviour |
| --- | --- |
| Charts | throughput, latency, CPU, memory, TCP queues, TCP counters, and a metric picked in All metrics |
| Window | maximized when the default doesn't fit; scrolls when too short; minimum 1000 × 520 (fits 1366 × 768 at 125%); dark title bars |
| Cards | up to 3 sources (most recent), one line each in topic order; captions name the source first |
| Download/Upload cards | highest valid reading between 1 s updates; labels fixed; filter changes don't reset; no new reading → previous peak ages; CAKE rate cards show the latest values |
| Panels | hover values, expandable snapshots with legend; **Settings** picks up to 24 traces; **Use defaults** = 6 most recently updated per topic/field priority (shared between sources, labels name the source); a hint shows when traces are left out; automatic picks follow reflector rotation; manual picks stay pinned; choices kept per panel, report, topic (and All sources); global fields use LOAD/SUMMARY series; closing Settings cancels |
| Averaging | fixed 1 s clock windows: faint min–max band plus mean line, stable while scrolling; wider windows when a second is under a pixel (2, 5, 10, 15, 30, 60 s); sparse traces exact |
| Spike clipping | latency and TCP queues: max > 3 × p99 → scale tops at 1.25 × p99; markers at the top edge with their value (labels within 5 px merge, keep the highest); unit label says so |
| Bufferbloat | samples with `_bb` counted per source and direction in the legend and drawn as tick rows (2 s buckets, router time); from DATA, else SUMMARY; kept 1 h |
| Gaps | lines bridge valid readings (visual only, no invented readings) |
| Filters | source and time window apply everywhere; **Pause charts** freezes plots only |
| All metrics | Metric, Topic, Reflector/CPU first; grouped by metric and source; fits 1280 px; plain numbers; Latest = highest valid reading per topic/record/reflector/field between updates (original precision, age); text shows last text; no readings → previous ages; keeps scroll and selection; double-click → fourth panel |
| Events | latest raw messages for the source, newest first |

Data:

| Item | Detail |
| --- | --- |
| Records | DATA, LOAD, SUMMARY, REFLECTOR, TCP_QUEUE, TCP_INJECT, MEMORY, CPU, CPU_RAW; schemas from `src/logging/records.c`; `*_HEADER` messages add fields; unknown text in Events; only what the router publishes |
| Units | charts: Mbit/s, ms, MiB, %; table: raw daemon units; CPU ticks and injection counters cumulative |
| Statistics | min/mean/max over retained points (not every reading, not time-weighted); reflectors, CPUs, instances distinct; cards never sum routers |
| History | 1 h per metric, 2,048 series; newest 10 min in 2 s buckets, older 10 s; each bucket keeps first, last, min, max and invalid marker |
| Bounds | 2,048 queued payloads of ≤ 64 KiB (received/dropped counts shown); headers ≤ 256 definitions, 1 MiB; Events 150 messages × 2,000 characters; all in memory |
| Time | window on PC receive time; labels router Unix time in PC-local time; axis keeps moving when publishing stops; invalid timestamps → receive time; routers need an accurate clock |

## Build and checks

Build and checks run anywhere with a .NET 10 SDK:

```sh
dotnet build CakeAdaptMonitor.csproj -c Release
dotnet run --project Tests/Tests.csproj -c Release -- preview.png
```

The Windows executable is built on Windows only (never cross-published from
WSL), by `build-windows.cmd`:

```bat
dotnet publish CakeAdaptMonitor.csproj -c Release -r win-x64 --self-contained true ^
  -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=None -o dist\win-x64
```

| Item | Detail |
| --- | --- |
| Remote builds | the script pauses at the end, so run the command directly; agents build on the Windows 10 VM from a hash-checked copy of the tracked files |
| Packages | Avalonia, MQTTnet and runtime from NuGet ([Avalonia themes](https://docs.avaloniaui.net/docs/styling/theme-variants), [MQTTnet samples](https://github.com/dotnet/MQTTnet/tree/master/Samples/Client)) |
| Checks | parser/cache bounds, schema and source separation, numbers, loopback MQTT, TLS trust/name/EKU, shutdown with pending handshakes, dark rendering, search, scrolling, selection, trace choices, full-hour retention, peaks, history bounds, gap bridging |
| Test files | temporary certificates and preview images; preview data labeled SAMPLE DATA, test program only |
| Verified | headless UI and protocol on Linux; Windows on the VM against a replay of saved captures; not against the user's broker |

## GitHub Actions

| Item | Detail |
| --- | --- |
| Workflow | **Build OpenWrt packages and Windows dashboard**: dashboard changes on main, version tags, manual runs; no router version bump needed |
| Job | unit, loopback MQTT/TLS and headless UI checks on Linux, then a Linux cross-publish (build check only; not run on Windows; real executables come from the VM) |
| Artifact | **dashboard-windows-x64**: `CakeAdaptMonitor-Windows-x64.zip` + `.sha256`; releases attach the same two files; a failed dashboard build blocks the release |

## Code structure

Start with [ARCHITECTURE.md](ARCHITECTURE.md). Two projects: `Core/` (no UI) and
the executable (Avalonia presentation, startup).

| Location | Owns |
| --- | --- |
| `Core/Connection/` | broker validation, MQTT/TLS setup, bounded reception, shutdown |
| `Core/Metrics/` | record/schema decoding, synchronized store, batches, history |
| `Core/Reports/` | report membership, topic/report trace choices |
| `Core/Constants/` | protocol names, units, limits, defaults |
| `UI/MainWindow*.cs` | shell, snapshot distribution, connection lifetime |
| `UI/Pages/` | Dashboard, All metrics, Events |
| `UI/Metrics/` | stable table rows (scroll, selection) |
| `UI/Charts/` | chart choices, display series, coordinates, drawing |
| `UI/Controls/`, `UI/Dialogs/` | shared controls, input windows |
| `UI/Resources/` | text, colors, typography, spacing, columns |
| `Tests/` | matching Connection, Metrics, Reports, UI checks |

- No DI container, extra UI framework or persistence layer.
- Pages get snapshots; chart panels request refresh by event, never reading the main window's state.
- Constants in their owning resource/default files; `schemas.json` is the embedded protocol schema.
