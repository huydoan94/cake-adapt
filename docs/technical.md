# cake-adapt technical overview

What the daemon does, how it differs from
[cake-autorate](https://github.com/lynxthecat/cake-autorate), and the evidence.
Install and options: [README](../README.md), [configuration](configuration.md);
building: [development](development.md).

## Scope

| Does | How |
| --- | --- |
| Configuration | typed, through `libuci` |
| CAKE discovery | rtnetlink; root `cake_mq` controlled like one CAKE via its shared rate |
| Interfaces | upload `interface`, download `ifb4<interface>`, unless `ul_if` + `dl_if` |
| Traffic | rates per direction |
| Pinging | own ICMP sockets (`native`, default) or one `fping` process / `irtt` as fallback |
| Latency | baselines and reflector health |
| States | high load, congestion, idle, stall |
| Control | per-direction CAKE bandwidth (when enabled), each change read back |
| Lifecycle | follows CAKE qdiscs disappearing and returning |
| Service | procd, dnsmasq-style init script, one daemon per instance |
| Status | ubus `cake-adapt.<section>`, read by `luci-app-cake-adapt` |
| Records | cake-autorate-style statistics |

| Does not | Note |
| --- | --- |
| Create CAKE, IFB, ingress redirection, `ctinfo`, `mirred` | SQM must create the qdiscs first |
| Run beside cake-autorate (or anything) adjusting the same qdiscs | |
| Source, run or depend on cake-autorate files | upstream is a reference, not a dependency |

## Differences from cake-autorate

Controller decisions match cake-autorate `ac75f49`: upstream traces replay with
the same delay counts and bufferbloat decisions
([comparison](../profiling/README.md#controller-comparison)).

| Difference | Detail |
| --- | --- |
| Exact math (since 2026-10-06) | bit/s (CAKE holds whole bytes/s) not kbit/s; exact ratios not whole percent or per-thousand steps; delays rounded to the µs. Replayed traces: rates move ≤ 0.12%, thresholds ≤ 2 µs |
| Rate adjustment opt-in | both `adjust_*` default `0`: a new install only observes |
| No `startup_wait_s` | follows `RTM_NEWQDISC`/`RTM_DELQDISC`; a missing qdisc stops the pingers and suspends control until it returns; a removal warns at once that traffic observation is unavailable, and a CAKE still missing after 30 s adds a WARNING naming it. `RTM_NEWLINK` for the ping interface reopens failed pingers at once, or pingers bound to an interface back with a new index |
| Achieved rates | from CAKE's own byte counters, in the same rtnetlink dump, not interface statistics files |
| Rate changes | rtnetlink on the existing qdisc, not `tc`; read back to verify |
| Reflectors | local configuration only; no remote list |
| Pinger | see below |
| Configuration | typed UCI; a cake-autorate file can be imported ([standalone shell configuration](configuration.md#standalone-shell-configuration)), validated like UCI, never sourced by the daemon. The four root-run options live in root-only `/etc/cake-adapt/exec` ([options only root sets](configuration.md#options-only-root-sets)). Importer is plain sh; Bash only for `config_file` |

Pinger:

| Method | State |
| --- | --- |
| `native` (ICMP echo, IPv4/IPv6; default since 0.3.21) | matched fping within run-to-run noise on the testbed, less combined CPU ([gate](../profiling/README.md#2026-10-20-native-icmp-gate), [jittered drops](../profiling/README.md#2026-10-21-native-icmp-jitter)); numeric addresses only |
| `native-ts` (ICMP timestamps, separate DL/UL delays, IPv4 only) | verified on the emulated testbed, not on internet reflectors |
| `fping`, `fping-ts` | fallbacks, child processes; fping no longer installed with cake-adapt |
| `irtt` | **experimental**: 11 public IRTT servers on the test VM (2026-12-15): observation and control, then a 28-minute stress run under traffic (short sessions, churn, bad reflectors, 10/30/100% loss, killed clients, restarts with log signals) ([stress](../profiling/README.md#2026-12-15-irtt-stress)); `host:port` and `[IPv6]:port` reflectors; a replacement moves one session (3 s start grace); about 5 MB of memory per session |

- Timestamp methods track real queues on the testbed ([evidence](../profiling/README.md#2026-10-03-fping-ts-testbed)); internet reflectors' clocks and timestamp support vary.
- They refuse IPv6 reflectors (ICMP timestamps are IPv4 only); cake-autorate lets fping fail at runtime.

Departures for less bufferbloat (upstream traces still match with them off):

| Departure | What |
| --- | --- |
| Echo blame | with `native`/`fping` (one shared delay), bufferbloat is blamed by download delivery: download delivering its full rate has no standing queue |
| `tcp_delay_attribution` (off; `native`/`fping`) | per-direction queue delay from TCP timestamps (notes below) |
| `ul_congest_ack_share` (`0` = off) | keeps download ACKs from filling a slow upload (notes below) |

`tcp_delay_attribution`:

- eBPF socket filter on the upload interface (`/lib/bpf/cake-adapt-tcpdelay.o`, libbpf); sees packets after upload CAKE, before the ingress IFB; TCP timing includes path delay and remote response timing.
- Measured queues ≥ 5 ms in total → the round trip is split by their shares; only a direction holding ≥ ¼ of the queue is cut. Logged as `TCP_QUEUE` with `output_processing_stats`.
- Estimates come from one flow: a fresh complete pair first, then the longest history (not minima across flows), so a new connection's congested baseline can't overwrite a fresh established pair. They stay relative to per-flow floors.
- The pinger's largest added round trip over the current and previous second bounds every estimate: baselines fall to new minima and rise only as far as that bound requires. Keeps standing queues visible, stops remote clock drift becoming a false queue.
- Unknown: a new flow's initial queue; receiver ACK wait vs upload queueing.
- Evidence: [flow pair](../profiling/README.md#2026-10-04-flow-pair), [queue bound](../profiling/README.md#2026-10-06-tcp-bound-check), [router run](../profiling/README.md#2026-10-06-router-libreqos).

`ul_congest_ack_share`:

- The same filter splits upload, after CAKE, into pure ACKs and the rest.
- While upload is above `high_load_thr`, ACKs may use what the rest leaves, less 5% headroom; download is held so its ACKs fit, never below this share of the upload rate (e.g. `0.45`) or download's minimum. Not a reservation.
- Byte counts use upload CAKE's overhead, MPU, RAW and ATM/PTM framing; recaptured when those or the qdisc change.
- Supported: non-GSO, untagged Ethernet IP/ARP, IP on PPP or raw-IP; RAW also other untagged protocols. Tagged packets, post-qdisc GSO aggregates or unknown framing disable the ACK ceiling for that interval (degraded, recovers after a clean one); timestamp measurement continues.
- Renamed from `upload_ack_share_min`: update UCI and shell configurations.

## Data flow

```text
 CAKE qdisc dump (traffic timer)          reflector replies (ICMP)
   bytes, bandwidth, MTU                            |
            |                                       v
            v                           OWD baseline and delta
     achieved rates                     per reflector
            |                                       |
            +------------------+--------------------+
                               |  once per reply
                               v
                cake-autorate-derived controller
                               |
                               v
                     desired shaper rates
                               |
                               v
               rtnetlink CAKE update + readback

 RTM_NEWQDISC / RTM_DELQDISC events -> rediscover or suspend
```

- The controller runs once per reply with the latest achieved rates (as cake-autorate).
- The traffic timer refreshes CAKE state and rates and drives idle/stall.

| SQM interface `eth1` | |
| --- | --- |
| upload | `eth1` |
| download | `ifb4eth1` (SQM's name, truncated to fit) |

Other layouts: `option ul_if 'wan'` + `option dl_if 'download'`. The pair wins
over `interface`; one alone is an error; all three logs a syslog warning.

### Status on ubus

One object per instance, `cake-adapt.<section>`, one method `status` (no
arguments), answered from a snapshot taken every traffic tick; no history.

```json
{
	"version": "1.0.10-r1",
	"pid": 4767,
	"started": 1791666047,
	"state": "running",
	"download": {
		"interface": "ifb4eth1",
		"available": true,
		"shaper_bps": 20000000,
		"achieved_bps": 15687,
		"load_e6": 784,
		"delay_us": 5048,
		"bufferbloat": false,
		"tcp_queue_us": 1200
	},
	"upload": { "...": "same fields as download" },
	"health_window": 4,
	"reflectors": [
		{
			"address": "1.1.1.1",
			"active": true,
			"missed": 0,
			"rtt_us": 21300,
			"baseline_rtt_us": 20800,
			"download_delay_us": 300,
			"upload_delay_us": 200,
			"reply_age_us": 140000
		},
		{ "address": "9.9.9.9", "active": false }
	]
}
```

| Field | Meaning |
| --- | --- |
| `started` | Unix time the object was set up |
| `state` | `running`, `idle` or `stall` |
| `shaper_bps` / `achieved_bps` | kernel CAKE bandwidth / traffic rate |
| `load_e6` | their ratio per million (1000000 = full) |
| `delay_us` | average added delay, may be negative |
| `bufferbloat` | true while congestion is detected |
| `tcp_queue_us` | only while the eBPF estimate is valid |
| no CAKE | only `interface` and `available: false` |
| `reflectors` | active ones in pinger slot order, then the standbys in turn |
| `missed` | an active reflector's missed health checks of the last `health_window` |
| `rtt_us` … `reply_age_us` | its latest reply (one-way delays summed, the baselines, each direction's added delay, its age), kept while it stands by; absent before one |

Threading: libubus can block without a timeout, so one thread of its own owns
the connection (not on the event loop); the main thread only copies the
snapshot under a mutex and logs what the thread reports. States follow
dnsmasq, at dnsmasq's levels, to syslog and the log file:

| State | Behaviour | Logged |
| --- | --- | --- |
| No `ubusd` | retried every second; control goes on | error `cannot publish status on ubus: no connection`, once until connected |
| Connected after the first attempt | published (only the very first connection is silent) | info `connected to ubus; status published as cake-adapt.<section>` |
| Connection lost | reconnected at once (object added again); on failure closed and retried | error `cannot reconnect to ubus: <reason>` only on failure |
| `POLLHUP`/`POLLERR` | closed and retried | info `disconnecting from ubus` |
| Object refused, first connection | exits with status 1 (as dnsmasq); procd restarts it | error `ubus error: <reason>; exiting` |
| Object refused later | no further attempt; control goes on | error `ubus error: <reason>; status not published` |

- The thread never logs: the main thread logs its events next tick; identical events in one tick log once.
- On reconnection libubus ignores a refusal; the thread adds the object once more to learn the reason.
- A frozen `ubusd` delays only answers. At shutdown the thread gets 2 s; one stuck in libubus is left with a warning.
- VM: control continued through 60 s of stopped `ubusd`; SIGTERM ended a daemon with a stuck thread in 2.1 s ([evidence](../profiling/README.md#2026-10-11-ubus-thread)).
- The init actions reach procd through ubus, so they wait while `ubusd` is frozen; then only `kill -TERM <pid>` (pid in `/var/run/cake-adapt/<section>.lock`) stops it.

### Service start, reload and stop

Init script modelled on dnsmasq. Each instance runs from
`/var/run/cake-adapt/<section>.uci`, generated in a staging directory and
checked with `cake-adapt -V` before it replaces the old one; procd watches it.

| Action | Behaviour |
| --- | --- |
| Reload (config change, LuCI Save & Apply, `reload`) | re-registers without stopping; procd restarts only instances whose command or runtime file changed (same pid for others) and stops removed or disabled sections |
| Refused config, previous runtime file exists | kept; instance keeps running. Syslog: the reason, `configuration of instance '<section>' refused`, `instance '<section>' keeps its previous configuration …`. Same when `/etc/config/cake-adapt` is unreadable or the runtime directory can't be prepared |
| Runtime directory is a symlink | never read through: nothing kept, every instance stops |
| Refused config, no previous file (first start, after stop) | not started: `could not generate …; not starting instance '<section>'` |
| Restart (`restart`, LuCI Restart via rpcd) | checks the new config first: valid → stop and start, new pid; refused → keeps running as on reload; disabled/removed section stops; `restart <section>` also removes its runtime file; procd unable to stop (ubus failure other than not running) → `could not stop instance '<section>' for restart …; it keeps running`, exit error |
| One instance | `start`, `stop`, `restart`, `reload` take an optional section |
| Respawn | `respawn 3600 5 0`: restarted after 5 s without limit (procd's default gives up after 5 failures an hour); `stop` still stops |

### One daemon per instance

- Exclusive lock on `/var/run/cake-adapt/<section>.lock`, which holds the pid.
- A second daemon for the same section logs `instance '<section>' is already running (pid N); exiting`, exits 1 before opening the log or touching a qdisc.
- The kernel drops the lock on exit, so restart and respawn work. `-V`, `-L`, `-D` take no lock.

## Logging off the control path

- musl `syslog()` blocks when logd's queue is full (10 messages); file writes, rotation and compressed exports can be slow. So a writer thread does file, stdout, syslog, flush, rotation, export and reset.
- The main thread formats each record into a 128 KiB queue and wakes the writer only for syslog, export/reset, an immediate line (`log_file_buffer_timeout_ms` 0, or a terminal) or a half-full queue; otherwise the writer's timer (≤ buffer timeout).
- Waking per record doubled 0.3.21's CPU ([profile](../profiling/README.md#2026-10-21-profile), [fix](../profiling/README.md#2026-10-22-log-writer-wake)).
- Full queue: the oldest waiting lines are dropped and counted ("N older log lines and M syslog messages were overwritten"); an overwritten export or reset still runs.
- At stop the writer gets 2 s; a stuck one is left behind and the daemon `_exit()`s.
- VM: a 20 s logd pause froze the previous build after 4 s; this one kept working ([evidence](../profiling/README.md#2026-10-21-log-writer)).
- `-V` logs directly.

## Optional MQTT logging

Records enter through `logging/log.c`, which submits the same lines to
`logging/mqtt.c` (short lock wait, bounded queue).

| Rule | Detail |
| --- | --- |
| Control thread | never resolves, connects, waits for space or publishes |
| Threads | a sender and a libmosquitto network thread; TLS and CA loading in the sender; only `mosquitto_lib_init` on the main thread (`mqtt_start`) |
| Wake-up | `eventfd` only when the queue goes from empty to non-empty; the sender drains one QoS 0 publish at a time, woken by the publish callback |
| Ownership | each connection object owned by sender + network thread; the last releaser destroys the client |
| Stopping | never cancels threads (`getaddrinfo` can't be interrupted); stop flag, join within 500 ms (`thread_join_within`, also used for ubus); a thread still resolving is detached with its own references; no new connection while one is alive (at most one left behind) |
| Shutdown | main waits ≤ 1 s for the sender, sender ≤ 500 ms for a network thread |
| Delivery | QoS 0, no retention; disconnected, full or oversized submissions dropped; no offline replay; retry every 10 s forever |
| Lock | a submission waits for the queue lock (held only to copy a line). Until 1.0.4 a contended one was dropped: about 2% of DATA lost (the line after TCP_QUEUE found the sender just woken) |

Example, unreachable DNS: connection A starts at 0 s, stopped at 5 s (no
connection within `MQTT_TIMEOUT_US`), left behind at 5.5 s; the 10 s retry is
skipped while A resolves; the resolver gives up at, say, 12 s, A exits and
destroys its client; B starts within 100 ms.

Variants (root Makefile `BUILD_VARIANT` → `src/Makefile` `MQTT_SUPPORTED`/`MQTT_TLS_SUPPORTED`):

| Package | Variant | Flags | Sender | MQTT library |
| --- | --- | --- | --- | --- |
| `cake-adapt` | `base` | 0/0 | `logging/mqtt_none.c` | none |
| `cake-adapt-mqtt` | `mqtt` | 1/0 | `logging/mqtt.c` | `libmosquitto-nossl` |
| `cake-adapt-mqtt-ssl` | `mqtt-ssl` | 1/1 | `logging/mqtt.c` | `libmosquitto-ssl`, `ca-bundle` |

- `mqtt_none.c`: `mqtt_enabled()` false; starting with MQTT on fails with `ENOTSUP`, logged as `MQTT logging degraded: ...`, control continues: never silently ignored.
- `config_validate` checks broker settings only in MQTT packages and refuses `mqtt_tls` without TLS in every package (no plain fallback); options are the same in all variants.
- Same files, each provides `cake-adapt` (base is the default): one at a time; `luci-app-cake-adapt`'s `+cake-adapt` takes any.
- Each writes `/usr/share/cake-adapt/features` (nothing, `mqtt`, or `mqtt tls`) for LuCI.
- Username/password works on either transport. Off by default.
- Evidence: [MQTT logging](../profiling/README.md#2026-10-11-mqtt-logging), [TLS builds](../profiling/README.md#2026-10-12-mqtt-ssl-build). Transport and isolated observation only; field resource use during control is still open.

## Evidence and design documents

| Doc | Content |
| --- | --- |
| [Flowcharts](../flowchart/README.md) ([viewer](https://raw.githack.com/huydoan94/cake-adapt/main/flowchart/index.html); raw.githack because GitHub shows `.html` as source) | architecture, events, controller, CAKE updates, lifecycle |
| [Test and profiling history](../profiling/README.md) | every run, newest first, incl. CPU/memory profiles from 2026-09-30 |
| [Controller comparison](../profiling/README.md#controller-comparison) | side-by-side VM runs and replayed upstream traces |
| [Resources vs cake-autorate](../profiling/README.md#cake-autorate-resources) | CPU, memory, processes, reaction time |
| [Native ICMP probes](design/native-icmp.md) | default pinger design |
| [TCP-delay review](design/EBPF_REVIEW.md) | eBPF estimator findings |
| [eBPF latency plan](design/EBPF_LATENCY_PLAN.md) (sketch), [units plan](design/UNITS_PLAN.md) (done), [L4S notes](design/L4S.md) | design notes |
| [LuCI app design](superpowers/specs/2026-10-10-luci-app-design.md) | |
| [Testbed](../tools/testbed/README.md), [simulator](../tools/simulator/README.md) | test tools |
| [Development](development.md), [Collaboration](../COLLABORATION.md) | x86 defaults, SDK, editors; agent workflow additions to `~/ai-working-definitions/` (task and approvals in a local `HANDOFF.md`, not in the repository) |

## Project direction

```text
observe -> verify -> control existing CAKE -> replace cake-autorate behavior
        -> optionally take ownership of SQM orchestration
```

- Replacing CAKE is not a goal; it stays the kernel qdisc.
- Owning IFB creation, DSCP restoration, ingress redirection and CAKE setup is a possible later phase, not current behaviour.

## Status and deferred work

| Done | Evidence |
| --- | --- |
| Controller matches `ac75f49` on two traces (2,402 and 2,301 samples): delay counts and decisions exact, rates within 0.5% | [comparison](../profiling/README.md#controller-comparison) |
| End-to-end on the 25.12 x86 VM: loads, congestion and recovery, qdisc removal/re-creation, sleep/wake, export/reset, clean shutdown | [results](../profiling/README.md#2026-09-30) |
| Optimization: bidirectional CPU about halved; syscalls 20,586 → 4,593 per 45 s; own code 4–9% of sampled CPU | |
| vs cake-autorate: about ⅕ of the CPU incl. fping (1.10% vs 5.38% of a core awake), ⅒ of the memory, 7× faster reaction (median) | [resources](../profiling/README.md#cake-autorate-resources) |
| Host tests, sanitizers, x86 SDK build | |
| 0.3.17 service, ubus, LuCI on the VM (not the pages' look in a browser) | [dnsmasq lifecycle](../profiling/README.md#2026-10-11-dnsmasq-lifecycle), [restart/respawn](../profiling/README.md#2026-10-11-restart-respawn), [ubus thread](../profiling/README.md#2026-10-11-ubus-thread), [LuCI app](../profiling/README.md#2026-10-10-luci-app) |

| Deferred | |
| --- | --- |
| Timestamp methods on internet reflectors | needs verification |
| Hostnames for native | only if wanted |
| IRTT | fixtures and runtime check against a server |
| Native SQM ownership (CAKE, IFB, `ctinfo`, `mirred`) | needs an explicit decision |
