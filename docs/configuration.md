# cake-adapt configuration

| Topic | Rule |
| --- | --- |
| Where | UCI `/etc/config/cake-adapt`; each `config cake_adapt '<name>'` section is one instance |
| Defaults | the shipped file lists the common options; `cake-adapt -D` prints every default; LuCI shows them as placeholders |
| Change | `uci`, the file, or LuCI **Services → CAKE Adapt → Configuration** (`luci-app-cake-adapt`), then reload or restart |
| Invalid config | refused, reason in syslog (`logread -e cake-adapt`); a running instance keeps its previous config, a stopped one doesn't start |
| Names and meanings | as in [cake-autorate](https://github.com/lynxthecat/cake-autorate) (its docs apply); differences noted below |
| Units | booleans `0`/`1`; durations and rates carry their unit in the name |
| Agent work | [development guide](development.md) and [COLLABORATION.md](../COLLABORATION.md) |

```sh
uci set cake-adapt.main.adjust_dl_shaper_rate='1'
uci commit cake-adapt
/etc/init.d/cake-adapt restart
```

Sections: [Basic](#basic) · [Shaper rates](#shaper-rates) ·
[Reflectors and pinger](#reflectors-and-pinger) ·
[Output and logging](#output-and-logging) ·
[TCP measurement (eBPF)](#tcp-measurement-ebpf) ·
[Idle, sleep and stall](#idle-sleep-and-stall) ·
[Controller tuning](#controller-tuning) · [Reflector health](#reflector-health) ·
[Timing](#timing) · [Multiple instances](#multiple-instances) ·
[Options only root sets](#options-only-root-sets) ·
[Standalone shell configuration](#standalone-shell-configuration)

## Basic

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `enabled` | boolean | `0` | Run this instance. |
| `interface` | string | *(none)* | Upload interface: the one with SQM's root CAKE. Download uses `ifb4<interface>`, truncated to 15 characters. |
| `ul_if` | string | *(none)* | Upload interface, overriding `interface`; set with `dl_if`. |
| `dl_if` | string | *(none)* | Download interface, overriding `interface`; set with `ul_if`. |
| `ping_interface` | string | *(upload interface)* | Interface the pings leave through (notes below). Not in cake-autorate. |
| `ping_dscp` | string | *(none)* | Native pingers only. DSCP mark on their probes: `EF`, `CS4`, `AF21`, or empty/`CS0` for none (notes below). Not in cake-autorate. |
| `adjust_dl_shaper_rate` | boolean | `0` | Adjust the download rate; `0` only observes. cake-autorate: `1`. |
| `adjust_ul_shaper_rate` | boolean | `0` | Adjust the upload rate; `0` only observes. cake-autorate: `1`. |

| Interfaces | Result |
| --- | --- |
| `interface` alone | upload `interface`, download `ifb4<interface>` |
| `ul_if` + `dl_if` | that pair |
| only one of `ul_if`/`dl_if` | error |
| all three | the pair wins, warning logged |
| none | error when enabled or adjusting |

`ping_interface`:

| Pinger | Use |
| --- | --- |
| `native`, `native-ts` | socket bound to it |
| `fping`, `fping-ts` | passed as `-I`, unless `ping_extra_args` names one |
| `irtt` | binds to nothing; a different value is refused |

- Set it when the upload interface has no route of its own (a shaper device in front of `pppoe-wan`): probes bound there are all lost.
- No reply before the global ping timeout → a warning names this option.
- The interface coming back (a PPPoE reconnect) reopens the pingers at once.

`ping_dscp`:

- Marks the IPv4 TOS / IPv6 traffic class of `native` and `native-ts` probes; other pingers refuse a mark. Case is ignored.
- Your own CAKE already keeps the probes out of its queues' way; the mark only asks the ISP's network to do the same. A measurement aid, not a controller change: off, nothing differs from cake-autorate.
- Not every ISP honours it, and some drop or re-mark marked pings: if replies stop, set it back to empty.

CAKE qdiscs:

- cake-adapt adjusts existing qdiscs; SQM creates them; cake-adapt follows them appearing and disappearing.
- `cake_mq` (multi-queue CAKE, Linux 7.0, backported in OpenWrt 25.12) is controlled like one CAKE through its shared rate.
- `cake_mq` splits the rate equally among busy queues: uneven traffic gets less (testbed, 4 queues, bidirectional: 3.3 Mbit/s upload through a 6 Mbit/s shaper, plain CAKE about 7; [measured](../profiling/README.md#2026-10-10-cake-mq)). Use it only where one core cannot shape the line rate.

## Shaper rates

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `min_dl_shaper_rate_kbps` | integer | `5000` | Lowest download rate: what the line delivers without bufferbloat. |
| `base_dl_shaper_rate_kbps` | integer | `20000` | Download rate at low load. |
| `max_dl_shaper_rate_kbps` | integer | `80000` | Highest download rate the controller may try. |
| `min_ul_shaper_rate_kbps` | integer | `5000` | Lowest upload rate. |
| `base_ul_shaper_rate_kbps` | integer | `20000` | Upload rate at low load. |
| `max_ul_shaper_rate_kbps` | integer | `35000` | Highest upload rate. |

- Each direction: `minimum <= base <= maximum`.
- Choosing them: cake-autorate's [theory of operation](https://github.com/lynxthecat/cake-autorate#theory-of-operation).

## Reflectors and pinger

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `reflectors` | list | *(required)* | Hosts to ping; reliable, quick ICMP responders such as public DNS. For `irtt`, IRTT servers, as `host` (port 2112), `host:port` or `[IPv6]:port`. |
| `no_pingers` | integer | `6` | Reflectors pinged at a time; 1 to the number of reflectors. |
| `reflector_ping_interval_s` | decimal | `0.3` | Interval between pings to each active reflector. |
| `randomize_reflectors` | boolean | `1` | Shuffle the list at start. |
| `pinger_method` | string | `native` | See the table below. |
| `irtt_session_duration_m` | decimal | `10` | Length of each IRTT session (`irtt` only). |

| `pinger_method` | Probes | Needs |
| --- | --- | --- |
| `native` | ICMP echo from the daemon; half the round trip per direction | nothing |
| `native-ts` | ICMP timestamps; separate one-way delays (IPv4 only) | nothing |
| `fping`, `fping-ts` | as their native counterparts, from a child process | package `fping` |
| `irtt` | experimental: IRTT sessions to IRTT servers; separate one-way delays; about 5 MB of memory per session | package `irtt` |

- Reflectors come only from this list (no remote list as in cake-autorate).
- `native` default is a deliberate difference from cake-autorate (fping): no child process or package, less total CPU on the test VM.
- `native`/`native-ts`: numeric addresses only (no lookup over the measured link), refuse `ping_extra_args` and `ping_prefix_string`, never switch method on their own. Design: [native ICMP probes](design/native-icmp.md).
- `irtt` only: a reflector may name its port (`194.5.147.94:3501`, `[2401:8360:e:27::1a]:3501`); the other methods refuse one. A bare IPv6 address is passed in brackets, on port 2112.
- A missing `fping` or `irtt` package: the instance doesn't start; syslog names the package.
- `ping_extra_args` and `ping_prefix_string` live in `/etc/cake-adapt/exec` ([Options only root sets](#options-only-root-sets)).

## Output and logging

| Log | Path |
| --- | --- |
| section `main` | `/var/log/cake-adapt.log` |
| other sections | `/var/log/cake-adapt.<section>.log` |
| elsewhere | `log_file_path_override`, root only ([Options only root sets](#options-only-root-sets)) |

`/var` is RAM on OpenWrt: the defaults never write to flash.

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `log_to_file` | boolean | `1` | Write the log file. |
| `mqtt_enabled` | boolean | `0` | Forward this instance's records to MQTT (`cake-adapt-mqtt` or `-mqtt-ssl`). |
| `mqtt_host` | string | *(empty)* | Broker hostname or IPv4/IPv6 address; no scheme, brackets or port. Required with MQTT. |
| `mqtt_port` | integer | `1883` | Broker TCP port, 1–65535 (TLS commonly 8883). |
| `mqtt_topic` | string | `cake-adapt/log` | Publish topic, no `+` or `#`. |
| `mqtt_username` | string | *(empty)* | Optional. |
| `mqtt_password` | string | *(empty)* | Optional, needs a username; stored in UCI and the runtime file. |
| `mqtt_tls` | boolean | `0` | Certificate-verified TLS (`cake-adapt-mqtt-ssl`). |
| `mqtt_ca_file` | string | `/etc/ssl/certs/ca-certificates.crt` | CA file for TLS; absolute path. |
| `log_file_max_size_KB` | integer | `2000` | Rotate at this size; one `.old` kept. |
| `log_file_max_time_mins` | decimal | `10` | Rotate after this time. |
| `log_file_buffer_timeout_ms` | integer | `500` | Longest wait of a record in the write buffer. |
| `log_file_export_compress` | boolean | `1` | Compress the `SIGUSR1` export. |
| `debug` | boolean | `1` | Debug messages in the log file. |
| `log_DEBUG_messages_to_syslog` | boolean | `0` | Debug messages to syslog too. |
| `output_processing_stats` | boolean | `0` | `DATA` per reply; `TCP_QUEUE` with `tcp_delay_attribution`; `TCP_INJECT` each minute with `tcp_ts_request`. |
| `output_load_stats` | boolean | `0` | `LOAD` per traffic sample. |
| `output_reflector_stats` | boolean | `0` | `REFLECTOR` at each comparison. |
| `output_summary_stats` | boolean | `0` | `SUMMARY` per reply. |
| `output_cake_changes` | boolean | `0` | `SHAPER` per rate change. |
| `output_cpu_stats` | boolean | `0` | CPU usage. |
| `output_cpu_raw_stats` | boolean | `0` | Raw CPU counters. |
| `output_memory_stats` | boolean | `0` | Not in cake-autorate: `MEMORY` every 10 s (notes below). |

Records:

- Names, fields and units are cake-autorate's: its analysis tools work.
- `output_*` records are frequent: for diagnosis, not permanently.
- `MEMORY` fields from `/proc/self/status`: `RSS_KB`, `PEAK_RSS_KB` (highest VmHWM or sampled RSS; the kernel updates VmHWM lazily), `RSS_ANON_KB`, `DATA_KB`. About 60,000 lines a week; for finding leaks.

Signals and the writer thread:

| Item | Behaviour |
| --- | --- |
| `SIGUSR1` / `SIGUSR2` | export / empty the logs in place; `tail -f` stays attached across rotation and reset; ignored while starting and stopping, never inherited by pingers |
| Writer thread | writes file, terminal, syslog; rotation, export, reset; never holds up control |
| Queue | 128 KB; when behind (stuck logd), drops the oldest and logs `N older log lines and M syslog messages were overwritten: the log writer fell behind`; `SIGUSR1`/`SIGUSR2` never lost |

MQTT:

| Package | `mqtt_enabled '1'` | `mqtt_tls '1'` | LuCI shows |
| --- | --- | --- | --- |
| `cake-adapt` | warning, nothing sent, control continues | refused | no MQTT settings |
| `cake-adapt-mqtt` (`libmosquitto-nossl`) | plain MQTT | refused | MQTT, no TLS |
| `cake-adapt-mqtt-ssl` (`libmosquitto-ssl`) | plain or TLS | verified TLS | MQTT and TLS |

- One message = one generated log line, unchanged, no newline; only this instance's records; independent of `log_to_file`; no other syslog, no replay of files.
- Warning text on `cake-adapt`: `MQTT logging degraded: this package was built without MQTT support; install cake-adapt-mqtt or cake-adapt-mqtt-ssl`; broker settings unchecked.
- Refused TLS stops `cake-adapt -V` and the instance: `option 'mqtt_tls' requires the cake-adapt-mqtt-ssl package`. Never plain traffic in place of TLS.
- Unusable settings stay in UCI, checked again once MQTT is on.
- LuCI: **Advanced → Logging**; reads `/usr/share/cake-adapt/features` (empty, `mqtt`, or `mqtt tls`), hides what can't be used; `mqtt_enabled` left on with `cake-adapt` shows a warning (saving allowed). A daemon older than the variants has no features file, so MQTT is hidden: install daemon and LuCI of the same release.
- TLS: enable `mqtt_tls`, set the TLS port; `mqtt_ca_file` default comes from `ca-bundle`; certificates and hostnames always verified, no insecure mode.
- TLS off by default; plain MQTT sends credentials unencrypted. `cake-adapt-mqtt` has no OpenSSL or CA bundle; `cake-adapt` no MQTT library.

| MQTT transport | Value |
| --- | --- |
| Queue | 32 records (64 KiB); main thread only copies in |
| Threads | a sender and a libmosquitto network thread: publishing, DNS, authentication |
| Drops (silent) | disconnected, busy or full queue; records over 2047 bytes |
| Delivery | QoS 0, not retained, no disk spool; queue emptied on disconnect (no stale replay) |
| Connect | 5 s handshake deadline; retry every 10 s, no limit |
| DNS | off the control thread; an unresolvable name delays only MQTT; at most one lookup left running |
| Shutdown | waits at most about 1 s for the sender |

## TCP measurement (eBPF)

Not in cake-autorate. An eBPF socket filter, `/lib/bpf/cake-adapt-tcpdelay.o`, on the upload interface; without kernel BPF support: a warning, and the instance runs without it.

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `tcp_delay_attribution` | boolean | `0` | Echo pinger (`native`, `fping`): split the round trip by TCP-measured queue delays instead of half each way; only the direction holding the queue is slowed (notes below). |
| `ul_congest_ack_share` | decimal | `0` | `0` off, up to `1`: while upload is busy, hold download back so its ACKs leave room, never below this share of the upload rate (e.g. `0.45`). Not a reservation. |

Bufferbloat blame:

| `tcp_delay_attribution` | Who is slowed |
| --- | --- |
| `0` | download unless it delivers at least 98% of its rate; upload unless download delivers between `high_load_thr` and 98%; changes every traffic sample, not logged |
| `1` | the direction with the measured queue; the debug log says which (`attributed=`, `bufferbloat attribution changed`) |

For a slow upload, CAKE's plain `ack-filter` on the upload qdisc helps. Never `ack-filter-aggressive`.

### TCP timestamp injection (experimental)

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `tcp_ts_request` | boolean | `0` | Needs `tcp_delay_attribution`. Adds a TCP timestamp to clients' IPv6 SYNs without one, so they can be measured (Windows sends none). Renamed from `tcp_timestamp_inject`, which is no longer read. |

How it works:

- A second program in the same eBPF object rewrites such an IPv6 SYN leaving the upload interface; the server answers with its timestamp; a client that accepts (Windows does) then sends its own.
- Untouched: clients already sending timestamps; every IPv4 packet. Adding the option is the only change to any packet.
- Attached with tcx: SQM's qdiscs unaffected; the kernel removes the programs however cake-adapt stops.
- Opt-in because it changes SYNs (like MSS clamping, but adding an option).
- Managed Windows PC alternative (as administrator): `netsh int tcp set global timestamps=enabled`.

Refusals:

- A server that doesn't take it is skipped for a day by address and port, for every client. Refusal = answered without timestamp, reset the SYN, answered only to the resent SYN without it, or its answer never reached the client (client resent after the SYN-ACK or reset before sending).
- The refused connection isn't rescued; later ones are. A stall (below) is not a refusal and skips nothing.

| `TCP_INJECT` field | Counts |
| --- | --- |
| `INJECTED` | SYNs injected |
| `SKIPPED` | refused handshakes and SYNs left alone for a skipped server |
| `ACCEPTED` | injected handshakes whose server acknowledged the client's first data |
| `STALLED` | stalled handshakes |

Client clocks:

- After adopting it, a client sends its own clock; servers drop older-looking values (PAWS, RFC 7323, signed 32-bit difference): one injected value suits clocks within 2^31 ticks after it.
- Windows counts ms since boot, and Fast Startup keeps it running: any age is common. A misfit stalls that handshake (server re-sends its SYN-ACK), and that connection fails.

| Client state (per IPv6 address, kept a day) | Value injected | Suits uptimes |
| --- | --- | --- |
| unknown | 1 | up to 24.8 days |
| a handshake with 1 stalled | 0x80000000 | 24.8–49.7 days |
| clock learned (first adopting connection) | its own clock | any |

- IPv4 left alone: behind NAT all clients share one address, so one value can't suit every clock.
- IPv6 behind NAT66 or NPTv6 isn't handled: leave the option off there.

## Idle, sleep and stall

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `enable_sleep_function` | boolean | `1` | Stop pinging while the line is idle. |
| `connection_active_thr_kbps` | integer | `2000` | Above this counts as active; with sleep on, at most either minimum rate. |
| `sustained_idle_sleep_thr_s` | decimal | `60.0` | Idle time before sleeping. |
| `min_shaper_rates_enforcement` | boolean | `0` | Both rates to minimum on sleep or a global ping timeout. |
| `stall_detection_thr` | integer | `5` | Consecutive missed replies, with traffic below `connection_stall_thr_kbps`, that mean a stall. |
| `connection_stall_thr_kbps` | integer | `10` | Traffic below this allows a stall. |
| `global_ping_response_timeout_s` | decimal | `10.0` | No reply from any reflector this long restarts the pingers. |

No `startup_wait_s` (cake-autorate has one): cake-adapt follows the kernel's qdisc events.

## Controller tuning

Defaults are cake-autorate's and suit most lines.

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `dl_owd_delta_delay_thr_ms` | decimal | `30.0` | Download delay increase that counts as bufferbloat. |
| `ul_owd_delta_delay_thr_ms` | decimal | `30.0` | Upload delay increase that counts as bufferbloat. |
| `dl_avg_owd_delta_max_adjust_up_thr_ms` | decimal | `10.0` | At high load, the download increase shrinks from largest (no added delay) to smallest (this average increase). |
| `ul_avg_owd_delta_max_adjust_up_thr_ms` | decimal | `10.0` | The same for upload. |
| `dl_avg_owd_delta_max_adjust_down_thr_ms` | decimal | `60.0` | On bufferbloat, the download cut grows from smallest (at `dl_owd_delta_delay_thr_ms`) to largest (this average increase). |
| `ul_avg_owd_delta_max_adjust_down_thr_ms` | decimal | `60.0` | The same for upload. |
| `bufferbloat_detection_window` | integer | `6` | Recent samples examined. |
| `bufferbloat_detection_thr` | integer | `3` | Delayed samples in the window that mean bufferbloat. |
| `high_load_thr` | decimal | `0.75` | Share of the shaper rate in use that counts as high load. |
| `shaper_rate_min_adjust_down_bufferbloat` | decimal | `0.99` | Smallest cut on bufferbloat (multiplier). |
| `shaper_rate_max_adjust_down_bufferbloat` | decimal | `0.75` | Largest cut on bufferbloat (multiplier). |
| `shaper_rate_min_adjust_up_load_high` | decimal | `1.0` | Smallest increase at high load (multiplier). |
| `shaper_rate_max_adjust_up_load_high` | decimal | `1.04` | Largest increase at high load (multiplier). |
| `shaper_rate_adjust_down_load_low` | decimal | `0.99` | Decay toward base from above at low load. |
| `shaper_rate_adjust_up_load_low` | decimal | `1.01` | Recovery toward base from below at low load. |
| `bufferbloat_refractory_period_ms` | integer | `300` | Minimum time between cuts. |
| `decay_refractory_period_ms` | integer | `1000` | Minimum time between low-load decay steps. |
| `alpha_baseline_increase` | decimal | `0.001` | How fast a reflector's baseline rises. |
| `alpha_baseline_decrease` | decimal | `0.9` | How fast it falls. |
| `alpha_delta_ewma` | decimal | `0.095` | Smoothing of the delay increase. |

## Reflector health

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `reflector_health_check_interval_s` | decimal | `1.0` | Interval between health checks. |
| `reflector_response_deadline_s` | decimal | `1.0` | Silent longer = an offence. |
| `reflector_misbehaving_detection_window` | integer | `60` | Health checks examined. |
| `reflector_misbehaving_detection_thr` | integer | `3` | Offences in the window that replace a reflector. |
| `reflector_replacement_interval_mins` | decimal | `60` | Replace a random reflector anyway, this often. |
| `reflector_comparison_interval_mins` | decimal | `1` | Compare active reflectors, this often. |
| `reflector_sum_owd_baselines_delta_thr_ms` | decimal | `20.0` | Baseline gap to the best reflector that replaces one. |
| `reflector_owd_delta_ewma_delta_thr_ms` | decimal | `10.0` | Delay-increase gap to the best that replaces one. |
| `retain_reflector_stats` | boolean | `1` | Keep a replaced reflector's baseline for reuse. |

- Each replacement is logged at INFO (`reflector replaced: slot=… reflector=… replacement=…`). More than 5 within 60 s sends one syslog WARNING per burst (`reflector replacement degraded`): the reflectors keep missing health checks, often from loss on the path.
- `native` and `fping` restart their probes on a replacement. `irtt` moves only that slot's session, and its new reflector gets 3 s for the handshake before health checks count.

## Timing

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `monitor_achieved_rates_interval_ms` | integer | `200` | Traffic sampling interval. |
| `monitor_cpu_usage_interval_ms` | integer | `2000` | CPU sampling interval (`output_cpu_stats`). |
| `if_up_check_interval_s` | decimal | `10.0` | Retry for a missing interface or qdisc, or a pinger that failed to start. |

## Multiple instances

```uci
config cake_adapt 'primary'
	option enabled '1'
	option interface 'wan1'
	...

config cake_adapt 'secondary'
	option enabled '1'
	option interface 'wan2'
	...
```

- Each instance needs its own CAKE pair; two must never control the same ones.
- Logs follow the section: `/var/log/cake-adapt.primary.log`.

## Options only root sets

These four make root run a program or file, pick its arguments, or pick where it writes, so they live in `/etc/cake-adapt/exec` (UCI syntax, root only, out of LuCI's reach), section `cake_adapt_exec` named after the instance:

```uci
config cake_adapt_exec 'main'
	option config_file '/etc/cake-adapt/config.main.sh'
	option ping_prefix_string 'mwan3 use wan'
	option ping_extra_args '-S 192.0.2.1'
	option log_file_path_override '/tmp/cake-adapt'
```

| Name | Type | Default | Description |
| --- | --- | --- | --- |
| `config_file` | string | *(empty)* | cake-autorate format shell file filling options the section leaves unset ([below](#standalone-shell-configuration)). |
| `ping_prefix_string` | string | *(empty)* | Words before `fping` or `irtt`, e.g. a wrapper for another routing context. |
| `ping_extra_args` | string | *(empty)* | Extra `fping`/`irtt` arguments (irtt's `-o` writes a file as root); `native`/`native-ts` refuse it. |
| `log_file_path_override` | string | *(empty)* | Log directory instead of `/var/log` (same file name); relative to where the daemon starts (`/` for the service); created when missing (a `/tmp` folder after a reboot); on flash it wears it. If the file still cannot be opened, the daemon warns in syslog and runs without it. |

| Situation | Result |
| --- | --- |
| Any of them in `/etc/config/cake-adapt` | config refused, syslog says where it belongs; a running instance keeps its config; LuCI warns |
| `/etc/cake-adapt/exec` unparsable | refused too (never read as empty) |
| `cake-adapt` by hand without `-C` | reads `/etc/config/cake-adapt`, refuses `ping_prefix_string`, `ping_extra_args`, `log_file_path_override` there |
| `/etc/cake-adapt/exec` changed | not watched: run `/etc/init.d/cake-adapt reload` |

## Standalone shell configuration

`config_file` reuses a cake-autorate format configuration:

```uci
config cake_adapt 'main'
	option enabled '1'
```

```bash
ul_if='eth1'
dl_if='ifb4eth1'
adjust_dl_shaper_rate=1
min_dl_shaper_rate_kbps=5000
base_dl_shaper_rate_kbps=20000
max_dl_shaper_rate_kbps=80000
reflectors=(1.1.1.1 1.0.0.1 8.8.8.8 8.8.4.4 9.9.9.9 9.9.9.10)
```

| Rule | Detail |
| --- | --- |
| Precedence | defaults < file < UCI; the file fills only options UCI leaves unset (remove an option from the section to take it from the file) |
| Stay put | `enabled` in UCI; `config_file` in `/etc/cake-adapt/exec` |
| Runtime file | at start, `/var/run/cake-adapt/<section>.uci`: that section copied with `uci get`/`uci set` for every known option; a separate Bash process fills the unset ones from the file |
| Safety | validated like UCI; cake-adapt never executes the file itself; the file is Bash: use only a trusted, root-only file |
| Reload | `/etc/config/cake-adapt` changes reload the service; changes to `exec` or the shell file need `reload` or `restart` |
| Bash | not a dependency; install `bash` for `config_file`; without it the instance doesn't start (`cannot read Bash file <path>: bash is not installed`); UCI-only instances never need it |
