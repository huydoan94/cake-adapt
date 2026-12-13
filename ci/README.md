# Temporary CI override (remove when OpenWrt 25.12 is fixed)

`mosquitto/` is OpenWrt's `net/mosquitto` from the `openwrt-25.12` branch at
`889d22898f41d579c0c7e4629ee6dc67593b46d3`, unchanged except `PKG_HASH`. That
branch expects `47d66fc9...` for `mosquitto-2.0.23.tar.gz`, but mosquitto.org
and OpenWrt's own mirrors serve `dc815cbd...`, the value `master` adopted in
`b0e13ef9e` ("mosquitto: fix mosquitto package hash", 2026-12-07). The CI
action installs cake-adapt with `feeds install -p <this feed>`, which prefers
this copy for the libmosquitto dependency of the MQTT variants.

Delete this folder once `openwrt-25.12` carries the fixed hash.
