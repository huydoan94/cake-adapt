# Developing cake-adapt

Design: [technical overview](technical.md). Event flow: [flowcharts](../flowchart/README.md).

## Agent workflows and resumption

| Rule | Detail |
| --- | --- |
| Policy | [AGENTS.md](../AGENTS.md), [CODING_STYLE.md](../CODING_STYLE.md); they extend `~/ai-working-definitions/` (outside the repo); project additions in [COLLABORATION.md](../COLLABORATION.md) |
| Resumption | `HANDOFF.md`: active task, decisions, approvals, evidence, unfinished work; keep it current |
| Default target | **x86** for development, SDK validation, host-test headers, IntelliSense and VMs (`OPENWRT_SDK_X86` or `../openwrt-sdk-x86`); Filogic/arm64 only on explicit request |
| Before a build | check for downloads, feed/SDK changes, tool installs, artifact copies; new ones need approval (an approved scope needs no new ask) |
| Where | approved local tools and caches in ignored `build/`; record downloads and changes in the handoff; a Filogic approval doesn't cover x86 SDK changes, system installs or deployment |

## Building with an OpenWrt SDK

The repository is an OpenWrt package source tree. Manual setup (agents use the
existing checkout and SDK; cloning, SDK downloads and feed changes need
authorization):

```sh
cd /path/to/openwrt-sdk
git clone https://github.com/huydoan94/cake-adapt.git package/cake-adapt
make package/cake-adapt/compile V=s
```

| Output | Where |
| --- | --- |
| APK | `bin/packages/<architecture>/base/` |
| LuCI app | second package `luci-app-cake-adapt/` (needs the `luci` feed's `luci.mk`); link as `package/luci-app-cake-adapt`; architecture `all` |

`tools/sdk-build.sh`:

```sh
sh tools/sdk-build.sh x86                                  # all three, then LuCI
sh tools/sdk-build.sh variant=all x86                      # the same
sh tools/sdk-build.sh variant=mqtt x86                     # cake-adapt-mqtt only
sh tools/sdk-build.sh --prepare-only variant=mqtt-ssl x86  # its dependencies only
```

| Behaviour | Detail |
| --- | --- |
| Target | `x86`, `filogic`, or an SDK / source tree directory |
| Does | cleans and builds the daemon variants and LuCI, copies packages to `bin/`, explains failures |
| Output | make and test output in `build/` logs; prints its own messages plus errors and the last 30 lines of a failed log; `VERBOSE=1` for everything |
| Logs | `build/sdk-<name>-<variant>.log`, `build/sdk-<name>-luci.log`, `build/sdk-<name>-prepare.log` |
| Copies | keep the package name, e.g. `bin/cake-adapt-mqtt-ssl-1.0.10-r1-x86.apk` |
| VS Code | SDK build tasks ask for the variant (`all` by default) and prepare dependencies |
| `JOBS` | make `-j` (default: processor count) |

### Package variants

| Variant (`BUILD_VARIANT`) | Package | MQTT | Dependencies |
| --- | --- | --- | --- |
| `base` (default) | `cake-adapt` | none (`MQTT_SUPPORTED=0`) | no libmosquitto, no c-ares |
| `mqtt` | `cake-adapt-mqtt` | plain (`MQTT_SUPPORTED=1`) | `+libmosquitto-nossl` |
| `mqtt-ssl` | `cake-adapt-mqtt-ssl` | plain or TLS (`MQTT_TLS_SUPPORTED=1`) | `+libmosquitto-ssl +ca-bundle` |

- Each variant has its own build directory (`build_dir/.../cake-adapt-<variant>/`).
- `make package/cake-adapt/compile` builds every selected variant (`CONFIG_ALL` selects all three). One: `make package/cake-adapt/compile BUILD_VARIANT=mqtt CONFIG_PACKAGE_cake-adapt-mqtt=m NO_DEPS=1`.
- `package/cake-adapt/clean` removes every variant's packages from `bin/`: copy one out first.
- LuCI is built once; it reads `/usr/share/cake-adapt/features` at run time and works with any variant.

Dependency preparation (helper, fresh SDK or source tree):

| Step | Detail |
| --- | --- |
| Links | `package/cake-adapt`, `package/luci-app-cake-adapt` → this repo (a link elsewhere stops the daemon build, skips LuCI; so does a tree without the `luci` feed, with a note) |
| Feeds | fetched when missing: `packages`, `base` in an SDK, and `luci` when `feeds.conf` (or `feeds.conf.default`) names it |
| Source tree | needs a target `.config`: `printf 'CONFIG_TARGET_x86=y\nCONFIG_TARGET_x86_64=y\n' >.config && make defconfig` |
| Toolchain | on an unbuilt source tree, once: `make tools/install toolchain/install` (host tools, cross toolchain, OpenWrt LLVM for BPF unless `.config` picks another; about an hour, no kernel or image) |
| Libraries | in build order, each `NO_DEPS=1` with command-line selections: Lua, JSON-C, libubox, UCI, ubus, libnl-tiny, zlib, argp and fts (musl), libelf, libbpf; for MQTT c-ares, OpenSSL (`mqtt-ssl`), the variant's Mosquitto |
| Skips | a library with a staging stamp; the Mosquitto stamp only if the staged library links (or not) OpenSSL as needed |
| Per variant | `base` nothing; `mqtt` libmosquitto-nossl + c-ares; `mqtt-ssl` OpenSSL then libmosquitto-ssl. Both Mosquitto variants share headers and soname: switching rebuilds it; the last MQTT variant built stays staged |
| Downloads | missing sources into `dl/`; feed packages installed when missing |
| Prepare only | `--prepare-only variant=<variant> x86` (or `filogic` when asked): no app build, no copies |

SSL notes:

- OpenSSL engines (AF_ALG, `/dev/crypto`) off and `NO_DEPS=1` kept, so kernel packages stay out. In an earlier Filogic run AF_ALG pulled in `package/kernel/linux/compile` (modules repackaged, no full image). Check `tmp/.packagedeps` and engine selection before a recursive build.
- `cake-adapt-mqtt` brings no OpenSSL or CA certificates; `cake-adapt-mqtt-ssl` needs `libmosquitto-ssl` (OpenSSL) and `ca-bundle`.
- TLS settings in LuCI (Advanced → Logging): off until enabled; verification mandatory; other variants refuse TLS, `cake-adapt` refuses MQTT; custom CA by absolute path.
- `CONFIG_ALL` may select both Mosquitto variants; the helper checks the actual staged library and repairs it before the app build. Existing archives are reused; approval rules still apply.

Agent validation without artifact copies:

- After `--prepare-only` for the variant: `package/cake-adapt/clean` and `/compile` with `BUILD_VARIANT` and its `CONFIG_PACKAGE_` selection (and the LuCI targets when relevant).
- Package builds may recurse into dependencies: inspect selections and staging first; `NO_DEPS=1` only once dependencies are staged.
- A missing library: prepare it in that SDK under approval, or report a blocker. Never switch SDKs to get a pass.

CI (GitHub Actions):

| Step | Detail |
| --- | --- |
| Discover | OpenWrt 25.12 architectures |
| Test | host tests |
| Build | the three variants per architecture (one compile with `CONFIG_ALL`); exactly one package of each required |
| Publish | artifacts with the LuCI package; all or nothing; tags `v*` also publish release assets |

## Editor setup

| Item | Detail |
| --- | --- |
| Database | `compile_commands.json` from `tools/compile-commands.sh` (VS Code task *Generate compile_commands.json (IntelliSense)*), using the x86 SDK beside the repo or `OPENWRT_SDK_X86` |
| Covers | every C file in `src/`, `tests/`, `tools/`, incl. the socket filter (SDK BPF clang, kernel headers: `<bpf/...>`, libnl-tiny resolve) |
| Not committed | absolute paths; regenerate after adding or moving a source |
| New library | the database gives paths, not headers: check e.g. `mosquitto.h` in the x86 SDK's staging; prepare under approval, then regenerate. Never add Filogic paths or change the target; report unresolved includes |

## Source layout

```text
src/
├── main.c              CLI, configuration loading, logging setup, lifecycle
├── constants/          every named value, one header per topic (units,
│                       options, logging, latency, tcpdelay, ubus, ...)
├── daemon/             the running daemon: one struct daemon, a part per
│   │                   file, each declared in the header of the same name:
│   ├── daemon.c          loop setup and teardown, traffic tick, activity state
│   ├── upkeep.c          CPU and memory records, log timer, export/reset signals
│   ├── status.c          pure status snapshot of the current state (no I/O)
│   ├── publish.c         the ubus status object: reply, identity, its messages
│   ├── links.c           both directions' CAKE, achieved rates, qdisc and link events
│   ├── shaper.c          controller input, CAKE updates and readback
│   ├── report.c          decision messages, DATA and SUMMARY records, names
│   ├── pingers.c         pinger session: start, retries, restart, grace, replies
│   ├── native_pinger.c   native ICMP sockets and probe timer
│   ├── child_pingers.c   fping and irtt children: output, exits, starts
│   ├── reflectors.c      latency trackers, reflector order, health, replacement
│   └── tcp.c             TCP capture, queue estimate, upload ACK rate
├── common/             arithmetic, unit conversions, direction enum, clocks,
│                       rates, parsing, random choice, error formatting
├── config/             typed UCI loading (config.c), option table (options.c),
│                       validation (validate.c), -L/-D listings and startup
│                       summary (describe.c), defaults
├── controller/         policy: controller.c, rate.c, congestion.c,
│                       coupling.c (upload/download), activity.c, reflector.c
├── latency/            pinger methods (pinger.c), session (latency.c), child
│                       pingers (children.c, fping.c, irtt.c), native ICMP,
│                       reply times (response.c), parsing, tracking
├── cake/               CAKE discovery, state decoding, bandwidth updates
├── tcpdelay/           eBPF TCP filter and timestamp injector, loaders,
│                       per-flow queue estimator
├── platform/           rtnetlink, traffic rates, CPU and memory sampling,
│                       paths and instance lock, bounded thread joins, ubus thread
└── logging/            messages and syslog (log.c), log file (file.c), writer
                        thread (writer.c), records (records.c), optional MQTT
files/
├── cake-adapt.init     procd service: runtime files, reload, restart, respawn
├── cake-adapt.import   builds /var/run/cake-adapt/<section>.uci from UCI
└── cake-adapt.config   the shipped UCI template
luci-app-cake-adapt/    Status and Configuration views, menu and rpcd ACL
```

- `controller/` knows nothing of UCI, netlink, processes or OpenWrt; tested with synthetic inputs and upstream traces.
- Headers included relative to `src/`; `tests/` mirrors the directories; objects and binaries in `build/`.

## Host tests

```sh
make -C tests check check-netlink
```

| Target | Covers | Needs |
| --- | --- | --- |
| `check` | unit tests, `test_replay`, init script, importer, LuCI (`test_init.sh`, `test_import.sh`, `test_luci.sh`) | C compiler, zlib, libnl 3 headers; LuCI test: `node`, `python3` |
| `check-netlink` | rtnetlink | |
| `check-config` | config tests per variant (`test_config`, `_mqtt`, `_mqtt_ssl`) | `libuci`/`libubox` headers (not libraries); else `UCI_CFLAGS="-isystem /path/to/uci-headers"` from the x86 SDK |
| `check-tcpdelay` | eBPF estimator | libbpf headers |
| `check-mqtt` | queue tests built for both MQTT packages with real libmosquitto (`MQTT_CFLAGS`, `MQTT_LIBS`) | |
| `tools/host-test.sh` | `check`, `check-netlink`, `check-config`, `check-tcpdelay` with x86 SDK headers (VS Code test task) | |

- `test_replay`: two cake-autorate traces (`tests/controller/fixtures/`); delay counts and decisions exact; average delays ±1 µs, rates ±0.5%, compensated thresholds ±3 µs (exact math, no upstream truncation).
- Logging tests use an MQTT stub; `test_mqtt_none` checks the base package's no-op sender.
- Broker checks: `tests/logging/mqtt_integration.py` with an approved local broker; `mqtt_driver` built with `MQTT_TLS_SUPPORTED=1` for TLS (`--tls-only`, `--tls-stalled-only` for the first socket deadline). Evidence: [MQTT](../profiling/README.md#2026-10-11-mqtt-logging), [TLS](../profiling/README.md#2026-10-12-mqtt-ssl-build). Not a full-daemon check on the VM.

Sanitizers:

```sh
make -C tests check check-netlink OBJECT_DIR=../build/sanitize \
    CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" \
    LDFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all"
```

Daemon warnings: `-Wall -Wextra -Wpedantic -Wformat=2 -Wshadow -Wconversion -Werror`.
`-Werror` comes from `WERROR`: kept here and in CI; the OpenWrt feed builds with
`WERROR=` so a newer compiler's warning can't break the package.

## Recording a router's log

`tools/capture-log.sh` streams a router's log over SSH into a local file.

```sh
tools/capture-log.sh root@router cake-adapt.log            # status screen
tools/capture-log.sh -s 512 root@router cake-adapt.log     # archive at 512 MB
tools/capture-log.sh -l root@router cake-adapt.log         # print lines instead
```

| Feature | Detail |
| --- | --- |
| Robust | follows in-place rotation; reconnects after drops or reboots without losing lines |
| Archive | gzip at a size limit (1024 MB default) |
| Router | SSH key auth; nothing installed; the follower it runs is final (one process a second; [cost](../profiling/README.md#2026-10-09-follower)): change the PC side |
| Events | connect, disconnect, archive, stop → `cake-adapt.log.events` |
| Screen | redrawn every second; needs `gawk` (`-l` doesn't); reads history once, then the capture itself, so it works on `/mnt/c`, `/mnt/d` |

```text
Connection   connected since 2026-10-07 11:50:10 (45 s), reconnects 0
Throughput   download 22.5 Mbit/s (2.7 MB/s), upload 2.7 Mbit/s (328.4 KB/s)
Log capture  450.6 KB this run at 11.9 KB/s; file 683.5 KB of 1.0 GB; 0 archived
Router       cake-adapt 0.3.8-r1, PID 6388, started 2026-10-07 11:49:46 (1 min 9 s ago)
Last record  2026-10-07 11:50:55 (0 s ago)

                 achieved          shaper   load condition     avg delay  delayed  TCP queue
Download      22.5 Mbit/s     25.2 Mbit/s    86% dl_high          1.6 ms      0/6     445 µs
Upload         2.7 Mbit/s      3.0 Mbit/s    89% ul_high          2.8 ms      0/6     2.7 ms

Bufferbloat  last 60 s: download 196 (16.4%), upload 203 (17.0%) of 1192 samples; 242 shaper changes
Daemon       RSS 2.1 MB, peak 2.1 MB, heap 228.0 KB; router CPU 25%
Warnings     0 seen; last -
```

| Screen field | Source |
| --- | --- |
| Throughput, achieved, shaper | latest `LOAD` (or `SUMMARY` when `LOAD` is off) |
| Load, condition, avg delay, delayed | latest `DATA`/`SUMMARY`; frozen while the idle line stops pinging |
| TCP queue | `TCP_QUEUE` |
| Log capture, archived | local file data, not router traffic; files archived this run |
| Bufferbloat | `SUMMARY` with `_bb` and `SHAPER` records, last 60 s of router time |
| Daemon, CPU | `MEMORY`, `CPU` (with `output_memory_stats`, `output_cpu_stats`) |
| Warnings | last 3,000 lines of the file and after |
| Units | largest unit ≥ 1.0 (1 KB = 1,024 bytes; rates with byte rate; µs to s); local times; whole-unit intervals (`1 min 9 s`) |

Known limitations:

| Limit | Detail |
| --- | --- |
| Start time after reboot | a battery-less router boots on a restored clock; cake-adapt may start before NTP. The screen corrects **Router** (shows "corrected from") when a run starts before the previous run's last record, or its first forward jump crosses a capture disconnect; late by up to the unknown gap; a reboot the capture missed stays uncorrected. Examples: start 13:09:34, jump +24.5 min 10 s later; start 02:28:58, capture lost 02:29:12, jump 66 s → shown 02:30:04 |
| Warning times | router local time; everything else PC local time |
| Repeated history | after a reconnect the capture skips up to its last line; a cut-off last line matches nothing, so the whole log is written again (one capture had the start record twice, 10,000 lines apart; likely cause, unconfirmed) |

## Watching flow offloading

`tools/offload-dashboard.sh`: a router's software flow offloading over SSH (offloaded traffic bypasses CAKE).

```sh
tools/offload-dashboard.sh root@router          # every 2 s, table every 10 s
tools/offload-dashboard.sh -i 5 -t 30 root@router eth1
```

| Item | Detail |
| --- | --- |
| Shows | flowtable devices, offloaded connections by protocol, share of active TCP offloaded, conntrack use, per-CPU utilization |
| Last argument | WAN device (default: the `wan` interface's device) |
| `-t` | connection-count refresh (default 10 s; walking conntrack is the costly part) |
| Needs | `gawk` on the PC, SSH keys; reconnects after drops and reboots |
