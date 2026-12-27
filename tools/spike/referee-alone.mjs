// The real lobby server and the real referee program, with no browser: a game with SEATS seats is made through the API, the referee comes
// and hosts it, is stopped and comes again from the server's save. node referee-alone.mjs <out> [seats]
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path';
const H = process.env.HOME + '/Civ4-Native', W = path.resolve(import.meta.dirname, '../..'), SECRET = !!process.env.SECRET, OUT = path.resolve(process.argv[2]), SEATS = +(process.argv[3] ?? 1), S = 'http://127.0.0.1:8753', I = 'http://localhost:8754';
const CIV4 = process.env.HOME + "/Applications/Sikarugir/Civilization4.app/Contents/SharedSupport/prefix/drive_c/Program Files (x86)/Steam/steamapps/common/Sid Meier's Civilization IV Beyond the Sword";
const sleep = s => new Promise(r => setTimeout(r, s * 1000)), kids = [];
const run = (cmd, args, log, env = {}) => { const o = fs.openSync(path.join(OUT, log), 'a'), k = spawn(cmd, args, { stdio: ['ignore', o, o], env: { ...process.env, ...env } }); kids.push(k); return k; };
const until = async (f, s) => { for (const e = Date.now() + s * 1000; Date.now() < e;) { try { const v = await f(); if (v) return v; } catch {} await sleep(.3); } return false; };
const say = (what, ok, more = '') => console.log(ok ? 'ok  ' : 'BAD ', what, more);
fs.rmSync(OUT, { recursive: true, force: true }); fs.mkdirSync(OUT, { recursive: true });
fs.writeFileSync(OUT + '/standin.mjs', fs.readFileSync(H + '/tools/mp/server-tests/standin.mjs', 'utf8').replaceAll('8731', '8754'));
run('node', [OUT + '/standin.mjs'], 'standin.log');
run(W + '/build/server-test/oc4server', ['--data', OUT + '/data', '--listen', '127.0.0.1:8753', '--steam-at', I + '/openid/login', '--discord-at', I], 'server.log');
try {
	await until(async () => (await fetch(S + '/api/v1/me')).ok, 20);
	await until(async () => !!(await fetch(I + '/as/1', { redirect: 'manual' })), 20);
	const jar = {}; // (a browser's cookies)
	const go = async (url, o = {}) => {
		const r = await fetch(url, { redirect: 'manual', ...o, headers: { ...o.headers, Origin: S, Cookie: Object.entries(jar).map(c => c.join('=')).join('; ') } });
		for (const c of r.headers.getSetCookie()) { const [n, v] = c.split(';')[0].split('='); jar[n] = v; }
		return r;
	};
	const api = async (p, body) => { const r = await go(`${S}/api/v1/${p}`, body === undefined ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }), t = await r.text(); try { return JSON.parse(t); } catch { return t + ' ' + r.status; } };
	jar.standin = '1';
	const key = fs.readFileSync(OUT + '/data/setup-key', 'utf8').trim();
	await api('setup', { Key: key });
	let r = await go(S + '/api/v1/signin/steam');
	for (let i = 0; i < 5 && r.headers.get('location'); i++) r = await go(new URL(r.headers.get('location'), r.url || S).href);
	const me = await api('me'); say('signed in', !!me.me, JSON.stringify(me).slice(0, 200));
	await api('admin/options', { Creates: 'all', Made: 3, Running: 2 });
	const lists = await new Promise(done => { let t = ''; const k = spawn(W + '/build/macos/bin/oc4core', ['--civ4', CIV4, '--server-lists'], { env: { ...process.env, DYLD_LIBRARY_PATH: W + '/build/macos/gamecore', OC4_DOCUMENTS: OUT + '/lists' } }); k.stdout.on('data', d => t += d); k.on('exit', () => done(JSON.parse(/^server-lists (.*)$/m.exec(t)?.[1] ?? 'null'))); });
	const id = await api('games', { Name: 'Referee', Mod: '', ModSum: '', ModLabel: '', ModCore: false, Map: 'Continents', Size: 'WORLDSIZE_SMALL', Speed: 'GAMESPEED_NORMAL', Difficulty: 'HANDICAP_PRINCE', Seats: SEATS, Civs: 6, Timer: -1, Wait: 5, Referee: !SECRET, Secret: SECRET, Lists: lists });
	say('a game with "only a referee may host"', /^[A-Z0-9]{10}$/.test(id), JSON.stringify(id));
	say('start with nobody seated is refused', /take a seat first/.test(JSON.stringify(await api(`games/${id}/start`, {}))));
	await api(`games/${id}/sit`, { Seat: 0, Name: 'Anna', Civ: '', Leader: '' }); console.log('start:', JSON.stringify(await api(`games/${id}/start`, {})));
	if (SECRET) { // (who made it plays, and so gets no link: somebody else is the referee)
		say('a player gets no link', /Only this game/.test(JSON.stringify(await api(`games/${id}/referee`, {}))));
		for (const c in jar) delete jar[c];
		jar.standin = '2'; r = await go(S + '/api/v1/signin/steam'); for (let i = 0; i < 5 && r.headers.get('location'); i++) r = await go(new URL(r.headers.get('location'), r.url || S).href);
		say('somebody else is the referee', await api(`games/${id}/referee/sit`, { Name: 'Rita' }) === true);
	}
	const link = await api(`games/${id}/referee`, {}); say('the lobby gives the referee\'s link', /#referee=/.test(link));
	const referee = n => run('node', [W + '/tools/server/referee.mjs', link.replace(/^https?:\/\/[^/]+/, 'http://127.0.0.1:8753'), '--civ4', CIV4, '--game', W + '/build/wasm/bin'], `referee${n}.log`);
	const save = `${OUT}/data/games/${id}/game.CivBeyondSwordSave`, hosts = () => (fs.readFileSync(OUT + '/server.log', 'utf8').match(/seat 99 hosts/g) ?? []).length;
	const t0 = Date.now(); let k = referee(1);
	say('the referee hosts the new game', await until(() => hosts() === 1 && fs.existsSync(save), 40), `${((Date.now() - t0) / 1000).toFixed(1)} s, save ${fs.existsSync(save) && fs.statSync(save).size} bytes`);
	await sleep(2); console.log('how it stands:', JSON.stringify((await api('games')).games?.[0]).slice(0, 700));
	if (SECRET) { // (the file on the server says nothing)
		const kept = fs.readFileSync(save); say('the save is locked', kept.subarray(0, 8).toString() === 'OC4LOCK1' && !kept.includes(Buffer.from('BeyondSword')));
	}
	k.kill(); await sleep(3); k = referee(2);
	say('stopped, it hosts again', await until(() => hosts() >= 2 && /ready on port/.test(fs.readFileSync(OUT + '/referee2.log', 'utf8')), 40));
	console.log(fs.readFileSync(OUT + '/referee2.log', 'utf8').split('\n').filter(l => /referee|load|save|server/i.test(l)).slice(0, 8).join('\n'));
	k.kill();
} finally { await sleep(1); for (const k of kids) k.kill(); }
setTimeout(() => process.exit(0), 500);
