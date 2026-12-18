# shellcheck shell=sh
# sdk-dependencies.sh: sourced by sdk-build.sh, which provides repo, sdk, tree
# (sdk or source), log, fail and sdk_make, and for each variant package and
# mqtt_variant (empty for the base variant, else nossl or ssl).
#
# Prepares a fresh or partly built OpenWrt SDK or source tree for the package:
# its links and feeds, on a source tree the host tools and toolchain, then the
# libraries the selected variant links against. Every package build uses
# NO_DEPS=1, so make never recurses into other packages or the kernel.

# The libraries in build order, one per line:
# package|feed|source|ready|selections. The source names the make target
# (package/<source>/compile); ready is the file, under the target staging
# directory, that a finished build leaves; the selections keep each source to
# the one package the build needs. The toolchain package comes first: it records
# that the toolchain provides libc and libgcc, which packaging any library needs.
sdk_dependencies() {
	printf '%s\n' \
		'libc|base|toolchain|pkginfo/libc.provides|' \
		'liblua|base|lua|stamp/.lua_installed|CONFIG_PACKAGE_liblua=m CONFIG_PACKAGE_lua= CONFIG_PACKAGE_luac= CONFIG_PACKAGE_lua-examples=' \
		'libjson-c|base|libjson-c|stamp/.libjson-c_installed|CONFIG_PACKAGE_libjson-c=m' \
		'libubox|base|libubox|stamp/.libubox_installed|CONFIG_PACKAGE_libubox=m CONFIG_PACKAGE_libblobmsg-json=m CONFIG_PACKAGE_libjson-script= CONFIG_PACKAGE_jshn= CONFIG_PACKAGE_libubox-lua=' \
		'libuci|base|uci|stamp/.uci_installed|CONFIG_PACKAGE_libuci=m CONFIG_PACKAGE_uci= CONFIG_PACKAGE_libuci-lua=' \
		'libubus|base|ubus|stamp/.ubus_installed|CONFIG_PACKAGE_libubus=m CONFIG_PACKAGE_ubus= CONFIG_PACKAGE_ubusd= CONFIG_PACKAGE_libubus-lua=' \
		'libnl-tiny|base|libnl-tiny|stamp/.libnl-tiny_installed|CONFIG_PACKAGE_libnl-tiny=m' \
		'zlib|base|zlib|stamp/.zlib_installed|CONFIG_PACKAGE_zlib=m CONFIG_PACKAGE_zlib-dev='
	# elfutils needs argp outside glibc and fts on musl.
	sdk_config_has CONFIG_USE_GLIBC=y ||
		printf '%s\n' 'argp-standalone|base|argp-standalone|stamp/.argp-standalone_installed|CONFIG_PACKAGE_argp-standalone=m'
	if sdk_config_has CONFIG_USE_MUSL=y || ! sdk_config_has CONFIG_USE_GLIBC=y; then
		printf '%s\n' 'musl-fts|base|musl-fts|stamp/.musl-fts_installed|CONFIG_PACKAGE_musl-fts=m'
	fi
	printf '%s\n' \
		'libelf|base|elfutils|stamp/.elfutils_installed|CONFIG_PACKAGE_libelf=m CONFIG_PACKAGE_libdw= CONFIG_PACKAGE_libasm=' \
		'libbpf|base|libbpf|stamp/.libbpf_installed|CONFIG_PACKAGE_libbpf=m'
	# The base variant links no MQTT library.
	[ -n "$mqtt_variant" ] || return 0
	printf '%s\n' 'libcares|packages|c-ares|stamp/.c-ares_installed|CONFIG_PACKAGE_libcares=m'
	[ "$mqtt_variant" != ssl ] || printf '%s\n' 'libopenssl|base|openssl|stamp/.openssl_installed|CONFIG_PACKAGE_libopenssl=m CONFIG_PACKAGE_libopenssl-afalg= CONFIG_PACKAGE_libopenssl-devcrypto= CONFIG_PACKAGE_libopenssl-padlock= CONFIG_PACKAGE_libopenssl-legacy= CONFIG_PACKAGE_libopenssl-conf= CONFIG_PACKAGE_openssl-util= CONFIG_OPENSSL_ENGINE_BUILTIN= CONFIG_OPENSSL_ENGINE_BUILTIN_AFALG= CONFIG_OPENSSL_ENGINE_BUILTIN_DEVCRYPTO= CONFIG_OPENSSL_ENGINE_BUILTIN_PADLOCK='
	other=ssl
	[ "$mqtt_variant" != ssl ] || other=nossl
	printf '%s\n' "libmosquitto-$mqtt_variant|packages|mosquitto|stamp/.mosquitto.${mqtt_variant}_installed|BUILD_VARIANT=$mqtt_variant CONFIG_PACKAGE_libmosquitto-$mqtt_variant=m CONFIG_PACKAGE_libmosquitto-$other= CONFIG_PACKAGE_libmosquittopp= CONFIG_PACKAGE_mosquitto-ssl= CONFIG_PACKAGE_mosquitto-nossl= CONFIG_PACKAGE_mosquitto-client-ssl= CONFIG_PACKAGE_mosquitto-client-nossl= CONFIG_MOSQUITTO_LWS= CONFIG_MOSQUITTO_DYNAMIC_SECURITY= CONFIG_MOSQUITTO_CTRL= CONFIG_MOSQUITTO_PASSWD="
}

sdk_config_has() { # SETTING
	[ -f "$sdk/.config" ] && grep -qx "$1" "$sdk/.config"
}

# Options every package build passes: no recursion, no unrelated packages, and
# OpenWrt's own BPF compiler when the configuration has not chosen one yet.
sdk_build_options() {
	printf '%s' "NO_DEPS=1 CONFIG_ALL= CONFIG_ALL_NONSHARED= CONFIG_BUILD_NLS= -j$jobs"
	grep -Eqs '^CONFIG_USE_LLVM_(HOST|PREBUILT|BUILD)=y$' "$sdk/.config" ||
		printf ' %s' CONFIG_USE_LLVM_BUILD=y
}

sdk_link() { # LINK TARGET REQUIRED
	current=$(readlink -f "$sdk/$1" 2>/dev/null)
	[ "$current" = "$2" ] && return 0
	if [ -e "$sdk/$1" ] || [ -L "$sdk/$1" ]; then
		[ -z "$3" ] || fail 2 "$sdk/$1 does not point to this repository (it is: ${current:-a broken link})" \
			"Fix it with: ln -sfn $2 $sdk/$1"
		echo "note: $1 points elsewhere; it is not built"
		return 0
	fi
	ln -s "$2" "$sdk/$1" || fail 2 "could not link $sdk/$1 to $2"
	echo "Linked $1 to $2"
}

# The package signing key, made as package/Makefile makes it: only its own
# package/compile step does, which a NO_DEPS=1 build of one package skips.
sdk_signing_key() {
	[ -f "$sdk/private-key.pem" ] && return 0
	openssl=$sdk/staging_dir/host/bin/openssl
	[ -x "$openssl" ] || fail 2 "cannot make the package signing key: $openssl is missing"
	echo "Creating the package signing key"
	"$openssl" ecparam -name prime256v1 -genkey -noout -out "$sdk/private-key.pem" &&
		"$openssl" ec -in "$sdk/private-key.pem" -pubout >"$sdk/public-key.pem" 2>>"$log" ||
		fail 2 "could not make the package signing key in $sdk"
}

# Links the packages, fetches missing feeds and, on a source tree, builds the
# host tools and toolchain once; then makes the signing key if it is missing.
prepare_tree() {
	sdk_link package/cake-adapt "$repo" 1
	sdk_link package/luci-app-cake-adapt "$repo/luci-app-cake-adapt" ''
	# An SDK takes its base packages from a feed; a source tree has them in package/.
	feeds=packages
	[ "$tree" = source ] || feeds="base $feeds"
	# The luci feed is fetched only when the tree's feed list names it: without
	# it the LuCI app is not built, and the daemon still is.
	feeds_conf=$sdk/feeds.conf
	[ -f "$feeds_conf" ] || feeds_conf=$sdk/feeds.conf.default
	if grep -Eq '^src-[a-z]+[[:space:]]+(--[^[:space:]]+[[:space:]]+)*luci([[:space:]]|$)' "$feeds_conf" 2>/dev/null; then
		feeds="$feeds luci"
	fi
	for feed in $feeds; do
		[ -f "$sdk/feeds/$feed.index" ] && continue
		echo "Fetching the $feed feed"
		(cd "$sdk" && ./scripts/feeds update "$feed") >>"$log" 2>&1 ||
			fail 2 "could not fetch the $feed feed (see $log)"
	done
	if [ "$tree" = sdk ]; then
		# A fresh SDK gets its .config, which names the target, from defconfig.
		if [ ! -f "$sdk/.config" ]; then
			echo "Creating the SDK's .config"
			sdk_make -C "$sdk" defconfig || fail 2 "make defconfig failed in $sdk (see $log)"
		fi
		sdk_signing_key
		return 0
	fi
	[ -f "$sdk/.config" ] || fail 2 "$sdk has no .config; choose its target first, for example:" \
		"  printf 'CONFIG_TARGET_x86=y\\nCONFIG_TARGET_x86_64=y\\n' >$sdk/.config && make -C $sdk defconfig"
	set -- "$sdk"/staging_dir/toolchain-*/stamp/.gcc_final_installed
	toolchain_target=$(sed -n 's/^CONFIG_TARGET_ARCH_PACKAGES="\(.*\)"$/\1/p' "$sdk/.config")
	built=
	for stamp in "$@"; do
		case $stamp in *"/toolchain-$toolchain_target"[_-]*) [ -f "$stamp" ] && built=1 ;; esac
	done
	if [ -z "$built" ]; then
		echo "Building the host tools and toolchain for $toolchain_target (once; this takes a while)"
		# shellcheck disable=SC2046 # the options are words without spaces.
		sdk_make -C "$sdk" $(sdk_build_options | sed 's/NO_DEPS=1 //') tools/install toolchain/install ||
			fail 2 "could not build the host tools and toolchain (see $log)"
	fi
	# Packaging needs the host apk (and the host Lua it builds with); an SDK ships
	# it, and a source tree builds it only in its full package/compile step.
	if [ ! -x "$sdk/staging_dir/host/bin/apk" ]; then
		echo "Building the host apk tool"
		for host in utils/lua system/apk; do
			# shellcheck disable=SC2046 # the options are words without spaces.
			sdk_make -C "$sdk" "package/$host/host/compile" $(sdk_build_options) ||
				fail 2 "could not build the host ${host#*/} (see $log)"
		done
	fi
	sdk_signing_key
}

# The SSL and non-SSL libmosquitto share a soname, so a stamp alone cannot tell
# which one is staged.
mqtt_staged() {
	[ -f "$staging/usr/lib/libmosquitto.so.1" ] || return 1
	needed=$(readelf -d "$staging/usr/lib/libmosquitto.so.1") || return 1
	if [ "$mqtt_variant" = ssl ]; then
		printf '%s\n' "$needed" | grep -q 'Shared library: \[libssl[.]'
	else
		! printf '%s\n' "$needed" | grep -Eq 'Shared library: \[lib(ssl|crypto)[.]'
	fi
}

# Stages each library the variant needs that is not staged yet, in order.
prepare_dependencies() {
	staging=$(make -s -C "$sdk" val.STAGING_DIR 2>>"$log") && [ -d "$staging" ] ||
		fail 2 "cannot find the target staging directory of $sdk (see $log)"
	sdk_dependencies | while IFS='|' read -r dependency feed source ready selections; do
		if [ -f "$staging/$ready" ] &&
			{ [ "$source" != mosquitto ] || mqtt_staged; }; then
			echo "$dependency: ready"
			continue
		fi
		# Feed packages appear under package/feeds once installed from their feed.
		if [ "$tree" = sdk ] || [ "$feed" != base ]; then
			[ -d "$sdk/package/feeds/$feed/$source" ] ||
				(cd "$sdk" && ./scripts/feeds install -p "$feed" "$dependency") >>"$log" 2>&1 ||
				fail 3 "could not install $dependency from the $feed feed (see $log)"
		fi
		echo "$dependency: building"
		# shellcheck disable=SC2046,SC2086 # the options and selections are words without spaces.
		sdk_make -C "$sdk" "package/$source/clean" $(sdk_build_options) $selections &&
			sdk_make -C "$sdk" "package/$source/compile" $(sdk_build_options) $selections ||
			fail 3 "could not build $dependency (see $log)"
		[ -f "$staging/$ready" ] &&
			{ [ "$source" != mosquitto ] || mqtt_staged; } ||
			fail 3 "$dependency built, but its staged files are missing or the wrong variant"
	done
}
