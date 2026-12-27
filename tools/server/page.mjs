// node page.mjs <browser version's bin> <out folder> <server> [<server> ...]: the page for many servers, as plain files for any host of static
// pages. The servers are those a player finds there at first (https://...); each has to let the page in (oc4server --pages, https://openciv4.org if nothing is said). _headers is
// what Cloudflare Pages and Netlify read; elsewhere isolation.js does the needed part. Nothing of the game's own is in it.
import { execFileSync } from 'child_process';
import { createHash } from 'crypto';
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'fs';
import { basename, dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { differences, marksOf, releases, sumOf } from './releases.mjs';
import { versions } from './versions.mjs';
const PRIVACY_DATE = '2026-12-27'; // (when privacy.html last changed)
// Whose page it is, for its privacy page (privacy.html, at /privacy): OWNER='A Name' CONTACT=privacy@example.com. Without them there is none, and no link to it.
const { OWNER, CONTACT } = process.env;
if (!OWNER !== !CONTACT || CONTACT && !/^([^\s@<>"]+@[^\s@<>"]+|https:\/\/[^\s<>"]+)$/.test(CONTACT))
	throw new Error('OWNER and CONTACT (an e-mail address or https://...) go together');
const [, , bin, out, ...servers] = process.argv, here = dirname(fileURLToPath(import.meta.url));
if (!servers.length || servers.some(s => new URL(s).origin !== s))
	throw new Error('node page.mjs <bin> <out> https://server.example.com ...');
if (existsSync(out) && !existsSync(join(out, 'servers.json')))
	throw new Error(`${out} is there and is not such a page`);
rmSync(out, { recursive: true, force: true });
mkdirSync(join(out, 'packs'), { recursive: true });
const page = /^(index\.html|(start|front|words)\.js|saves-folder\.js|openciv4\.(html|js|wasm|data)|civ4-files-worker\.js|isolation\.js)$/;
for (const folder of ['', 'mod'])
	for (const name of readdirSync(join(bin, folder)).filter(n => page.test(n)))
		cpSync(join(bin, folder, name), join(out, folder, name));
// (Python's files are the same for both programs: fetched once, tools/wasm/shell.html)
if (existsSync(join(out, 'mod/openciv4.data'))) {
	if (!readFileSync(join(out, 'openciv4.data')).equals(readFileSync(join(out, 'mod/openciv4.data'))))
		throw new Error('the two programs have other openciv4.data');
	rmSync(join(out, 'mod/openciv4.data'));
}
const packs = JSON.parse(readFileSync(join(bin, 'packs/packs.json')));
for (const mod of packs.mods) {
	cpSync(join(bin, 'packs', mod.pack), join(out, 'packs', mod.pack));
	mod.sum = sumOf(join(bin, 'packs', mod.pack));
}
if (packs.art)
	cpSync(join(bin, 'packs', packs.art), join(out, 'packs', packs.art));
packs.lobby = true; // (servers.json is there: the menu's Multiplayer has the servers and their games)
packs.privacy = !!OWNER;
writeFileSync(join(out, 'packs/packs.json'), JSON.stringify(packs));
execFileSync('node', [join(here, 'packs.mjs'), join(out, 'packs')]);
// (signing in to a server ends in a window of its own)
for (const name of ['signed-in.html', 'signed-in.js'])
	cpSync(join(here, name), join(out, name));
if (OWNER) {
	const plain = text => text.replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`), host = new URL(servers[0]).host;
	const words = { OWNER: plain(OWNER), CONTACT: `<a href="${CONTACT.includes('://') ? '' : 'mailto:'}${plain(CONTACT)}">${plain(CONTACT)}</a>`,
		SITE: process.env.SITE ?? host.replace(/^server\./, ''), SERVER: host, DATE: PRIVACY_DATE };
	writeFileSync(join(out, 'privacy.html'), readFileSync(join(here, 'privacy.html'), 'utf8').replace(/\{(OWNER|CONTACT|SITE|SERVER|DATE)\}/g, (all, name) => words[name]));
	cpSync(join(here, 'privacy.js'), join(out, 'privacy.js'));
}
versions(out);
writeFileSync(join(out, 'servers.json'), JSON.stringify(servers));
// The version it is, and what each one brought (start.js, front.js). A build with other rules or mods than the newest release's is none yet: "0.9.0+".
const list = releases(), marks = marksOf(bin), other = list[0] ? differences(list[0], marks) : ['release'], version = list[0] ? list[0].version + (other.length ? '+' : '') : '';
writeFileSync(join(out, 'versions.json'), JSON.stringify({ version, ...marks, releases: list.map(({ version, date, new: news }) => ({ version, date, new: news })) }));
// (without it Cloudflare Pages answers with the first page for a file that is not there, and says all is well)
writeFileSync(join(out, '404.html'), '<!doctype html><title>Not found</title><p>There is nothing here. <a href="/">OpenCiv4</a></p>\n');
const known = new Set(['index.html', 'openciv4.html', 'mod/openciv4.html'].flatMap(n => [...readFileSync(join(out, n), 'utf8').matchAll(/<script>(.*?)<\/script>/gs)].map(m => `'sha256-${createHash('sha256').update(m[1]).digest('base64')}'`)));
// (it may speak to any server the player adds)
const policy = `default-src 'self'; script-src 'self' blob: 'wasm-unsafe-eval' ${[...known].join(' ')}; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; `
	+ `connect-src 'self' data: blob: https: wss: http://localhost:* ws://localhost:*; worker-src 'self' blob:; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'self'`;
writeFileSync(join(out, '_headers'), `/*
  Cross-Origin-Opener-Policy: same-origin
  Cross-Origin-Embedder-Policy: require-corp
  X-Content-Type-Options: nosniff
  X-Frame-Options: SAMEORIGIN
  Referrer-Policy: no-referrer
  Cache-Control: no-cache
  Content-Security-Policy: ${policy}
/openciv4.data
  Content-Type: application/wasm
`); // (a type Cloudflare sends packed small)
const files = readdirSync(out, { recursive: true }).map(n => join(out, n)).filter(f => statSync(f).isFile());
const big = files.filter(f => statSync(f).size > 25 * 2 ** 20).map(f => basename(f));
console.log(`${out}: ${files.length} files, ${(files.reduce((n, f) => n + statSync(f).size, 0) / 1e6).toFixed(1)} MB${big.length ? `; too big for Cloudflare Pages: ${big}` : ''}; version ${version || 'none'}${other.length && list[0] ? ` (not released: another ${other.join(', ')})` : ''}`);
