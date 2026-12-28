// node lobby.mjs <out> <setup key> <case> (run by lobby.sh): hidden: two browsers and a third that is the referee, whose page is closed; then the referee's
// program goes on from the server's save.
// ordinary: the same players in a game without a referee, as every page makes them
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path';
const H = process.env.HOME + '/Civ4-Native', W = path.resolve(import.meta.dirname, '../..'), [, , OUT, KEY, WHAT] = process.argv, S = 'http://localhost:8733', HIDDEN = WHAT === 'hidden';
const { opener, sleep, say } = await import(H + '/tools/mp/server-tests/browsers.mjs');
const open = opener(OUT, 'http://localhost:8730/'); let bad = 0; const kids = [], check = (w, ok, m = '') => { say(ok ? 'ok  ' : 'BAD ', w, m); if (!ok) ++bad; return ok; };
const api = (p, at, body) => p.top(`fetch('${S}/api/v1/${at}',{${body === undefined ? '' : `method:'POST',body:${JSON.stringify(JSON.stringify(body))},`}headers:{'Content-Type':'application/json',Authorization:'Bearer '+localStorage.getItem('oc4-key ${S}')}}).then(async r=>{const t=await r.text();try{return JSON.parse(t)}catch{return t}})`);
const wait = async (f, s) => { for (let i = 0; i < s * 4; i++) { if (await f()) return true; await sleep(.25); } return false; };
const title = p => p.js('document.title').catch(() => '?'), turn = async p => +(/turn (\d+)/.exec(await title(p))?.[1] ?? -1);
const play = async (ps, s) => { for (const end = Date.now() + s * 1000; Date.now() < end;) { for (const p of ps) { await p.mouse(640, 551).catch(() => {}); await p.turn().catch(() => {}); } await sleep(.3); } };
const log = n => { try { return fs.readFileSync(`${OUT}/${n}`, 'utf8'); } catch { return ''; } }, hosts = () => (log('server.log').match(/seat 99 hosts/g) ?? []).length;
let P = [];
try {
	const lists = await new Promise(done => { let t = ''; const k = spawn(W + '/build/macos/bin/oc4core', ['--civ4', process.env.CIV, '--server-lists'], { env: { ...process.env, DYLD_LIBRARY_PATH: W + '/build/macos/gamecore', OC4_DOCUMENTS: OUT + '/lists' } }); k.stdout.on('data', d => t += d); k.on('exit', () => done(JSON.parse(/^server-lists (.*)$/m.exec(t)?.[1] ?? 'null'))); });
	for (const [i, name] of ['a', 'b', ...(HIDDEN ? ['c'] : [])].entries()) P.push(await open(name, 9411 + i)); // (one after the other: the first takes the place on the PC for all)
	const all = P, [a, b, c] = all;
	for (const [i, p] of P.entries()) {
		await p.send('Page.navigate', { url: 'http://localhost:8731/as/' + (i + 1) }); await sleep(.5);
		if (!i) {
			await p.send('Page.navigate', { url: S + '/#setup=' + KEY }); await p.until(`/you run this server/.test(document.querySelector('#why')?.textContent)`, 8); await p.top(`document.querySelector('#enter a.picture').click()`);
			await p.until(`!document.querySelector('#admin').hidden`, 10); await p.top(`fetch('/api/v1/admin/options',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({Creates:'all',Made:3,Running:2})}).then(r=>r.json())`);
		}
		check('signed in', await p.signIn(S));
		await p.front();
	}
	if (HIDDEN) { // (the page a game is made on, with its fourth tick)
		check('the menu', await a.play()); await sleep(4); await a.line('multiplayer'); await a.until(`JSON.parse(oc4Servers.now()).state==='in'`, 12); await sleep(1.5); await a.mouse(1156, 677); await sleep(1.5); await a.shot('host'); await a.front();
	}
	P = all.slice(0, 2);
	const id = await api(a, 'games', { Name: 'Friday', Mod: '', ModSum: '', ModLabel: '', ModCore: false, Map: 'Continents', Size: 'WORLDSIZE_SMALL', Speed: 'GAMESPEED_NORMAL', Difficulty: 'HANDICAP_PRINCE', Seats: 2, Civs: 6, Timer: -1, Wait: 5, ...(HIDDEN && { Secret: true }), Lists: lists });
	check('a game', /^[A-Z0-9]{10}$/.test(id), JSON.stringify(id));
	for (const [i, p] of P.entries()) await api(p, `games/${id}/sit`, { Seat: i, Name: ['Anna', 'Bo'][i], Civ: '', Leader: '' });
	let r; const referee = async () => { const o = fs.openSync(OUT + '/referee.log', 'a'); r = spawn('node', [W + '/tools/server/referee.mjs', link, '--civ4', process.env.CIV, '--game', W + '/build/wasm/bin'], { stdio: ['ignore', o, o] }); kids.push(r); };
	let link;
	for (const p of P) { await api(p, `games/${id}/enter`, {}); }
	if (HIDDEN) { // (as the lobby's button does it, and the page starts itself with that)
		check('who plays is no referee', /You play in this game/.test(JSON.stringify(await api(a, `games/${id}/referee/sit`, { Name: 'Anna' }))));
		await api(c, 'name', { Name: 'Rita' }); await c.play(); await sleep(2); await c.line('multiplayer'); await c.until(`JSON.parse(oc4Servers.now()).state==='in'`, 12); await sleep(2); await c.shot('games');
		await c.mouse(1180, 165); await sleep(1.5); await c.shot('room'); await c.mouse(730, 132); await sleep(1.5); await c.shot('sit'); await c.mouse(820, 468); // (Open, Be the Referee, and its yes: where oc4lobby.py puts them at 1280x720)
		check('the third takes the place', await wait(async () => (await api(c, 'games')).games?.find(g => g.id === id)?.referee?.mine, 10)); await sleep(1.5); await c.shot('seated');
		check('not before the maker accepts', /not accepted/.test(JSON.stringify(await api(c, `games/${id}/referee`, {}))) && hosts() === 0);
		// (its maker opens the game and accepts them: where oc4lobby.py puts the buttons)
		await a.play(); await sleep(2); await a.line('multiplayer'); await a.until(`JSON.parse(oc4Servers.now()).state==='in'`, 12); await sleep(2); await a.shot('list'); await a.mouse(1180, 165); await sleep(1.5); await a.shot('maker'); await a.mouse(385, 677); await sleep(1.5); await a.shot('about'); await a.mouse(820, 523); await sleep(1.5); // (Hidden Game, and its OK)
		 await a.mouse(677, 132); await sleep(1.5); await a.shot('accept'); await a.mouse(820, 443);
		const yes = async () => (await api(c, 'games')).games?.find(g => g.id === id)?.referee?.accepted; check('the maker accepts them in the lobby', await wait(yes, 8)); if (!await yes()) await api(a, `games/${id}/referee/accept`, { Name: 'Rita' }); await a.shot('acceptedthere'); await sleep(12); await c.shot('accepted'); await c.mouse(1176, 677); // (Host Game)
		check('the referee hosts', await wait(() => hosts() === 1, 60)); check('its page shows the game', await wait(async () => /you are the referee/.test(await title(c)) && !(await c.top(`document.querySelector('#swap').classList.contains('up')`)), 90), await title(c)); await sleep(3); await c.shot('referee');
	}
	await a.top(`void oc4Page.start(${JSON.stringify(['--play', '--relay', `ws://localhost:8733/api/v1/play/${id}`])})`); await sleep(1); await b.top(`void oc4Page.start(${JSON.stringify(['--play', '--relay', `ws://localhost:8733/api/v1/play/${id}`])})`);
	if (HIDDEN) { await c.send('Target.createTarget', { url: 'about:blank' }).catch(e => say('no other tab', e.message)); await sleep(1); say('the referee\'s page is behind another:', await c.top('document.hidden')); }
	const inside = p => p.until(`!!document.getElementById('status')?.hidden && /turn/.test(document.title)`, 60);
	check('both are in', (await Promise.all(P.map(inside))).every(Boolean), (await Promise.all(P.map(title))).join(' | ')); await sleep(2); for (const p of P) await p.shot('start');
	await play(P, 15); const t = await turn(a); check('turns go on', t > 2, `${t} ${await turn(b)}`); for (const p of P) await p.shot('played');
	if (HIDDEN) {
		check('they are shown their part', P.every(p => /shown \d+ views|player view/.test(p.text)), P.map(p => p.text.match(/shown \d+ views[^\n]*/g)?.at(-1)).join(' | '));
		check('nobody has the game itself', !P.some(p => /this player hosts/.test(p.text)));
		await c.front(); await sleep(3); check('the referee sees the turn', Math.abs(await turn(c) - await turn(a)) <= 1, await title(c)); await c.shot('watches');
		const v = await turn(a); for (let i = 0; i < 4; i++) { await c.turn().catch(() => {}); await c.mouse(300, 300); await sleep(.5); } check('and ends no turn', await turn(a) === v); await c.shot('tried');
		const kept = await c.top(`(()=>{const p=oc4Page;return p.ended('').then(()=>document.querySelector('#swap').className)})()`); check('hosting is stopped', !/referee/.test(kept)); await sleep(8); for (const p of P) await p.shot('waits'); const u = await turn(a); await play(P, 4); check('it waits without the referee', await turn(a) === u && !/seat [01] hosts/.test(log('server.log')));
		link = await api(c, `games/${id}/referee`, {}); await referee(); check('its program goes on', await wait(() => hosts() === 2, 30)); await sleep(3); await play(P, 14); check('turns go on after it', await turn(a) > u + 1, `${u} ${await turn(a)} ${await turn(b)}`); for (const p of P) await p.shot('after');
		const save = fs.readFileSync(`${OUT}/data/games/${id}/game.CivBeyondSwordSave`); check('the save is locked', save.subarray(0, 8).toString() === 'OC4LOCK1');
	} else check('a player hosts', /seat [01] hosts/.test(log('server.log')));
	P = all; for (const p of P) check('nothing thrown', !/EXC(?!.*AudioContext)|Traceback|ERROR/.test(p.text), (p.text.match(/(EXC|Traceback|ERROR)[^]{0,300}/g) ?? []).slice(0, 2).join(' '));
	if (HIDDEN) { // (and back to a page: the program hears why, and ends by itself)
		const back = () => (c.text.match(/gets the game/g) ?? []).length, were = back();
		await c.top(`void oc4Page.start(${JSON.stringify(['--play', '--referee', `ws://localhost:8733/api/v1/play/${id}`])})`); check('a page takes over from the program', await wait(() => hosts() === 3 && r.exitCode === 0, 60), String(r.exitCode)); await sleep(3);
		check('both are given the game there', await wait(() => back() >= were + 2, 60)); await sleep(5); await Promise.all([a, b].map(inside)); await wait(async () => await turn(a) >= 0 && await turn(b) >= 0, 60); // (the players' programs start again with another host's game)
		const v = await turn(a); await play([a, b], 10); check('turns go on there', await turn(a) > v, `${v} ${await turn(a)}`); await c.shot('again');
	}
} catch (e) { say('ERR', e.stack); ++bad; for (const p of P) await p?.shot('error').catch(() => {}); }
for (const k of kids) k.kill(); for (const p of P) { fs.writeFileSync(`${OUT}/${p.name}.txt`, p.text); try { await p.send('Browser.close', {}, 4000); } catch {} p?.edge.kill(); }
say(bad ? `${bad} BAD` : 'ALL OK'); setTimeout(() => process.exit(bad ? 1 : 0), 800);
