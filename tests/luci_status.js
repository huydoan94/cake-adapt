'use strict';
/* Unit checks of the Status view's pure helpers; stock node only. */
const assert = require('assert');
const fs = require('fs');
const src = fs.readFileSync(process.argv[2], 'utf8');
const L = { hasViewPermission: () => true };
const fmt = (v) => String(v);
String.prototype.format = function(...a) {
	if (/%[sd]/.test(this))
		return this.replace(/%[sd]/g, () => String(a.shift()));
	return this.replace('%1000.2mbit/s', (a[0] / 1e6).toFixed(2) + ' Mbit/s').replace('%.1f', a[0].toFixed(1));
};
/* fs.exec answers with the next reply; ui keeps the notifications. */
const execs = [], notes = [];
let execReply = Promise.resolve({ code: 0 });
const fs_ = { exec: (cmd, args) => { execs.push([ cmd, ...args ]); return execReply; } };
const ui = { addNotification: (title, node) => notes.push(node) };
/* The view passes text only inside arrays (see the scan below): text is the joined strings. */
const E = (tag, attrs, children) => {
	const given = Array.isArray(attrs) || typeof attrs == 'string' ? attrs : children;

	assert.notStrictEqual(typeof given, 'string', `E('${tag}') child given as a plain string`);
	return { tag, text: Array.isArray(given) ? given.join('') : given };
};
const v = new Function('view', 'rpc', 'L', '_', 'E', 'fs', 'ui', src)(
	{ extend: (o) => o }, { declare: () => () => {} }, L, fmt, E, fs_, ui);

const down = { available: true, shaper_bps: 90e6, delay_us: -500, load_e6: 500000, bufferbloat: false };
assert.strictEqual(v.cell(down, 'shaper_bps', (x) => v.rate(x)), '90.00 Mbit/s');
assert.strictEqual(v.cell(down, 'delay_us', (x) => v.delay(x)), '-0.5 ms');
assert.strictEqual(v.cell(down, 'tcp_queue_us', (x) => v.delay(x)), '–');
assert.strictEqual(v.cell({ available: false }, 'shaper_bps', (x) => v.rate(x)), '–');
assert.strictEqual(v.cell(undefined, 'load_e6', fmt), '–');
assert.strictEqual(v.sample(down, 'delay_us'), 0);
assert.strictEqual(v.sample({ available: false }, 'shaper_bps'), 0);
assert.strictEqual(v.sample(down, 'shaper_bps'), 90e6);
const s = [];
for (let i = 0; i < 5; i++)
	v.push(s, i, 3);
assert.deepStrictEqual(s, [ 2, 3, 4 ]);
assert.ok(v.scale(0) >= 1 && Number.isFinite(v.scale(0)));
assert.ok(v.scale(90e6) >= 90e6);
/* A tenth of headroom, then 1, 2, 4, 8 or 10 times a power of ten: round quarter lines. */
assert.strictEqual(v.scale(30e6), 40e6, 'a 30 Mbit/s base sits on the 30 line, not the top edge');
assert.strictEqual(v.scale(6e6), 8e6);
assert.strictEqual(v.scale(30000), 40000, 'a 30 ms threshold');
assert.strictEqual(v.scale(52.7e6), 80e6);
assert.strictEqual(v.scale(9e6), 10e6);
assert.strictEqual(v.scale(9.5e6), 20e6, 'the headroom pushes past 10');
for (const peak of [ 1, 7, 123, 4.5e5, 1e9 ])
	assert.ok(v.scale(peak) >= peak * 1.1 && v.scale(peak) <= peak * 1.1 * 2.5, String(peak));
assert.ok(!/NaN/.test(v.points([ 0, 0 ], v.scale(0), 100, 298, 5)));
/* Newest at the right edge, a short series starts part-way across, no baseline closing. */
assert.strictEqual(v.points([ 1 ], 2, 100, 100, 5), '100,50');
assert.strictEqual(v.points([ 0, 1, 2 ], 2, 100, 100, 5), '90,100 95,50 100,0');
assert.strictEqual(v.points([], 2, 100, 100, 5), '');

/* Charts are the page's own SVG, styled by class from the theme's text colour: no inline styles, nothing borrowed. */
global.document = {
	createElementNS: (ns, tag) => ({
		ns, tag, attrs: {}, text: null, children: [],
		setAttribute(k, x) { this.attrs[k] = x; },
		appendChild(node) {
			if (node.data !== undefined)
				this.text = node.data;
			else
				this.children.push(node);
		},
		replaceChildren(...nodes) { this.children = nodes; }
	}),
	createTextNode: (data) => ({ data })
};
const chart = v.newChart();
assert.strictEqual(chart.node.tag, 'div');
assert.deepStrictEqual(chart.svg.children, [ chart.grid, ...chart.series ], 'the series are drawn over the grid');
assert.deepStrictEqual(chart.series.map((line) => line.attrs.class), [ 'series series-0', 'series series-1' ]);
const drawn = () => chart.grid.children;
const texts = () => drawn().filter((el) => el.tag == 'text').map((el) => el.text);
const lines = (cls) => drawn().filter((el) => el.tag == 'line' && el.attrs.class == cls);

/* Hidden (in another tab): no width, nothing drawn until a poll finds it shown. */
chart.svg.clientWidth = 0;
v.updateChart(chart, [ [ 0, 1e6 ], [ 0, 0 ] ], (x) => v.rate(x));
assert.strictEqual(chart.series[0].attrs.points, '');
assert.strictEqual(drawn().length, 0);

chart.svg.clientWidth = 300;
v.updateChart(chart, [ [ 0, 1e6 ], [ 0, 0 ] ], (x) => v.rate(x));
/* Two samples of a 10-minute window (300 at 2 s) at width 300: x = 300 - 300/299 and 300, height 300. */
{
	const scale = v.scale(1e6);
	assert.strictEqual(chart.series[0].attrs.points, `${300 - 300 / 299},300 300,${300 - Math.floor(1e6 * 300 / scale)}`);
	assert.ok(chart.series[1].attrs.points.endsWith(' 300,300'));
	/* Quarter lines labelled with their values, then a line each minute labelled with its age. */
	assert.deepStrictEqual(texts(), [ v.rate(scale / 4), v.rate(scale / 2), v.rate(scale * 3 / 4),
		'1m', '2m', '3m', '4m', '5m', '6m', '7m', '8m', '9m', '10m' ]);
	const grid = lines('grid');
	assert.strictEqual(grid.length, 13);
	assert.strictEqual(grid[0].attrs.y1, 300 - Math.floor(scale / 4 * 300 / scale));
	assert.strictEqual(grid[3].attrs.x1, 300 - 30 * 300 / 299, '1m is 30 samples from the right');
	assert.strictEqual(grid[12].attrs.x1, 0, '10m is the left edge');
}
/* Marks: dashed lines labelled at the right; the scale reaches the fitted ones; one above the scale is not drawn. */
{
	const marks = [ { label: 'min', value: 5e6, fit: true }, { label: 'base', value: 20e6, fit: true }, { label: 'max', value: 900e6, fit: false } ];
	v.updateChart(chart, [ [ 1e6 ], [ 1e5 ] ], (x) => v.rate(x), marks);
	const scale = v.scale(20e6);
	assert.strictEqual(texts().length, 15, 'drawn again, not added to: 3 quarters, 10 minutes, 2 marks');
	assert.deepStrictEqual(texts().slice(13), [ 'min 5.00 Mbit/s', 'base 20.00 Mbit/s' ]);
	assert.strictEqual(lines('mark')[1].attrs.y1, 300 - Math.floor(20e6 * 300 / scale));
	assert.strictEqual(drawn().find((el) => el.text == 'base 20.00 Mbit/s').attrs['text-anchor'], 'end');
	/* Traffic above max brings it in. */
	v.updateChart(chart, [ [ 950e6 ], [ 0 ] ], (x) => v.rate(x), marks);
	assert.ok(texts().includes('max 900.00 Mbit/s'));
	/* A label too near the top goes below its line. */
	v.updateChart(chart, [ [ 9e6 ], [ 0 ] ], (x) => v.rate(x), [ { label: 'top', value: 9.9e6, fit: false } ]);
	const top = drawn().find((el) => el.text == 'top 9.90 Mbit/s');
	assert.ok(top.attrs.y > lines('mark')[0].attrs.y1 && top.attrs.y >= 14, 'below the line, inside the chart');
	assert.ok(!/NaN/.test(chart.series[0].attrs.points));
}
/* Nothing in a chart carries an inline style a theme could target; every element is SVG. */
for (const el of [ chart.svg, chart.grid, ...chart.series, ...drawn() ]) {
	assert.ok(!('style' in el.attrs), `${el.tag} has no inline style`);
	assert.strictEqual(el.ns, 'http://www.w3.org/2000/svg');
}

/* The bufferbloat flag is a value, not a dash. */
assert.strictEqual(v.cell({ available: true, bufferbloat: false }, 'bufferbloat', (x) => x ? 'Yes' : 'No'), 'No');
assert.strictEqual(v.cell({ available: true, bufferbloat: true }, 'bufferbloat', (x) => x ? 'Yes' : 'No'), 'Yes');
assert.strictEqual(v.cell({ available: false, bufferbloat: true }, 'bufferbloat', (x) => x ? 'Yes' : 'No'), '–');

/* The reference values: saved, else the daemon's default (cake-adapt -D), in bit/s and microseconds. */
assert.deepStrictEqual(v.parseDefaults('a=1\nmin_dl_shaper_rate_kbps=5000\n\nbad\n'), { a: '1', min_dl_shaper_rate_kbps: '5000' });
assert.deepStrictEqual(v.parseDefaults(undefined), {});
{
	const settings = { min_dl_shaper_rate_kbps: '12000', base_dl_shaper_rate_kbps: '20000', max_dl_shaper_rate_kbps: '50000',
		min_ul_shaper_rate_kbps: '', dl_owd_delta_delay_thr_ms: '30.0', ul_owd_delta_delay_thr_ms: '30' };
	const setting = (name) => settings[name];
	assert.deepStrictEqual(v.rateMarks(setting, 'dl'), [
		{ label: 'min', value: 12e6, fit: true }, { label: 'base', value: 20e6, fit: true }, { label: 'max', value: 50e6, fit: false } ]);
	assert.deepStrictEqual(v.rateMarks(setting, 'ul'), [], 'empty or missing values draw nothing');
	assert.deepStrictEqual(v.delayMarks(setting), [ { label: 'threshold', value: 30000, fit: true } ], 'one line when both are equal');
	settings.ul_owd_delta_delay_thr_ms = '12.5';
	assert.deepStrictEqual(v.delayMarks(setting).map((m) => [ m.label, m.value ]),
		[ [ 'download threshold', 30000 ], [ 'upload threshold', 12500 ] ]);
	settings.ul_owd_delta_delay_thr_ms = 'x';
	assert.deepStrictEqual(v.delayMarks(setting).map((m) => m.label), [ 'download threshold' ]);
}
/* Uptime, coarsely; a zero or missing start (no wall clock) or a start ahead of now shows none. */
assert.strictEqual(v.uptime(1000, 1000 + 59), '0m');
assert.strictEqual(v.uptime(1000, 1000 + 12 * 60 + 30), '12m');
assert.strictEqual(v.uptime(1000, 1000 + 4 * 3600 + 7 * 60), '4h 7m');
assert.strictEqual(v.uptime(1000, 1000 + (2 * 24 + 13) * 3600 + 59 * 60), '2d 13h');
for (const started of [ 0, -5, undefined, NaN ])
	assert.strictEqual(v.uptime(started, 2e9), null, String(started));
assert.strictEqual(v.uptime(2000, 1000), null, 'clock behind the start');
/* The router's clock replaces the browser's: a browser 90 s behind still shows the uptime. */
assert.strictEqual(v.clockOffset(1000 + 90, 1000), 90);
assert.strictEqual(v.uptime(1000, 950 + v.clockOffset(1000 + 120, 950)), '2m', 'browser behind the router');
for (const routerNow of [ 0, NaN, undefined, null ])
	assert.strictEqual(v.clockOffset(routerNow, 1000), 0, String(routerNow));

/* Reflectors pinged at a time, of those listed. */
assert.strictEqual(v.reflectorText(6, 6), '6 reflectors');
assert.strictEqual(v.reflectorText(5, 6), '5 reflectors', 'no more pinged than listed');
assert.strictEqual(v.reflectorText(29, 6), '6 of 29 reflectors');
assert.strictEqual(v.reflectorText(29, NaN), '29 reflectors');
assert.strictEqual(v.activityText('running'), 'Active');
assert.strictEqual(v.activityText('stall'), 'Stalled');
assert.strictEqual(v.activityText('new'), 'new');

/* Each instance's state comes from procd's record, not from the daemon's answers. */
const procd = (instances) => ({ 'cake-adapt': { instances } });
const inst = (reply) => v.instances(reply);
const running = { main: { running: true, pid: 4242 }, guest: { running: false } };
const status = { state: 'idle', started: 1700000000, version: '0.3.16', download: {}, upload: {} };
const state = (reply, name, enabled, st) => v.instanceState(inst(reply), name, enabled, st);

assert.strictEqual(v.instances(null), null);
assert.deepStrictEqual(v.instances({}), {}, 'procd lists no cake-adapt service');
assert.strictEqual(state(procd(running), 'main', true, status), 'running');
assert.strictEqual(state(procd(running), 'main', false, status), 'running', 'running although disabled since');
assert.strictEqual(state(procd(running), 'main', true, null), 'unanswered');
assert.strictEqual(state(procd(running), 'guest', true, null), 'stopped');
assert.strictEqual(state(procd(running), 'guest', false, null), 'disabled');
assert.strictEqual(state(procd(running), 'other', true, null), 'stopped');
assert.strictEqual(state({}, 'main', true, status), 'stopped', 'procd says no instance, whatever the daemon says');
assert.strictEqual(state(null, 'main', true, null), 'unknown');
assert.strictEqual(state(null, 'main', false, status), 'unknown');

/* The state as a theme pill: green, amber, accent, plain; every state has a short title and a class. */
assert.strictEqual(v.stateClass('running'), 'label success');
assert.strictEqual(v.stateClass('unanswered'), 'label warning');
assert.strictEqual(v.stateClass('stopped'), 'label important');
assert.strictEqual(v.stateClass('disabled'), 'label');
assert.strictEqual(v.stateClass('unknown'), 'label');
for (const st of [ 'running', 'unanswered', 'stopped', 'disabled', 'unknown' ])
	assert.ok(typeof v.stateTitle(st) == 'string' && v.stateTitle(st).length && v.stateTitle(st).length <= 10, st);

/* The summary after the pill. */
const config = { pinger: 'native', reflectors: 29, active: 6 };
const text = (st, s2, now) => v.instanceText(inst(procd(running)), 'main', st, s2, config, now);
assert.strictEqual(text('running', status, 1700000000 + (2 * 24 + 13) * 3600),
	'Idle · native · 6 of 29 reflectors · up 2d 13h', 'the version is shown once, by the title');
assert.strictEqual(text('running', { state: 'running', started: 0 }, 2e9), 'Active · native · 6 of 29 reflectors',
	'no uptime without a start time');

/* The build by the title: cake-adapt -v's line, then MQTT and SSL from the features file. */
assert.strictEqual(v.buildText('cake-adapt 1.0.8-r1\n', ''), 'cake-adapt 1.0.8-r1');
assert.strictEqual(v.buildText('cake-adapt 1.0.8-r1\n', 'mqtt\n'), 'cake-adapt 1.0.8-r1 · MQTT');
assert.strictEqual(v.buildText('cake-adapt 1.0.8-r1\n', 'mqtt\ntls\n'), 'cake-adapt 1.0.8-r1 · MQTT · SSL');
assert.strictEqual(v.buildText('', ''), '', 'nothing when the daemon cannot be asked');
assert.strictEqual(v.buildText(undefined, 'mqtt'), 'MQTT');
assert.ok(!/undefined|NaN|1970/.test(text('running', {}, 2e9)));
assert.ok(text('unanswered', null).startsWith('pid 4242;'));
assert.strictEqual(text('stopped', null), 'Not running.');
assert.ok(text('disabled', null).includes('disabled in the configuration'));
assert.ok(text('unknown', null).includes('procd'));

/* Buttons: Start only when it can start, Stop only when it runs; read-only offers none. */
const offered = (st, enabled, readonly) => v.actionsOffered(st, enabled, readonly || null);
assert.deepStrictEqual(offered('running', true), { start: false, stop: true, restart: true });
assert.deepStrictEqual(offered('unanswered', true), { start: false, stop: true, restart: true });
assert.deepStrictEqual(offered('running', false), { start: false, stop: true, restart: true }, 'a running instance disabled since can be stopped');
assert.deepStrictEqual(offered('stopped', true), { start: true, stop: false, restart: true });
assert.deepStrictEqual(offered('disabled', false), { start: false, stop: false, restart: false });
assert.deepStrictEqual(offered('unknown', true), { start: true, stop: true, restart: true });
assert.deepStrictEqual(offered('unknown', false), { start: false, stop: true, restart: false });
for (const st of [ 'running', 'unanswered', 'stopped', 'disabled', 'unknown' ])
	for (const enabled of [ true, false ])
		assert.deepStrictEqual(offered(st, enabled, true), { start: false, stop: false, restart: false }, `read-only ${st}`);

/* After a start or restart that exited 0, procd's record tells what did not happen. */
const up = (pid) => ({ running: true, pid });
assert.strictEqual(v.actionProblem('main', 'restart', up(1), up(2)), null, 'a new pid: restarted');
assert.ok(v.actionProblem('main', 'restart', up(1), up(1)).includes('keeps running its previous configuration'));
assert.ok(v.actionProblem('main', 'restart', up(1), up(1)).includes('logread -e cake-adapt'));
assert.ok(v.actionProblem('main', 'restart', up(1), undefined).includes('did not start'));
assert.ok(v.actionProblem('main', 'restart', up(1), { running: false }).includes('did not start'));
assert.strictEqual(v.actionProblem('main', 'restart', undefined, up(3)), null, 'restart of a stopped instance started it');
assert.strictEqual(v.actionProblem('main', 'restart', null, up(3)), null, 'procd was silent before');
assert.strictEqual(v.actionProblem('main', 'start', undefined, up(3)), null);
assert.ok(v.actionProblem('main', 'start', undefined, undefined).includes('Instance main did not start'));
assert.ok(v.actionProblem('main', 'start', undefined, { running: false }).includes('did not start'));
assert.strictEqual(v.actionProblem('main', 'stop', up(1), undefined), null);
assert.strictEqual(v.actionProblem('main', 'stop', up(1), up(1)), null, 'stop is judged by the state shown');

/* An action runs the init script for that instance only and reports a failure. */
const actions = v.handleAction('main', 'restart').then((done) => {
	assert.strictEqual(done, true, 'exit 0');
	assert.deepStrictEqual(execs.pop(), [ '/etc/init.d/cake-adapt', 'restart', 'main' ]);
	assert.strictEqual(notes.length, 0);
	execReply = Promise.resolve({ code: 1, stderr: 'refused\n' });
	return v.handleAction('guest', 'start');
}).then((done) => {
	assert.strictEqual(done, false, 'a failed exit');
	assert.deepStrictEqual(execs.pop(), [ '/etc/init.d/cake-adapt', 'start', 'guest' ]);
	assert.ok(notes.pop().text.includes('refused'));
	execReply = Promise.reject(new Error('Permission denied'));
	return v.handleAction('guest', 'stop');
}).then((done) => {
	assert.strictEqual(done, false, 'a refused exec');
	assert.ok(notes.pop().text.includes('Permission denied'));
});

/*
 * LuCI inserts a plain string child of E(), dom.content() or dom.append() as
 * HTML; only strings inside an array become text. Saved values, the daemon's
 * answers and command output reach the page, so every child here is an array,
 * an element made by E(), or a named node list.
 */
const calls = (text, name) => {
	const found = [];

	for (let at = text.indexOf(name + '('); at >= 0; at = text.indexOf(name + '(', at + 1)) {
		if (/[\w.]/.test(text[at - 1] ?? ''))
			continue;
		const args = [];
		let depth = 0, quote = null, start = at + name.length + 1, i = start;

		for (; i < text.length; i++) {
			const c = text[i];

			if (quote) {
				if (c == '\\')
					i++;
				else if (c == quote)
					quote = null;
			}
			else if (c == "'" || c == '"' || c == '`')
				quote = c;
			else if ('([{'.includes(c))
				depth++;
			else if (')]}'.includes(c) && depth > 0)
				depth--;
			else if (c == ')' || (c == ',' && depth == 0)) {
				args.push(text.slice(start, i).trim());
				start = i + 1;
				if (c == ')')
					break;
			}
		}
		found.push(args);
	}
	return found;
};
const nodeLists = [ 'svg', 'panes', 'Object.values(buttons)', 'entries.map((entry) => entry.node)' ];
/* A list mapped to elements made by E() is an array of nodes too. */
const safe = (arg) => arg.startsWith('[') || arg.startsWith('E(') || nodeLists.includes(arg) ||
	/\.map\(\(\w+\) => E\(/.test(arg);
const code = src.replace(/\/\*[\s\S]*?\*\//g, '').replace(/^\s*\/\/.*$/gm, '');
let scanned = 0;

for (const args of calls(code, 'E')) {
	const child = args[0].startsWith('[') ? args[1] : args[1]?.startsWith('{') ? args[2] : args[1];

	scanned++;
	if (child != null)
		assert.ok(safe(child), `E(${args.join(', ')}): child is not text-safe`);
}
for (const name of [ 'dom.content', 'dom.append' ])
	for (const args of calls(code, name)) {
		scanned++;
		assert.ok(safe(args[1]), `${name}(${args.join(', ')}): child is not text-safe`);
	}
assert.ok(scanned > 30, `the scan found the calls (${scanned})`);
assert.ok(!/innerHTML/.test(src), 'no innerHTML');
/* The scan itself catches a plain string, a variable and a formatted value. */
for (const bad of [ "E('p', problem)", "E('td', { 'class': 'td' }, c)", "dom.content(details, this.text(x))" ])
	assert.ok(calls(bad, bad.startsWith('dom') ? 'dom.content' : 'E').some((args) =>
		!safe(bad.startsWith('dom') ? args[1] : args[1].startsWith('{') ? args[2] : args[1])), bad);

/* Reflector rows: an active one with its missed checks, a standby keeps its last reply, one never heard is dashes. */
assert.strictEqual(v.delay(-20), '0.0 ms', 'no negative zero');
assert.strictEqual(v.delay(-150), '-0.1 ms');
assert.strictEqual(v.replyAge(140000), '140 ms ago');
assert.strictEqual(v.replyAge(42e6), '42 s ago');
assert.strictEqual(v.replyAge(185e6), '3 min ago');
assert.strictEqual(v.replyAge(7300e6), '2 h ago');
assert.deepStrictEqual(v.reflectorCells({ address: '1.1.1.1', active: true, missed: 1, rtt_us: 21300,
	baseline_rtt_us: 20800, download_delay_us: 300, upload_delay_us: -20, reply_age_us: 140000 }, 4),
	[ '1.1.1.1', 'Active', '21.3 ms', '20.8 ms', '0.3 ms / 0.0 ms', '140 ms ago', '1 of 4' ]);
assert.deepStrictEqual(v.reflectorCells({ address: '9.9.9.9', active: false, rtt_us: 19900,
	baseline_rtt_us: 19700, download_delay_us: 100, upload_delay_us: 100, reply_age_us: 185e6 }, 4),
	[ '9.9.9.9', 'Standby', '19.9 ms', '19.7 ms', '0.1 ms / 0.1 ms', '3 min ago', '–' ]);
assert.deepStrictEqual(v.reflectorCells({ address: '8.8.8.8', active: true, missed: 0 }, 4),
	[ '8.8.8.8', 'Active', '–', '–', '–', '–', '0 of 4' ]);

/* The description names the installed build, or leaves it out when unknown. */
assert.strictEqual(v.description('cake-adapt 1.0.8-r1 · MQTT · SSL'),
	'Live state of each instance, its CAKE qdiscs and its reflectors. Installed: cake-adapt 1.0.8-r1 · MQTT · SSL.');
assert.strictEqual(v.description(''), 'Live state of each instance, its CAKE qdiscs and its reflectors.');

/* A section is enabled as the daemon reads the flag. */
for (const value of [ '1', 'true', 'TRUE', 'yes', 'on', 'On', 'enabled' ])
	assert.strictEqual(v.isEnabled(value), true, value);
for (const value of [ '0', 'false', 'no', 'off', '', undefined, null ])
	assert.strictEqual(v.isEnabled(value), false, String(value));
assert.strictEqual(v.serviceRunning, undefined, 'no state is derived from ubus status answers');
assert.strictEqual(v.anyRunning, undefined, 'no service-wide state or row');
actions.then(() => console.log('luci_status.js passed')).catch((e) => { console.error(e); process.exit(1); });
