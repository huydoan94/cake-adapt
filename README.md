# cake-adapt

Keeps a busy internet line responsive. On an OpenWrt router it adjusts SQM's
CAKE shaper to the line's real capacity: slower when delay builds, faster when
the line is clear, within your limits. Best on variable lines (cellular,
Starlink, cable, busy DSL or fibre).

## Thanks to cake-autorate

cake-adapt is a native C port of
[cake-autorate](https://github.com/lynxthecat/cake-autorate) by lynxthecat and
its community, who designed the method; its documentation explains it best.
cake-adapt is not affiliated with them, and its bugs are its own. Please
support [the original project](https://github.com/lynxthecat/cake-autorate) too.

## What you need

| Need | Why |
| --- | --- |
| OpenWrt 25.12 | |
| SQM with CAKE on the WAN (for example `sqm-scripts`) | cake-adapt adjusts those shapers; it does not create them |
| Hardware flow offloading off | offloaded traffic skips CAKE |
| No cake-autorate (or other tool) on the same shapers | they would fight |

## Install

Get the package for your router from the
[releases page](https://github.com/huydoan94/cake-adapt/releases):

```sh
scp x86_64_cake-adapt-1.0.7-r1.apk root@router:/tmp/cake-adapt.apk
ssh root@router
apk add --allow-untrusted /tmp/cake-adapt.apk
```

| Package | MQTT log forwarding |
| --- | --- |
| `cake-adapt` | no |
| `cake-adapt-mqtt` | yes |
| `cake-adapt-mqtt-ssl` | yes, with TLS |
| `luci-app-cake-adapt` | web interface (add to any of the above) |

## Set up

Edit `/etc/config/cake-adapt`:

```uci
config cake_adapt 'main'
	option enabled '1'
	option interface 'wan'

	option adjust_dl_shaper_rate '0'
	option adjust_ul_shaper_rate '0'

	option min_dl_shaper_rate_kbps '5000'
	option base_dl_shaper_rate_kbps '20000'
	option max_dl_shaper_rate_kbps '80000'
	option min_ul_shaper_rate_kbps '5000'
	option base_ul_shaper_rate_kbps '20000'
	option max_ul_shaper_rate_kbps '35000'

	list reflectors '1.1.1.1'
	list reflectors '8.8.8.8'
	...
```

| Option | Meaning |
| --- | --- |
| `interface` | the device SQM shapes for upload (`tc qdisc show`) |
| `min_*` | lowest rate (kbit/s) the line still handles without lag |
| `base_*` | rate for a quiet line |
| `max_*` | highest rate cake-adapt may try |
| `reflectors` | numeric IP addresses pinged to measure delay; keep at least six |

Rate changes start off, so you can watch first. When the log looks right:

```sh
uci set cake-adapt.main.adjust_dl_shaper_rate='1'
uci set cake-adapt.main.adjust_ul_shaper_rate='1'
uci commit cake-adapt
/etc/init.d/cake-adapt restart
```

Every option: [configuration reference](docs/configuration.md).

## Run and check

```sh
/etc/init.d/cake-adapt enable
/etc/init.d/cake-adapt start

logread -e cake-adapt             # start, stop, warnings and errors
tail -f /var/log/cake-adapt.log   # what it measures and decides
```

| Task | Command or note |
| --- | --- |
| Apply a config change | `/etc/init.d/cake-adapt reload`; a refused config keeps the old one and logs why |
| One instance of several | `/etc/init.d/cake-adapt restart main` |
| Version | `cake-adapt -v` |
| Flash wear | none: logs stay in RAM (`/var/log`) |

## Usage

| Feature | Details |
| --- | --- |
| Web interface | **Services → CAKE Adapt**. Status: state, Start/Restart/Stop, rates, load, added delay, 5-minute charts. Configuration: every setting in tabs, checked before saving; **Save & Apply** reloads |
| Switch variant | `apk del <installed variant> && apk add --allow-untrusted ./<variant>.apk`; config kept; only one variant at a time |
| MQTT | broker in LuCI or the [MQTT options](docs/configuration.md#output-and-logging); logs dropped while unreachable, reconnect every 10 s; without TLS, logs and passwords travel unencrypted |

Upgrading from 0.3.19 or earlier:

- cake-adapt pings by itself and no longer installs `fping`; with `pinger_method` `fping` or `fping-ts`, run `apk add fping`.
- `config_file`, `ping_prefix_string`, `ping_extra_args` and `log_file_path_override` belong in `/etc/cake-adapt/exec` ([details](docs/configuration.md#options-only-root-sets)).

## More

| Doc | Content |
| --- | --- |
| [Configuration](docs/configuration.md) | every option and its default |
| [How it works](docs/technical.md) | design, differences from cake-autorate |
| [Development](docs/development.md) | building and testing |
| [Flowcharts](https://raw.githack.com/huydoan94/cake-adapt/main/flowchart/index.html) | the code as diagrams |
| [Test evidence](profiling/README.md) | measured runs |

## License

GNU General Public License version 2 only. See [`LICENSE`](LICENSE).
