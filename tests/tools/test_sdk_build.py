#!/usr/bin/env python3
"""sdk-build.sh against fake OpenWrt SDKs and source trees, and the package recipes."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[2]
# Library build order for an MQTT variant on musl, independent of the shell table.
BASE_ORDER = ['toolchain', 'lua', 'libjson-c', 'libubox', 'uci', 'ubus', 'libnl-tiny', 'zlib',
              'argp-standalone', 'musl-fts', 'elfutils', 'libbpf']
FEED_SOURCE = {'libc': 'toolchain', 'liblua': 'lua', 'libuci': 'uci', 'libubus': 'ubus', 'libelf': 'elfutils',
               'libcares': 'c-ares', 'libopenssl': 'openssl',
               'libmosquitto-ssl': 'mosquitto', 'libmosquitto-nossl': 'mosquitto'}
FAKE_TOOL = r'''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
kind = Path(sys.argv[0]).name
tree = Path(os.environ['TEST_TREE'])
stage = tree / 'staging_dir/target-test_musl'
if kind == 'openssl':
    if 'ecparam' in args:
        Path(args[args.index('-out') + 1]).write_text('key')
    else:
        print('public')
    sys.exit(0)
if kind == 'readelf':
    if Path(args[-1]).read_text() == 'ssl':
        print('Shared library: [libssl.so.3]')
        print('Shared library: [libcrypto.so.3]')
    print('Shared library: [libcares.so.2]')
    sys.exit(0)
with (tree / 'calls').open('a') as output:
    output.write(json.dumps([kind, *args]) + '\n')
fail = os.environ.get('TEST_FAIL', '')
if kind == 'feeds':
    if fail == 'feeds ' + args[0]:
        sys.exit(1)
    if args[0] == 'update':
        (tree / 'feeds' / (args[1] + '.index')).touch()
        if args[1] == 'luci':
            (tree / 'feeds/luci').mkdir(exist_ok=True)
            (tree / 'feeds/luci/luci.mk').touch()
    else:
        source = json.loads(os.environ['TEST_FEED_SOURCE']).get(args[-1], args[-1])
        (tree / 'package/feeds' / args[-2] / source).mkdir(parents=True, exist_ok=True)
    sys.exit(0)
if 'defconfig' in args:
    (tree / '.config').write_text('CONFIG_USE_MUSL=y\n')
    sys.exit(0)
if 'val.STAGING_DIR' in args:
    print(stage)
    sys.exit(0)
targets = [value for value in args if '/' in value and '=' not in value and value != str(tree)]
print('fake-make stdout', *targets)
print('fake-make stderr', *targets, file=sys.stderr)
if fail and any(fail in target for target in targets):
    sys.exit(1)
if 'toolchain/install' in targets:
    stamp = tree / 'staging_dir/toolchain-test_gcc_musl/stamp/.gcc_final_installed'
    stamp.parent.mkdir(parents=True, exist_ok=True)
    stamp.touch()
    stage.mkdir(parents=True, exist_ok=True)
    openssl = tree / 'staging_dir/host/bin/openssl'
    openssl.parent.mkdir(parents=True, exist_ok=True)
    openssl.write_text(Path(sys.argv[0]).read_text())
    openssl.chmod(0o755)
if 'package/system/apk/host/compile' in targets:
    apk = tree / 'staging_dir/host/bin/apk'
    apk.parent.mkdir(parents=True, exist_ok=True)
    apk.touch()
    apk.chmod(0o755)
for target in targets:
    if not target.endswith('/compile') or '/host/' in target:
        continue
    source = target.split('/')[-2]
    variant = next((value.split('=', 1)[1] for value in args if value.startswith('BUILD_VARIANT=')), None)
    if source in ('cake-adapt', 'luci-app-cake-adapt'):
        package = f'{source}-{variant}' if source == 'cake-adapt' and variant != 'base' else source
        (tree / f'bin/packages/{package}-1.0.2-r1.apk').write_text(package)
        continue
    if os.environ.get('TEST_BAD_STAGE') == source:
        continue
    stamp = source
    if source == 'mosquitto':
        stamp = 'mosquitto.' + variant
        library = stage / 'usr/lib/libmosquitto.so.1'
        library.parent.mkdir(parents=True, exist_ok=True)
        library.write_text(variant)
    ready = stage / ('pkginfo/libc.provides' if source == 'toolchain' else f'stamp/.{stamp}_installed')
    ready.parent.mkdir(parents=True, exist_ok=True)
    ready.touch()
'''


class SDKBuildTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='cake-sdk-test-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.repo = self.root / 'repo with spaces'
        (self.repo / 'tools').mkdir(parents=True)
        (self.repo / 'luci-app-cake-adapt').mkdir()
        for name in ('sdk-build.sh', 'sdk-resolve.sh', 'sdk-dependencies.sh'):
            shutil.copyfile(SOURCE / 'tools' / name, self.repo / 'tools' / name)
        self.commands = self.root / 'commands'
        self.tool(self.commands / 'make')
        self.tool(self.commands / 'readelf')
        self.env = {**os.environ, 'PATH': f'{self.commands}:{os.environ["PATH"]}', 'JOBS': '3',
                    'TEST_FEED_SOURCE': json.dumps(FEED_SOURCE)}
        # The tests choose the output mode themselves.
        self.env.pop('VERBOSE', None)
        self.make_tree(self.root / 'openwrt-sdk-test')

    def make_tree(self, tree, source=False, config='CONFIG_USE_MUSL=y\n'):
        """A fresh SDK, or with source=True a fresh source tree; config=None leaves no .config."""
        self.tree = tree
        self.stage = tree / 'staging_dir/target-test_musl'
        for path in ('rules.mk', 'include/bpf.mk', 'calls'):
            self.write(tree / path)
        if source:
            self.write(tree / 'toolchain/Makefile')
        else:
            # An SDK ships its toolchain, host tools and target staging directory.
            self.stage.mkdir(parents=True)
            self.tool(tree / 'staging_dir/host/bin/openssl')
        if config is not None:
            self.write(tree / '.config', config + 'CONFIG_TARGET_ARCH_PACKAGES="test"\n')
        self.write(tree / 'feeds.conf.default', ''.join(
            f'src-git {feed} https://example.invalid/{feed}.git\n' for feed in ('base', 'packages', 'luci')))
        (tree / 'feeds').mkdir()
        (tree / 'package').mkdir()
        (tree / 'bin/packages').mkdir(parents=True)
        self.tool(tree / 'scripts/feeds')
        self.env['TEST_TREE'] = str(tree)

    def write(self, path, content=''):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content)

    def tool(self, path):
        self.write(path, FAKE_TOOL)
        path.chmod(0o755)

    def run_build(self, expected=0, prepare=False, variants=('mqtt',), arguments=None):
        """Builds or prepares the variants; () builds the default, all three."""
        args = ['sh', str(self.repo / 'tools/sdk-build.sh')]
        if prepare:
            args.append('--prepare-only')
        args.extend(f'variant={variant}' for variant in variants)
        args.extend(arguments if arguments is not None else [str(self.tree)])
        (self.tree / 'calls').write_text('')
        result = subprocess.run(args, env=self.env, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, expected, result.stdout)
        self.output = result.stdout
        calls = [json.loads(line) for line in (self.tree / 'calls').read_text().splitlines()]
        for call in calls:
            if call[0] == 'make' and 'val.STAGING_DIR' not in call and 'defconfig' not in call:
                self.assertIn('-j3', call)
                if 'toolchain/install' in call:
                    self.assertNotIn('NO_DEPS=1', call)
                else:
                    self.assertIn('NO_DEPS=1', call)
        return calls

    def compiled(self, calls):
        """The sources compiled, in order."""
        return [value.split('/')[-2] for call in calls if call[0] == 'make'
                for value in call if value.startswith('package/') and value.endswith('/compile')]

    def feeds(self, calls):
        return [call[1:] for call in calls if call[0] == 'feeds']

    def test_fresh_sdk_links_fetches_stages_and_builds(self):
        calls = self.run_build(variants=('mqtt',))
        self.assertEqual(os.readlink(self.tree / 'package/cake-adapt'), str(self.repo))
        self.assertEqual(os.readlink(self.tree / 'package/luci-app-cake-adapt'), str(self.repo / 'luci-app-cake-adapt'))
        self.assertEqual([f for f in self.feeds(calls) if f[0] == 'update'],
                         [['update', 'base'], ['update', 'packages'], ['update', 'luci']])
        self.assertEqual(self.compiled(calls),
                         [*BASE_ORDER, 'c-ares', 'mosquitto', 'cake-adapt', 'luci-app-cake-adapt'])
        self.assertIn(['install', '-p', 'base', 'libuci'], self.feeds(calls))
        self.assertIn(['install', '-p', 'packages', 'libmosquitto-nossl'], self.feeds(calls))
        self.assertFalse(any('toolchain/install' in call for call in calls))
        self.assertTrue(all('CONFIG_USE_LLVM_BUILD=y' in call for call in calls
                            if call[0] == 'make' and 'val.STAGING_DIR' not in call and 'defconfig' not in call))
        self.assertTrue((self.repo / 'bin/cake-adapt-mqtt-1.0.2-r1-test.apk').is_file())
        self.assertTrue((self.repo / 'bin/luci-app-cake-adapt-1.0.2-r1.apk').is_file())

    def test_sdk_without_config_gets_one_from_defconfig_once(self):
        (self.tree / '.config').unlink()
        calls = self.run_build(variants=('base',), prepare=True)
        self.assertEqual(sum('defconfig' in call for call in calls), 1)
        self.assertLess(next(i for i, c in enumerate(calls) if 'defconfig' in c),
                        next(i for i, c in enumerate(calls) if 'package/lua/compile' in c))
        calls = self.run_build(variants=('base',), prepare=True)
        self.assertFalse(any('defconfig' in call for call in calls))

    def test_missing_signing_key_is_made_once_and_kept(self):
        self.run_build(variants=('base',), prepare=True)
        self.assertEqual((self.tree / 'private-key.pem').read_text(), 'key')
        self.assertEqual((self.tree / 'public-key.pem').read_text(), 'public\n')
        (self.tree / 'private-key.pem').write_text('mine')
        self.run_build(variants=('base',), prepare=True)
        self.assertEqual((self.tree / 'private-key.pem').read_text(), 'mine')

    def test_staged_libraries_and_fetched_feeds_are_not_redone(self):
        self.run_build(variants=('mqtt',))
        calls = self.run_build(variants=('mqtt',))
        self.assertEqual(self.feeds(calls), [])
        self.assertEqual(self.compiled(calls), ['cake-adapt', 'luci-app-cake-adapt'])
        self.assertIn('libuci: ready', self.output)

    def test_default_builds_every_variant_in_order_and_luci_once(self):
        calls = self.run_build(variants=())
        apps = [call for call in calls if 'package/cake-adapt/compile' in call]
        self.assertEqual([next(v for v in call if v.startswith('BUILD_VARIANT=')) for call in apps],
                         ['BUILD_VARIANT=base', 'BUILD_VARIANT=mqtt', 'BUILD_VARIANT=mqtt-ssl'])
        self.assertEqual(self.compiled(calls).count('luci-app-cake-adapt'), 1)
        # The two MQTT variants share libmosquitto's soname, so each restages its own.
        self.assertEqual(self.compiled(self.run_build(variants=('all',))), [
            'cake-adapt', 'mosquitto', 'cake-adapt', 'mosquitto', 'cake-adapt', 'luci-app-cake-adapt'])

    def test_base_variant_needs_no_mqtt_library(self):
        calls = self.run_build(variants=('base',))
        self.assertEqual(self.compiled(calls), [*BASE_ORDER, 'cake-adapt', 'luci-app-cake-adapt'])

    def test_ssl_stages_openssl_first_and_switching_variant_restages_mosquitto(self):
        calls = self.run_build(variants=('mqtt-ssl',))
        order = self.compiled(calls)
        self.assertLess(order.index('openssl'), order.index('mosquitto'))
        # Both stamps now exist, but the staged library is the SSL one.
        self.run_build(variants=('mqtt',))
        calls = self.run_build(variants=('mqtt-ssl',))
        self.assertEqual(self.compiled(calls), ['mosquitto', 'cake-adapt', 'luci-app-cake-adapt'])

    def test_glibc_needs_neither_argp_nor_fts(self):
        (self.tree / '.config').write_text('CONFIG_USE_GLIBC=y\n')
        calls = self.run_build(variants=('base',), prepare=True)
        self.assertNotIn('argp-standalone', self.compiled(calls))
        self.assertNotIn('musl-fts', self.compiled(calls))

    def test_configured_bpf_compiler_is_kept(self):
        (self.tree / '.config').write_text('CONFIG_USE_MUSL=y\nCONFIG_USE_LLVM_HOST=y\n')
        calls = self.run_build(variants=('base',), prepare=True)
        self.assertFalse(any('CONFIG_USE_LLVM_BUILD=y' in call for call in calls))

    def test_fresh_source_tree_builds_toolchain_once_and_uses_its_own_base_packages(self):
        self.make_tree(self.root / 'openwrt', source=True)
        calls = self.run_build(variants=('mqtt',))
        self.assertEqual([f for f in self.feeds(calls) if f[0] == 'update'],
                         [['update', 'packages'], ['update', 'luci']])
        self.assertEqual([f for f in self.feeds(calls) if f[0] == 'install'],
                         [['install', '-p', 'packages', 'libcares'], ['install', '-p', 'packages', 'libmosquitto-nossl']])
        hosts = [value for call in calls for value in call if value.endswith('/host/compile')]
        self.assertEqual(hosts, ['package/utils/lua/host/compile', 'package/system/apk/host/compile'])
        toolchain = [call for call in calls if 'toolchain/install' in call]
        self.assertEqual(len(toolchain), 1)
        self.assertIn('tools/install', toolchain[0])
        self.assertLess(calls.index(toolchain[0]), next(i for i, call in enumerate(calls) if 'package/lua/compile' in call))
        self.assertTrue((self.tree / 'private-key.pem').is_file())
        calls = self.run_build(variants=('mqtt',))
        self.assertFalse(any('toolchain/install' in call for call in calls))
        self.assertFalse(any(value.endswith('/host/compile') for call in calls for value in call))

    def test_source_tree_without_config_stops_before_make(self):
        self.make_tree(self.root / 'openwrt', source=True, config=None)
        calls = self.run_build(expected=2)
        self.assertFalse(any(call[0] == 'make' for call in calls))
        self.assertIn('choose its target first', self.output)

    def test_foreign_links(self):
        other = self.root / 'other'
        other.mkdir()
        (self.tree / 'package/luci-app-cake-adapt').symlink_to(other)
        calls = self.run_build(variants=('base',))
        self.assertNotIn('luci-app-cake-adapt', self.compiled(calls))
        (self.tree / 'package/cake-adapt').unlink()
        (self.tree / 'package/cake-adapt').symlink_to(other)
        self.run_build(expected=2)
        self.assertIn('does not point to this repository', self.output)

    def test_tree_without_luci_feed_builds_the_daemon_and_skips_luci(self):
        # A feeds.conf replaces feeds.conf.default; this one has no luci feed.
        self.write(self.tree / 'feeds.conf', 'src-git base https://example.invalid/base.git\n'
                   'src-link packages /elsewhere/packages\n')
        calls = self.run_build(variants=('base',))
        self.assertEqual([f for f in self.feeds(calls) if f[0] == 'update'],
                         [['update', 'base'], ['update', 'packages']])
        self.assertEqual(self.compiled(calls), [*BASE_ORDER, 'cake-adapt'])
        self.assertIn('luci-app-cake-adapt is not built', self.output)
        self.assertTrue((self.repo / 'bin/cake-adapt-1.0.2-r1-test.apk').is_file())
        self.assertFalse((self.repo / 'bin/luci-app-cake-adapt-1.0.2-r1.apk').exists())

    def test_failures_stop_before_the_app(self):
        for fail, status in (('feeds update', 2), ('package/libbpf/compile', 3), ('feeds install', 3)):
            with self.subTest(fail=fail):
                self.setUp()
                self.env['TEST_FAIL'] = fail
                calls = self.run_build(expected=status)
                self.assertNotIn('cake-adapt', self.compiled(calls))
                self.assertFalse((self.repo / 'bin').exists())

    def test_build_that_stages_nothing_stops_preparation(self):
        self.env['TEST_BAD_STAGE'] = 'zlib'
        calls = self.run_build(expected=3)
        self.assertEqual(self.compiled(calls)[-1], 'zlib')
        self.assertIn('zlib built, but its staged files are missing', self.output)

    def test_failed_variant_stops_the_later_ones(self):
        self.env['TEST_FAIL'] = 'package/cake-adapt/compile'
        calls = self.run_build(expected=1, variants=())
        self.assertEqual(sum('package/cake-adapt/compile' in call for call in calls), 1)
        self.assertIn('Last 30 lines', self.output)

    def test_quiet_default_keeps_make_output_in_the_log(self):
        self.run_build(variants=('base',))
        self.assertNotIn('fake-make', self.output)
        self.assertIn('fake-make stderr', (self.repo / 'build/sdk-test-base.log').read_text())
        self.env['VERBOSE'] = '1'
        self.run_build(variants=('base',))
        self.assertIn('fake-make stdout', self.output)

    def test_invalid_arguments_run_nothing(self):
        for arguments in ([], ['a', 'b'], ['--bogus', str(self.tree)], ['variant=other', str(self.tree)]):
            with self.subTest(arguments=arguments):
                calls = self.run_build(expected=1, variants=(), arguments=arguments)
                self.assertEqual(calls, [])
        calls = self.run_build(expected=1, variants=('all', 'base'))
        self.assertEqual(calls, [])

    def test_native_make_rebuilds_when_mqtt_capability_changes(self):
        native = self.root / 'native'
        self.write(native / 'logging/log.c', '''#if MQTT_SUPPORTED
int mqtt_enabled_build;
#endif
#if MQTT_TLS_SUPPORTED
int tls_enabled;
#else
int tls_disabled;
#endif
''')
        shutil.copyfile(SOURCE / 'src/Makefile', native / 'Makefile')
        object_dir = native / 'build'
        obj = object_dir / 'logging/log.o'
        command = ['make', '--no-print-directory', '-C', str(native), str(obj),
                   f'OBJECT_DIR={object_dir}', 'NETLINK_CFLAGS=', 'LIBBPF_CFLAGS=']
        for mqtt, tls in (('1', '0'), ('1', '1'), ('0', '0'), ('1', '0')):
            result = subprocess.run([*command, f'MQTT_SUPPORTED={mqtt}', f'MQTT_TLS_SUPPORTED={tls}'],
                                    text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            symbols = subprocess.check_output(['nm', str(obj)], text=True)
            self.assertEqual('mqtt_enabled_build' in symbols, mqtt == '1')
            self.assertEqual('tls_enabled' in symbols, tls == '1')
            self.assertEqual('tls_disabled' in symbols, tls == '0')
        unchanged = obj.stat().st_mtime_ns
        subprocess.run([*command, 'MQTT_SUPPORTED=1', 'MQTT_TLS_SUPPORTED=0'], check=True, capture_output=True)
        self.assertEqual(obj.stat().st_mtime_ns, unchanged)

    def test_native_make_links_libmosquitto_only_with_mqtt(self):
        native = SOURCE / 'src'
        dry = ['make', '--no-print-directory', '-n', '-B', '-C', str(native), 'cake-adapt',
               f'OBJECT_DIR={self.root / "native-build"}', 'NETLINK_CFLAGS=', 'LIBBPF_CFLAGS=']
        for mqtt, tls, source in (('0', '0', 'mqtt_none.c'), ('1', '0', 'mqtt.c'), ('1', '1', 'mqtt.c')):
            with self.subTest(mqtt=mqtt, tls=tls):
                result = subprocess.run([*dry, f'MQTT_SUPPORTED={mqtt}', f'MQTT_TLS_SUPPORTED={tls}'],
                                        text=True, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                compiled = [line for line in result.stdout.splitlines() if ' -c -o ' in line and '/logging/mqtt' in line]
                self.assertEqual(len(compiled), 1)
                self.assertTrue(compiled[0].endswith('logging/' + source))
                self.assertIn(f'-DMQTT_SUPPORTED={mqtt} -DMQTT_TLS_SUPPORTED={tls}', compiled[0])
                link = [line for line in result.stdout.splitlines() if ' -o cake-adapt ' in line]
                self.assertEqual(len(link), 1)
                self.assertEqual('-lmosquitto' in link[0], mqtt == '1')
        for mqtt, tls in (('0', '1'), ('2', '0'), ('1', ''), ('yes', 'no')):
            with self.subTest(mqtt=mqtt, tls=tls):
                result = subprocess.run([*dry, f'MQTT_SUPPORTED={mqtt}', f'MQTT_TLS_SUPPORTED={tls}'],
                                        text=True, capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('must be 0/0, 1/0 or 1/1', result.stderr)

    def test_luci_package_reads_capabilities_at_run_time(self):
        recipe = (SOURCE / 'luci-app-cake-adapt/Makefile').read_text()
        self.assertNotIn('ssl', recipe)
        self.assertNotIn('Prepare', recipe)
        self.assertIn('+cake-adapt', recipe)
        acl = json.loads((SOURCE / 'luci-app-cake-adapt/root/usr/share/rpcd/acl.d/luci-app-cake-adapt.json').read_text())
        read = acl['luci-app-cake-adapt']['read']
        # Readers may read the features file and run only "cake-adapt -D", for the
        # defaults, and "cake-adapt -v", for the version on the status page.
        self.assertEqual(read['file'], {'/usr/share/cake-adapt/features': ['read'],
                                        '/usr/sbin/cake-adapt -D': ['exec'],
                                        '/usr/sbin/cake-adapt -v': ['exec']})
        self.assertEqual(sorted(read['ubus']['file']), ['exec', 'read'])


    def test_package_variants_declare_their_dependencies_and_capabilities(self):
        self.write(self.tree / 'rules.mk', 'INCLUDE_DIR:=$(TOPDIR)/include\n')
        # Each BuildPackage records what its Package/<name> sets, as package-defaults.mk resets it first.
        self.write(self.tree / 'include/package.mk', '''define BuildPackage
$(eval VARIANT:=)$(eval PROVIDES:=)$(eval DEFAULT_VARIANT:=)$(eval $(Package/$(1)))
INFO += $(1)|$(VARIANT)|$(DEFAULT_VARIANT)|$(strip $(PROVIDES))|$(strip $(DEPENDS));
endef
.PHONY: print
print:
\t@printf '%s\\n' '$(INFO)' | tr ';' '\\n' | sed 's/^ *//'
\t@printf 'build=%s/%s features=%s\\n' '$(MQTT_SUPPORTED)' '$(MQTT_TLS_SUPPORTED)' '$(strip $(FEATURES))'
''')
        common = '+libuci +libubox +libubus +libnl-tiny +libbpf +zlib'
        expected = [f'cake-adapt|base|1||{common}',
                    f'cake-adapt-mqtt|mqtt||cake-adapt|{common} +libmosquitto-nossl',
                    f'cake-adapt-mqtt-ssl|mqtt-ssl||cake-adapt|{common} +libmosquitto-ssl +ca-bundle']
        for variant, build, features in (('base', '0/0', ''), ('mqtt', '1/0', 'mqtt'), ('mqtt-ssl', '1/1', 'mqtt tls')):
            with self.subTest(variant=variant):
                result = subprocess.run(['make', '--no-print-directory', '-f', str(SOURCE / 'Makefile'),
                                         f'TOPDIR={self.tree}', 'print', f'BUILD_VARIANT={variant}'],
                                        cwd=SOURCE, text=True, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                lines = [line for line in result.stdout.splitlines() if line]
                self.assertEqual(lines[:3], expected)
                self.assertEqual(lines[3], f'build={build} features={features}')



if __name__ == '__main__':
    unittest.main()
