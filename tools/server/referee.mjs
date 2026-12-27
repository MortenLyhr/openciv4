// The referee of a multiplayer game: hosts it and plays its computer players, with no seat and no window. It reaches out to the server,
// so nobody has to reach this computer. The link is made in the lobby ("Referee").
//   node referee.mjs <link> --civ4 <folder of Civilization IV: Beyond the Sword> [--mods <folder with the mods>] [--game <folder of oc4core.js>] [--key <file>]
// The server keeps a hidden game's save locked. The key is this computer's own (--key, ~/.openciv4/referee.key if nothing is said), made the first
// time. Another computer can go on with the game only with a copy of that file, and without it nobody can.
// The game runs as WebAssembly in a Node that may read those folders, write in one of its own, and reach the network; nothing else.
import { spawn } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const given = process.argv.slice(2), option = name => { const at = given.indexOf('--' + name); return at < 0 ? undefined : given.splice(at, 2)[1]; };
const whole = folder => fs.realpathSync(path.resolve(folder));
const stop = why => { console.error(why); process.exit(2); };
const civ4 = option('civ4') ?? process.env.OC4_CIV4_DIR, mods = option('mods'), keyFile = path.resolve(option('key') ?? process.env.OC4_REFEREE_KEY_FILE ?? path.join(os.homedir(), '.openciv4', 'referee.key')), program = whole(option('game') ?? import.meta.dirname);
const [, server, id, key] = /^(https?:\/\/[^/#]+)\/#referee=([A-Z2-7]+)\.([A-Z2-7]+)$/.exec(given[0] ?? process.env.OC4_REFEREE ?? '') ?? [];
if (!key || !civ4)
	stop('needed: the link from the lobby, and --civ4 <folder>');
if (server.startsWith('http:') && !['localhost', '127.0.0.1'].includes(new URL(server).hostname))
	stop('the server has to be reached by https');

const answer = await fetch(`${server}/api/v1/games/${id}/referee`, { headers: { Authorization: 'Bearer ' + key } }), about = await answer.json();
if (!answer.ok)
	stop(about.error);
const mod = about.mod;
if (mod && (!mods || path.basename(mod) !== mod || !fs.existsSync(path.join(mods, mod, 'Assets'))))
	stop(`The game is played with ${mod}: --mods <the folder it is in>`);

if (!fs.existsSync(keyFile)) {
	fs.mkdirSync(path.dirname(keyFile), { recursive: true, mode: 0o700 });
	fs.writeFileSync(keyFile, randomBytes(32).toString('hex') + '\n', { mode: 0o600, flag: 'wx' });
}
const lock = fs.readFileSync(keyFile, 'utf8').trim();
if (!/^[0-9a-f]{64}$/.test(lock))
	stop(`${keyFile} is not a referee's key`);

const work = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'openciv4-referee-')));
process.on('exit', () => fs.rmSync(work, { recursive: true, force: true }));
const mounts = [['/civ4', whole(civ4)], ['/python', path.join(program, 'python')], ...(mod ? [['/mods/' + mod, whole(path.join(mods, mod))]] : [])];
const node = ['--permission', '--allow-worker', '--allow-net', '--disable-warning=SecurityWarning', ...[program, work, ...mounts.map(m => m[1])].map(f => '--allow-fs-read=' + f), '--allow-fs-write=' + work,
	path.join(program, about.core ? 'oc4core_mod.js' : 'oc4core.js'),
	'--civ4', '/civ4', '--python-home', '/python', ...(mod ? ['--mod', '/mods/' + mod] : []), '--referee', `${server.replace(/^http/, 'ws')}/api/v1/play/${id}/referee`];
let running, ended = false;
for (const signal of ['SIGINT', 'SIGTERM'])
	process.on(signal, () => { ended = true; running?.kill(); });
console.log(`Referee of "${about.name}"${mod && ' with ' + about.label}`);
for (let failed = 0; !ended;) {
	const began = Date.now();
	running = spawn(process.execPath, node, { cwd: work, stdio: ['ignore', 'inherit', 'inherit'], env: { PATH: process.env.PATH, SYSTEMROOT: process.env.SYSTEMROOT ?? '', OC4_MOUNTS: mounts.map(m => m.join('=')).join(';'), OC4_DOCUMENTS: '/work/documents', OC4_REFEREE_KEY: key, OC4_REFEREE_LOCK: lock } });
	const code = await new Promise(done => running.on('exit', done));
	if (code === 0 || ended)
		break;
	failed = code === 3 || Date.now() - began > 60000 ? 0 : failed + 1; // (3: another player hosts for now; it stands by again)
	if (failed > 5)
		stop('The game does not run here.');
	await new Promise(done => setTimeout(done, code === 3 ? 1000 : 5000));
}
