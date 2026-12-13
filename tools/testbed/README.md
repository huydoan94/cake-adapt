# Emulated bloated-ISP testbed

Network namespaces on an OpenWrt VM: real bufferbloat, real TCP, isolated from
the VM's own WAN and SQM.

| Rule | Where |
| --- | --- |
| Target | x86 test VM; Filogic/arm64 only on explicit request |
| VM permissions | [AGENTS.md](../../AGENTS.md) |
| Test-log inode, cleanup | [docs/agents/vm-testing.md](../../docs/agents/vm-testing.md) |
| Run plan, harness review | [COLLABORATION.md](../../COLLABORATION.md) → `test-systems.md` in `~/ai-working-definitions/` |
| State | `HANDOFF.md`: target, approvals, evidence, remaining checks |
| Installs, downloads | need an approval; no production access |

```text
[cpe]  cwan: CAKE egress (upload); ingress -> ifb4cwan CAKE (download)
  | veth
[isp]  netem 10 ms base delay + tbf bottleneck with a 500 ms buffer, each way
  | veth
[inet] iperf3 servers (5201, 5202), reflectors 10.99.0.11-16, probe 10.99.0.20
```

- Image needs `kmod-veth`, `kmod-netem`, `iperf3`, `tcpdump`, `ip-full`.
- Copy the scripts to `/tmp/cake-adapt-test/` on the VM.
- Start background processes with `ip netns exec` directly (not a shell function), so `$!` is the real process.
- Don't take VM CPUs offline to emulate a smaller router: it breaks shaping; pin processes instead.
- Results: summarized in the [test history](../../profiling/README.md); raw data stays with whoever ran it.

| Script | Purpose |
| --- | --- |
| `testbed.sh up \| down \| rate UL DL` | create/remove the namespaces; change bottleneck rates (Mbit/s, default 8 up / 40 down) without flushing the queue. `CAKE_MQ=1`: 4 queues and root `cake_mq` |
| `run.sh NAME BINARY PINGER UP THR DOWN` | one variant in `cpe`: idle, upload, upload with a capacity drop, download, both; independent 100 ms `fping` probe; `iperf3` JSON (environment below) |
| `analyze.py RESULTS` | added RTT percentiles, time above 15/30 ms, capacity used per phase |
| `queues.py RUN` | `TCP_QUEUE` and fping RTT/2 against the sampled ISP backlog (`BACKLOG=1`, `output_processing_stats`): percentiles, correlation, detection, false alarms |
| `acks.sh MODE [NAME]` | CAKE under a 1/30 Mbit/s bottleneck with `MODE` `no-ack-filter`/`ack-filter`; 1, 4, 8 downloads ± upload; upload captured after CAKE; ICMP and 64/200 kbit/s UDP probes (starts `udpping`). `DAEMON=<binary>`: daemon controls download with `ul_congest_ack_share` `ACK_SHARE` |
| `acks.py RUN` | ACK share, probe latency and loss, goodput, ISP backlog, download shaper per phase |
| `bench.sh NAME BINARY OBJECT` | TCP filter cost: installs `OBJECT`, 60 s of 4 downloads + 1 upload, BPF runs and ns per run (`kernel.bpf_stats_enabled` first), daemon CPU ticks. `ADJUST=0` fixes the shapers |
| `inject.sh [BINARY]` | `tcp_ts_request`: Windows-like client vs servers that accept, reject the SYN-ACK, reset or drop timestamped SYNs; then daemon stopped and killed, a SYN shows nothing rewritten. Needs nftables. IPv6 (`fd99::2`) default; `SERVER=10.99.0.2` checks IPv4 is untouched |
| `echo.sh NAME BINARY` | upload estimates when the server delays its echo: app-limited downloads (bursts every 100/500 ms), `tcpthink` (0–50, 0–200 ms think), against bulk traffic with fixed shapers; `THINK_ONLY=1` |
| `remote.sh NAME BINARY` | congestion beyond the ISP for ports 5203/5204 only (`REMOTE_UL`/`REMOTE_DL`, 300 ms buffers); remote alone and mixed; `TCP_ATTRIBUTION=0\|1` |
| `remote.py RUN...` | probe RTT, true ISP and remote queues, shaper rates and cuts, flags, throughput per phase |
| `clock.sh NAME BINARY MODE` | `tcp_ts_request` vs a Windows-like client (nftables blanks its SYN timestamp, zeroes the SYN-ACK echo); `MODE` = its `net.ipv4.tcp_timestamps` (2 uptime, 1 random). Two rounds, 20 servers. `OLD_CLOCK=N` (3000000000 = Windows up 34.7 days), `PARALLEL=1` |
| `tcpthink.c` | request-response on one connection: `-s PORT THINK_MS[-MAX_MS] BYTES`, `-c ADDRESS PORT SECONDS GAP_MS REQUEST RESPONSE`; a hung client exits 5 s after its run |
| `udpping.c` | constant-rate UDP echo (`-s PORT`) for VoIP-like latency and loss |
| `shapers.py RESULTS` | shaper and achieved rates, time with upload shaper above the bottleneck, cuts, from LOAD and SHAPER |

`run.sh` environment (defaults):

| Variable | Default | Meaning |
| --- | --- | --- |
| `UL_CAP`, `DL_CAP`, `UL_STEP` | 8, 40, 4 | bottleneck Mbit/s |
| `UL_MIN`/`UL_BASE`/`UL_MAX` | 2000/6000/12000 | upload shaper kbit/s |
| `DL_MIN`/`DL_BASE`/`DL_MAX` | 10000/30000/60000 | download shaper kbit/s |
| `ACTIVE_THR` | 2000 | `connection_active_thr_kbps` |
| `TCP_ATTRIBUTION`, `ACK_FILTER` | 0, 0 | |
| `BACKLOG` | unset | `1` samples ISP queues every 100 ms |
| `CAKE_MQ` | unset | as for `testbed.sh` |

Build `tcpthink.c` and `udpping.c` with the OpenWrt toolchain.
