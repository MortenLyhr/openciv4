// node update.mjs <out> (run by update.sh): two players and a referee's page in a hidden game; its maker updates it to the next version while the referee's page still waits
// there, all go on with the new program; then back to the save of before with the version of before.
import fs from 'node:fs';
const { opener, sleep, say } = await import(process.env.HOME + '/Civ4-Native/tools/mp/server-tests/browsers.mjs');
const [, , OUT] = process.argv, S = 'http://localhost:' + process.env.DOOR, NEXT = process.env.NEXT, open = opener(OUT, 'http://localhost:8730/');
let bad = 0; const check = (w, ok, m = '') => { say(ok ? 'ok  ' : 'BAD ', w, m); if (!ok) ++bad; return ok; };
const api = (p, at, body) => p.top(`fetch('${S}/api/v1/${at}',{${body === undefined ? '' : `method:'POST',body:${JSON.stringify(JSON.stringify(body))},`}headers:{'Content-Type':'application/json',Authorization:'Bearer '+localStorage.getItem('oc4-key ${S}')}}).then(async r=>{const t=await r.text();try{return JSON.parse(t)}catch{return t}})`);
const wait = async (f, s) => { for (let i = 0; i < s * 4; i++) { if (await f()) return true; await sleep(.25); } return false; };
const title = p => p.js('document.title').catch(() => '?'), turn = async p => +(/turn (\d+)/.exec(await title(p))?.[1] ?? -1), where = p => p.js('location.pathname').catch(() => '?');
const play = async (ps, s) => { for (const end = Date.now() + s * 1000; Date.now() < end;) { for (const p of ps) { await p.mouse(640, 551).catch(() => {}); await p.turn().catch(() => {}); } await sleep(.3); } };
const file = n => { try { return fs.readFileSync(OUT + '/' + n); } catch { return Buffer.alloc(0); } }, locked = b => b.length > 10000 && b.subarray(0, 8).toString() === 'OC4LOCK1';
const hosts = () => (file('server.log').toString().match(/seat 99 hosts/g) ?? []).length;
const order = async (p, what, s = 20) => { const n = Math.random(); await p.js(`Module.oc4Servers(${JSON.stringify(JSON.stringify({ n, ...what }))})`); for (let i = 0; i < s * 4; i++) { const d = await p.js('oc4Servers.done').catch(() => null); if (d?.n === n) return d; await sleep(.25); } return null; };
const list = async p => { p.answers.push(''); /* (a page that hosts asks whether to leave) */ await p.top(`sessionStorage.removeItem('oc4-now')`); await p.front(); p.answers.length = 0; const ok = await p.play(); await sleep(3); await p.line('multiplayer'); return ok && p.until(`JSON.parse(oc4Servers.now()).state==='in'&&oc4Servers.games?.length`, 20); };
const all = [], setup = file('data/setup-key').toString().trim(); let id;
const game = async p => JSON.parse(await p.js('oc4Servers.now()')).games.find(g => g.id === id), said = p => p.js('oc4Servers.done?.what??""');
setTimeout(() => { console.log('BAD  the time is up'); process.exit(4); }, 900000).unref();
try {
	for (const [i, name] of ['a', 'b', 'c'].entries()) {
		const p = await open(name, 9421 + i); all.push(p);
		await p.send('Page.navigate', { url: `http://localhost:${process.env.STEAM}/as/${i + 1}` }); await sleep(.5); await p.send('Page.navigate', { url: S + '/' }); await sleep(1);
		if (!i) await p.js(`fetch('/api/v1/setup',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({Key:'${setup}'})}).then(r=>r.json())`);
		await p.js(`location.href='${S}/api/v1/signin/steam'`); await p.until(`document.querySelector('#who')?.innerText.includes('Signed in')`, 8);
		if (!i) await p.js(`fetch('/api/v1/admin/options',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({Creates:'all',Made:3,Running:2})}).then(r=>r.json())`);
		check('signed in', await p.signIn(S));
	}
	const [a, b, c] = all, P = [a, b];
	await a.front(); const WAS = await a.top('oc4Page.version'); a.text = ''; await a.top(`void oc4Page.start(['--server-lists'])`); let lists; await wait(() => lists = /^server-lists (.*)$/m.exec(a.text)?.[1], 60);
	id = await api(a, 'games', { Name: 'Friday', Mod: '', ModSum: '', ModLabel: '', ModCore: false, Rules: await a.top('oc4Page.versions.rules'), Version: WAS, Map: 'Continents', Size: 'WORLDSIZE_SMALL', Speed: 'GAMESPEED_NORMAL', Difficulty: 'HANDICAP_PRINCE', Seats: 2, Civs: 6, Timer: -1, Wait: 5, Secret: true, Lists: JSON.parse(lists) });
	check('a hidden game made on ' + WAS, /^[A-Z0-9]{10}$/.test(id), JSON.stringify(id));
	for (const [i, p] of P.entries()) await api(p, `games/${id}/sit`, { Seat: i, Name: ['Anna', 'Bo'][i], Civ: '', Leader: '' });
	await api(a, `games/${id}/enter`, {}); await api(c, `games/${id}/referee/sit`, { Name: 'Rita' }); await api(a, `games/${id}/referee/accept`, { Name: 'Rita' });
	const running = p => p.until(`!!document.getElementById('status')?.hidden && /turn \\d/.test(document.title)`, 90);
	const go = async folder => { // (the referee's page first, then the players', each from its lobby)
		const were = hosts(); for (const p of all) p.text = '';
		await order(c, { do: 'play', id }, 3); check('the referee\'s page hosts', await wait(() => hosts() > were, 90)); check('and shows it', await running(c), await title(c));
		for (const p of P) { await order(p, { do: 'play', id }, 3); await sleep(1.5); }
		check('both are in', (await Promise.all(P.map(running))).every(Boolean), (await Promise.all(P.map(title))).join(' | ')); check('all with ' + folder, (await Promise.all(all.map(where))).every(x => x.startsWith(`/v/${folder}/`)), (await Promise.all(all.map(where))).join()); await sleep(2);
	};
	const goesOn = async s => { const t = await turn(a); await play(P, s); const u = await Promise.all(P.map(turn)); check('turns go on', u[0] > t + 1 && Math.abs(u[0] - u[1]) <= 1, `${t}, then ${u}`);
		check('the players are shown their part, and none hosts', P.every(p => /shown \d+ views/.test(p.text)) && !P.some(p => /this player hosts/.test(p.text)) && !/seat [01] hosts/.test(file('server.log').toString())); return u[0]; };
	check('all in their lobby', (await Promise.all(all.map(list))).every(Boolean)); await go(WAS); const before = await goesOn(15); await a.shot('1-before'); await sleep(2);

	// the next version comes; the players leave, the referee's page stays
	await a.top(`fetch('/-next').then(r=>r.text())`); check('the maker is in the new page\'s lobby', await list(a)); check('and the other player', await list(b));
	let g = await game(a); check('the update is offered to the maker', g.update?.may && g.update.to === NEXT && !g.back, JSON.stringify(g.update)); g = await game(b); check('and not to the other', !g.update?.may);
	await sleep(62); const save = () => file(`data/games/${id}/game.CivBeyondSwordSave`), kept = save(); check('the save is locked', locked(kept)); check('the referee still waits there', await turn(c) >= before);
	await a.mouse(1180, 165); await sleep(1.5); await a.shot('2-room'); await a.mouse(380, 677); await sleep(1); await a.shot('3-asked'); await a.mouse(820, 443); await sleep(3); await a.shot('4-updated');
	g = await game(a); check('updated', g.version === NEXT && g.settings.Edition === 1 && g.back?.to === WAS, JSON.stringify([await said(a), g.version, g.settings.Edition, g.back]));
	check('it is hidden still, with the same referee', g.settings.Secret && g.referee?.accepted && /Rita/.test(JSON.stringify(g.referee)), JSON.stringify(g.referee));
	check('the save of before is kept, and locked', file(`data/games/${id}/before-1.CivBeyondSwordSave`).equals(kept) && save().equals(kept)); const at = g.settings.Before.Turn; check('from the last turn', Math.abs(at - before) <= 2, `${before}, ${at}`);
	await sleep(10); await c.shot('5-referee-old'); const old = hosts(); say('the referee\'s page, left open:', await title(c), await c.top('document.body.innerText').catch(() => ''), c.text.split('\n').slice(-6).join(' / ').slice(0, 500)); check('it does not host again with the old version', save().equals(kept) && !(await game(a)).running);

	check('all in the lobby', (await Promise.all(all.map(list))).every(Boolean)); await go(NEXT); const t0 = await turn(a); check('from that turn', Math.abs(t0 - at) <= 1, `${at}, then ${t0}`); const after = await goesOn(15); await a.shot('6-new'); await c.shot('7-referee-new');
	check('the save is locked', locked(save()) && !save().equals(kept)); check('nothing thrown', !all.some(p => /EXC(?!.*AudioContext)|Traceback/.test(p.text)), all.flatMap(p => p.text.match(/(EXC|Traceback)[^]{0,300}/g) ?? [])[0]);

	// and back
	check('all in the lobby', (await Promise.all(all.map(list))).every(Boolean)); await sleep(62); const played = save(); await a.mouse(1180, 165); await sleep(1.5); await a.mouse(400, 677); await sleep(1); await a.shot('8-back-asked'); await a.mouse(820, 443); await sleep(3); g = await game(a);
	if (g.settings.Edition !== 2) { await a.mouse(820, 483); await sleep(3); g = await game(a); } await a.shot('9-back');
	check('back', g.version === WAS && g.settings.Edition === 2 && g.back?.to === NEXT && save().equals(kept), JSON.stringify([await said(a), g.version, g.settings.Edition])); check('what was played since is kept, and locked', file(`data/games/${id}/before-2.CivBeyondSwordSave`).equals(played) && locked(played));
	check('hidden still, with the same referee', g.settings.Secret && g.referee?.accepted, JSON.stringify(g.referee));
	check('all in the lobby', (await Promise.all([b, c].map(list))).every(Boolean)); await go(WAS); const t1 = await turn(a); check('from the turn of then', Math.abs(t1 - at) <= 1, `${at}, ${t1}`); await goesOn(12); await a.shot('10-old-again'); check('the save is locked', locked(save()));
	check('nothing thrown', !all.some(p => /EXC(?!.*AudioContext)|Traceback/.test(p.text)), all.flatMap(p => p.text.match(/(EXC|Traceback)[^]{0,300}/g) ?? [])[0]);
} catch (e) { say('ERR', e.stack); ++bad; for (const p of all) await p.shot('error').catch(() => {}); }
for (const p of all) { fs.writeFileSync(`${OUT}/${p.name}.txt`, p.text); try { await p.send('Browser.close', {}, 4000); } catch {} p.edge.kill(); }
say(bad ? `${bad} BAD` : 'ALL OK'); setTimeout(() => process.exit(bad ? 1 : 0), 800);
