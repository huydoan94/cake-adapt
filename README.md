# cake-adapt

cake-adapt keeps your internet connection responsive when it's busy. It runs on
an OpenWrt router and tunes SQM's CAKE shaper to what your line can really
carry: it slows the shaper down as soon as delay starts to build, and speeds it
back up when the line is clear, always within limits you set.

It helps most on lines whose speed changes: cellular, Starlink, cable, or busy
DSL and fibre.

## Thanks to cake-autorate

cake-adapt is a native C port of
[cake-autorate](https://github.com/lynxthecat/cake-autorate), created by
lynxthecat and developed with its community. They designed the method cake-adapt
follows, and their documentation is still the best explanation of how it works.
cake-adapt isn't affiliated with them, and its bugs are its own. If you find it
useful, please support [the original project](https://github.com/lynxthecat/cake-autorate)
too.

## Before you start

You'll need OpenWrt 25.12 with SQM and CAKE already set up on your WAN, for
example with `sqm-scripts`. cake-adapt adjusts those shapers; it doesn't create
them. Turn hardware flow offloading off, because offloaded traffic skips CAKE.

Don't run cake-adapt alongside cake-autorate, or anything else that changes the
same shapers: they would fight over the rate.

## Install

Download the package for your router from the
[releases page](https://github.com/huydoan94/cake-adapt/releases) and install it:

```sh
scp x86_64_cake-adapt-1.0.10-r1.apk root@router:/tmp/cake-adapt.apk
ssh root@router
apk add --allow-untrusted /tmp/cake-adapt.apk
```

Most people want plain `cake-adapt`. If you'd like its logs sent to an MQTT
broker, take `cake-adapt-mqtt` instead, or `cake-adapt-mqtt-ssl` for TLS. For
the web interface, install `luci-app-cake-adapt` the same way.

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

`interface` is the device SQM shapes for upload (`tc qdisc show` lists it). The
rates are in kbit/s for each direction: the minimum is the lowest speed your
line still handles without lag, the base is the speed for a quiet line, and
the maximum is the highest cake-adapt may try. The reflectors are addresses
cake-adapt pings to measure delay; keep at least six, as numeric IP addresses.

Rate changes start switched off, so you can watch what cake-adapt would do
first. When the log looks right, turn them on:

```sh
uci set cake-adapt.main.adjust_dl_shaper_rate='1'
uci set cake-adapt.main.adjust_ul_shaper_rate='1'
uci commit cake-adapt
/etc/init.d/cake-adapt restart
```

Every other option is in the [configuration reference](docs/configuration.md).

## Run and check

```sh
/etc/init.d/cake-adapt enable
/etc/init.d/cake-adapt start

logread -e cake-adapt             # start, stop, warnings and errors
tail -f /var/log/cake-adapt.log   # what it measures and decides
```

After changing the configuration, run `/etc/init.d/cake-adapt reload`. If the
new configuration is refused, cake-adapt keeps running the old one and logs
why. With several instances, add the section name, like
`/etc/init.d/cake-adapt restart main`. `cake-adapt -v` prints the installed
version. Logs live in RAM (`/var/log`), so nothing wears your flash.

## Using it

**Web interface.** `luci-app-cake-adapt` adds **Services → CAKE Adapt**. The
Status page shows each instance in a tab: its state, current rates, load and
added delay, ten-minute charts, each reflector's latest reply and missed health
checks, and Start/Restart/Stop buttons. The Configuration page
has every setting in tabs, checks them before saving, and **Save & Apply**
reloads the service.

**Switching packages.** Only one of `cake-adapt`, `cake-adapt-mqtt` and
`cake-adapt-mqtt-ssl` can be installed at a time. To switch, remove the one you
have and add the other; your configuration is kept:

```sh
apk del cake-adapt && apk add --allow-untrusted ./<variant>.apk
```

**MQTT.** With an MQTT package, set the broker in LuCI or in the
[MQTT options](docs/configuration.md#output-and-logging). While the broker is
unreachable, logs are dropped and cake-adapt tries to reconnect every 10
seconds. Without TLS, logs and passwords travel unencrypted.

**Upgrading from 0.3.19 or earlier.** cake-adapt now pings by itself and no
longer installs `fping`; if you set `pinger_method` to `fping` or `fping-ts`,
run `apk add fping`. Also, `config_file`, `ping_prefix_string`,
`ping_extra_args` and `log_file_path_override` now belong in
`/etc/cake-adapt/exec` ([details](docs/configuration.md#options-only-root-sets)).

## Learn more

- [Configuration reference](docs/configuration.md): every option and its default.
- [How it works](docs/technical.md), and how it differs from cake-autorate.
- [Development](docs/development.md): building and testing.
- [Flowcharts](https://raw.githack.com/huydoan94/cake-adapt/main/flowchart/index.html)
  of the code, and the [test history](profiling/README.md).

## License

GNU General Public License version 2 only. See [`LICENSE`](LICENSE).
