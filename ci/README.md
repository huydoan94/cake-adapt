# Temporary CI override

| | |
|---|---|
| What | `mosquitto/` = OpenWrt 25.12 `net/mosquitto` (`889d228`), only `PKG_HASH` changed |
| Why | 25.12 expects `47d66fc9…`; every mirror serves `dc815cbd…` (master fixed it in `b0e13ef9e`) |
| How | the SDK action's `feeds install -p` prefers this feed for libmosquitto |
| Remove | when `openwrt-25.12` has the fix |
