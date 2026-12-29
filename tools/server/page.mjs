// node page.mjs <browser version's bin> <out folder> [--before <folder>] [--also 0.9.0,...] [--again] <server> [<server> ...]: the page for many servers, as plain files for any
// host of static pages. The servers are those a player finds there at first (https://...); each has to let the page in (oc4server --pages, https://openciv4.org if nothing is said).
// A version is whole, or it is not there: its folder has the page's own scripts too, and version.js, which names all that belongs together (the program,
// Python's files, the mods, Blue Marble, the server it needs). index.html names the folder, and is all that changes places when a new version comes.
// _headers is what Cloudflare Pages and Netlify read; elsewhere isolation.js does the needed part. Nothing of the game's own is in it.
//
// Each version's program has a folder of its own, v/<version>, and the mods' files and Python's are named by what is in them. So a page that is still open finds its own files
// after the next version has come. The versions before are taken over from the page before (the out folder as it was, or --before), until half a year after the next one came
// (or longer: --also). A program that is not the one that version had there is not that version: "0.9.0+", unless the one there was never sent anywhere (--again).
//   node page.mjs --check <folder> [--servers]: may it go to the site? Not without a version of its own, or without one that is still promised.
//   --servers: the servers it names are asked too, and have to be as new as the version needs ("server" in releases.json): the server goes first.
import { execFileSync } from 'child_process';
import { createHash } from 'crypto';
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync } from 'fs';
import { basename, dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { above, differences, marksOf, promised, releases, sumOf, typesOf } from './releases.mjs';
import { versions } from './versions.mjs';
const PRIVACY_DATE = '2026-12-27'; // (when privacy.html last changed)
// Whose page it is, for its privacy page (privacy.html, at /privacy): OWNER='A Name' CONTACT=privacy@example.com. Without them there is none, and no link to it.
const { OWNER, CONTACT } = process.env;
if (!OWNER !== !CONTACT || CONTACT && !/^([^\s@<>"]+@[^\s@<>"]+|https:\/\/[^\s<>"]+)$/.test(CONTACT))
	throw new Error('OWNER and CONTACT (an e-mail address or https://...) go together');
const here = dirname(fileURLToPath(import.meta.url)), words = process.argv.slice(2), options = {};
for (const name of ['--before', '--also', '--check'])
	if (words.includes(name))
		[, options[name]] = words.splice(words.indexOf(name), 2);
const said = name => words.includes(name) && !!words.splice(words.indexOf(name), 1), again = said('--again'), askServers = said('--servers'), json = file => JSON.parse(readFileSync(file, 'utf8'));
const PARTS = ['', 'mod/', 'mod2/']; // (the programs of a version: the game's own core, BULL's, AdvCiv's)
const PROGRAM = /^(openciv4\.(html|js|wasm)|civ4-files-worker\.js|page\.js)$/, OWN = ['version.js', 'start.js', 'front.js', 'notice.js', 'words.js', 'saves-folder.js'], list = releases(), keeps = promised(list, options['--also']?.split(','));

// The versions a page has, the newest first, each with its files. (0.9.0 had its program beside the page.)
function programs(folder) {
	if (!existsSync(join(folder, 'versions.json')))
		return [];
	const { version, rules, mods, programs } = json(join(folder, 'versions.json'));
	return (programs ?? [{ version, folder: '', data: 'openciv4.data', rules, mods, packs: json(join(folder, 'packs/packs.json')) }]).map(p => ({ ...p, files: [
		...PARTS.flatMap(part => existsSync(join(folder, p.folder, part)) ? readdirSync(join(folder, p.folder, part)).filter(n => PROGRAM.test(n)).map(n => p.folder + part + n) : []),
		...(p.folder ? OWN.filter(n => existsSync(join(folder, p.folder, n))).map(n => p.folder + n) : []), p.data, ...[...[...p.packs.mods, ...p.packs.addOns ?? []].map(m => m.pack), p.packs.art].flatMap(pack => pack?.parts ?? []).map(n => 'packs/' + n)] }));
}
// (a: the one there; an older page had fewer files in the folder)
const same = (a, b) => [...PARTS.flatMap(part => [part + 'openciv4.wasm', part + 'openciv4.js']), ...[...PARTS.map(part => part + 'page.js'), ...OWN.slice(1)].filter(n => existsSync(join(a, n)))].every(n => existsSync(join(a, n)) === existsSync(join(b, n)) && (!existsSync(join(a, n)) || sumOf(join(a, n)) === sumOf(join(b, n))));

if (options['--check']) {
	const folder = options['--check'], there = programs(folder), wrong = there[0] && /^[\d.]+$/.test(there[0].version) ? [] : [`it is ${there[0]?.version || 'no version'}: give it a number (releases.mjs)`];
	wrong.push(...keeps.filter(v => !there.some(p => p.version === v)).map(v => `${v} is not in it, and is still promised`));
	wrong.push(...there.flatMap(p => p.files.filter(f => !existsSync(join(folder, f))).map(f => `${p.version} lacks ${f}`)));
	if (there[0]?.folder)
		wrong.push(...['version.js', 'start.js'].filter(n => !existsSync(join(folder, there[0].folder, n)) || !readFileSync(join(folder, 'index.html'), 'utf8').includes(`"${there[0].folder}${n}?`)).map(n => `index.html does not start with ${there[0].folder}${n}`));
	for (const at of askServers ? json(join(folder, 'servers.json')) : []) {
		const is = await fetch(at + '/api', { signal: AbortSignal.timeout(10000) }).then(a => a.ok ? a.json() : null).catch(() => null), needs = there[0]?.server;
		const number = /^\d+\.\d+\.\d+/.exec(is?.server ?? '')?.[0];
		if (!is?.versions?.includes(1))
			wrong.push(`${at} does not answer as a server for it`);
		else if (needs && (!number || above(needs, number)))
			wrong.push(`${at} is ${is.server ?? 'without a number'}, and it needs ${needs}: the server goes first`);
	}
	console.log(wrong.length ? `${folder} may not go to the site: ${wrong.join('; ')}` : `${folder}: ${there.map(p => p.version).join(', ')}, all there`);
	process.exit(wrong.length ? 1 : 0);
}

const [bin, page, ...servers] = words;
if (!servers.length || servers.some(s => new URL(s).origin !== s))
	throw new Error('node page.mjs <bin> <out> https://server.example.com ...');
if (existsSync(page) && !existsSync(join(page, 'servers.json')))
	throw new Error(`${page} is there and is not such a page`);
const before = options['--before'] ?? page, out = page.replace(/\/+$/, '') + '.new'; // (put in its place when it is whole)
rmSync(out, { recursive: true, force: true });
const copy = (from, to) => { mkdirSync(dirname(to), { recursive: true }); cpSync(from, to); };
for (const name of ['index.html', 'isolation.js']) // (isolation.js speaks for the whole site, so it has to be beside the page)
	copy(join(bin, name), join(out, name));
// (OpenCiv4 as an app: its manifest and icons, the same for every version, so they stay where they are; its scope, /, has every version's folder)
if (existsSync(join(bin, 'app')))
	cpSync(join(bin, 'app'), join(out, 'app'), { recursive: true });

// This version's program. (What is written into its page goes into a file: _headers would have to name each version's.)
const program = join(out, 'program');
for (const name of OWN.slice(1))
	copy(join(bin, name), join(program, name));
for (const folder of PARTS)
	for (const name of existsSync(join(bin, folder)) ? readdirSync(join(bin, folder)).filter(n => PROGRAM.test(n)) : []) {
		copy(join(bin, folder, name), join(program, folder, name));
		if (name === 'openciv4.html') {
			const text = readFileSync(join(program, folder, name), 'utf8'), inside = [...text.matchAll(/<script>(.*?)<\/script>/gs)];
			if (inside.length !== 1)
				throw new Error(`${name}: ${inside.length} scripts in it, not one`);
			writeFileSync(join(program, folder, 'page.js'), inside[0][1]);
			writeFileSync(join(program, folder, name), text.replace(inside[0][0], '<script src="page.js"></script>'));
		}
	}
const data = `shared/python-${sumOf(join(bin, 'openciv4.data')).slice(0, 10)}.data`;
copy(join(bin, 'openciv4.data'), join(out, data));
if (PARTS.some(part => existsSync(join(bin, part, 'openciv4.data')) && sumOf(join(bin, part, 'openciv4.data')) !== sumOf(join(bin, 'openciv4.data'))))
	throw new Error('the programs have other openciv4.data');

const packs = json(join(bin, 'packs/packs.json'));
for (const mod of packs.mods) {
	copy(join(bin, 'packs', mod.pack), join(out, 'packs', mod.pack));
	mod.sum = sumOf(join(bin, 'packs', mod.pack));
	mod.types = typesOf(join(bin, 'packs', mod.pack));
}
for (const addOn of packs.addOns ?? [])
	copy(join(bin, 'packs', addOn.pack), join(out, 'packs', addOn.pack));
if (packs.art)
	copy(join(bin, 'packs', packs.art), join(out, 'packs', packs.art));
packs.lobby = true; // (servers.json is there: the menu's Multiplayer has the servers and their games)
packs.privacy = !!OWNER;
mkdirSync(join(out, 'packs'), { recursive: true });
writeFileSync(join(out, 'packs/packs.json'), JSON.stringify(packs));
execFileSync('node', [join(here, 'packs.mjs'), join(out, 'packs')]);
// (signing in to a server ends in a window of its own)
for (const name of ['signed-in.html', 'signed-in.js'])
	copy(join(here, name), join(out, name));
if (OWNER) {
	const plain = text => text.replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`), host = new URL(servers[0]).host;
	const words = { OWNER: plain(OWNER), CONTACT: `<a href="${CONTACT.includes('://') ? '' : 'mailto:'}${plain(CONTACT)}">${plain(CONTACT)}</a>`,
		SITE: process.env.SITE ?? host.replace(/^server\./, ''), SERVER: host, DATE: PRIVACY_DATE };
	writeFileSync(join(out, 'privacy.html'), readFileSync(join(here, 'privacy.html'), 'utf8').replace(/\{(OWNER|CONTACT|SITE|SERVER|DATE)\}/g, (all, name) => words[name]));
	copy(join(here, 'privacy.js'), join(out, 'privacy.js'));
}
versions(out);
writeFileSync(join(out, 'servers.json'), JSON.stringify(servers));

// The version it is. A build with other rules or mods than the newest release's, or another program than that version has on the page before, is none yet: "0.9.0+".
const marks = marksOf(bin), newest = list[0], there = programs(before), had = there.find(p => p.version === newest?.version);
const list0 = json(join(out, 'packs/packs.json')), parts = p => JSON.stringify([...[...p.mods, ...p.addOns ?? []].map(m => m.pack), p.art].map(pack => pack?.parts ?? null));
const other = had && !again ? [!same(join(before, had.folder), program) && 'program', had.data.startsWith('shared/') && had.data !== data && 'Python', parts(had.packs) !== parts(list0) && 'mods or Blue Marble'].filter(Boolean) : [];
const why = !newest ? '' : [...differences(newest, marks).map(what => 'another ' + what), ...(newest.art && newest.art !== marks.art ? ['another Blue Marble'] : []),
	...other.map(what => `another ${what} than ${had.version} on the page before`)].join(', ');
const version = newest ? newest.version + (why && '+') : '', folder = `v/${version || 'none'}/`;
mkdirSync(join(out, 'v'), { recursive: true });
renameSync(program, join(out, folder));
const taken = there.filter(p => p.version !== version && keeps.includes(p.version));
for (const file of new Set(taken.flatMap(p => p.files)))
	if (!existsSync(join(out, file)))
		copy(join(before, file), join(out, file));
const news = list.map(({ version, date, new: lines }) => ({ version, date, new: lines })), whole = { version, folder, data, ...marks, ...(newest?.server && { server: newest.server }), packs: list0 };
writeFileSync(join(out, folder, 'version.js'), `// This version, and what belongs to it (start.js).\nconst oc4Version = ${JSON.stringify({ version, ...marks, releases: news, programs: [whole] })};\n`);
const index = join(out, 'index.html'), page0 = readFileSync(index, 'utf8'), asks = name => `<script src="${folder}${name}?v=${sumOf(join(out, folder, name)).slice(0, 10)}"></script>`;
const first = page0.replace(/<script src="?([\w-]+\.js)(?:\?v=\w+)?"?><\/script>/g, (tag, name) => OWN.includes(name) ? (name === 'words.js' ? asks('version.js') + '\n' : '') + asks(name) : tag);
if (OWN.some(name => !first.includes(`${folder}${name}?`)))
	throw new Error('index.html does not ask for all of ' + OWN);
writeFileSync(index, first);
// (the newest versions' lines in every language: the page that tells of them is an older one, which does not have the words)
const words5 = new Function(readFileSync(join(bin, 'words.js'), 'utf8') + '\nreturn oc4Words.all;')(), says = [...new Set(news.slice(0, 5).flatMap(r => r.new))].map(text => words5.find(line => line[0] === text)).filter(Boolean);
const all = [whole, ...taken.map(({ files, ...p }) => p)];
// (the first lines are for 0.9.0's page, which knows no programs)
writeFileSync(join(out, 'versions.json'), JSON.stringify({ version, ...marks, releases: news, says, programs: all }));
// (without it Cloudflare Pages answers with the first page for a file that is not there, and says all is well)
writeFileSync(join(out, '404.html'), '<!doctype html><title>Not found</title><p>There is nothing here. <a href="/">OpenCiv4</a></p>\n');
const known = new Set(readdirSync(out, { recursive: true }).filter(n => n.endsWith('.html')).flatMap(n => [...readFileSync(join(out, n), 'utf8').matchAll(/<script>(.*?)<\/script>/gs)].map(m => `'sha256-${createHash('sha256').update(m[1]).digest('base64')}'`)));
// (it may speak to any server the player adds)
const policy = `default-src 'self'; script-src 'self' blob: 'wasm-unsafe-eval' ${[...known].join(' ')}; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; `
	+ `connect-src 'self' data: blob: https: wss: http://localhost:* ws://localhost:*; worker-src 'self' blob:; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'self'`;
writeFileSync(join(out, '_headers'), `/*
  Cross-Origin-Opener-Policy: same-origin
  Cross-Origin-Embedder-Policy: require-corp
  X-Content-Type-Options: nosniff
  X-Frame-Options: SAMEORIGIN
  Referrer-Policy: no-referrer
  Strict-Transport-Security: max-age=31536000
  Cache-Control: no-cache
  Content-Security-Policy: ${policy}
/app/manifest.webmanifest
  Content-Type: application/manifest+json
${[...new Set(['/shared/*', ...taken.filter(p => !p.data.startsWith('shared/')).map(p => '/' + p.data)])].map(path => `${path}\n  Content-Type: application/wasm\n`).join('')}`); // (a type Cloudflare sends packed small)
const files = readdirSync(out, { recursive: true }).map(n => join(out, n)).filter(f => statSync(f).isFile());
const sizes = new Map(files.map(f => [f, statSync(f).size])), big = files.filter(f => sizes.get(f) > 25 * 2 ** 20).map(f => basename(f));
rmSync(page, { recursive: true, force: true });
renameSync(out, page);
console.log(`${page}: ${files.length} files, ${(files.reduce((n, f) => n + sizes.get(f), 0) / 1e6).toFixed(1)} MB${big.length ? `; too big for Cloudflare Pages: ${big}` : ''}; version ${version || 'none'}${why && ` (not released: ${why})`}`
	+ `${taken.length ? `, and before it ${taken.map(p => p.version).join(', ')}` : ''}`);
const lost = keeps.filter(v => v !== version && !taken.some(p => p.version === v) && v !== newest?.version);
if (lost.length)
	console.log(`Not in it, and still promised: ${lost.join(', ')}`);
