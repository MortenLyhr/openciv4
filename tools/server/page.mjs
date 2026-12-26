// node page.mjs <browser version's bin> <out folder> <server> [<server> ...]: the page for many servers, as plain files for any host of static
// pages. The servers are those a player finds there at first (https://...); each has to let the page in (oc4server --pages, https://openciv4.org if nothing is said). _headers is
// what Cloudflare Pages and Netlify read; elsewhere isolation.js does the needed part. Nothing of the game's own is in it.
import { execFileSync } from 'child_process';
import { createHash } from 'crypto';
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'fs';
import { basename, dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { versions } from './versions.mjs';
const [, , bin, out, ...servers] = process.argv, here = dirname(fileURLToPath(import.meta.url)), own = join(here, '../../apps/oc4server/page');
if (!servers.length || servers.some(s => new URL(s).origin !== s))
	throw new Error('node page.mjs <bin> <out> https://server.example.com ...');
if (existsSync(out) && !existsSync(join(out, 'servers.json')))
	throw new Error(`${out} is there and is not such a page`);
rmSync(out, { recursive: true, force: true });
mkdirSync(join(out, 'packs'), { recursive: true });
const page = /^(openciv4\.(html|js|wasm|data)|civ4-files-worker\.js|isolation\.js)$/;
for (const folder of ['', 'mod'])
	for (const name of readdirSync(join(bin, folder)).filter(n => page.test(n)))
		cpSync(join(bin, folder, name), join(out, folder, name));
const packs = JSON.parse(readFileSync(join(bin, 'packs/packs.json')));
for (const mod of packs.mods) {
	cpSync(join(bin, 'packs', mod.pack), join(out, 'packs', mod.pack));
	mod.sum = createHash('sha256').update(readFileSync(join(bin, 'packs', mod.pack))).digest('hex').slice(0, 20);
}
if (packs.art)
	cpSync(join(bin, 'packs', packs.art), join(out, 'packs', packs.art));
packs.lobby = true; // (multiplayer.html is there: the menu's Multiplayer leads to it)
writeFileSync(join(out, 'packs/packs.json'), JSON.stringify(packs));
execFileSync('node', [join(here, 'art.mjs'), join(out, 'packs')]);
// The page itself is the game, its lobby lies beside it.
cpSync(join(out, 'openciv4.html'), join(out, 'index.html'));
for (const [from, as] of [[join(here, 'lobby.html'), 'multiplayer.html'], [join(here, 'lobby.js'), 'lobby.js'], [join(own, 'lobby.css'), 'lobby.css'], [join(own, 'steam.png'), 'steam.png']])
	cpSync(from, join(out, as));
versions(out);
writeFileSync(join(out, 'servers.json'), JSON.stringify(servers));
const known = new Set(['openciv4.html', 'mod/openciv4.html'].flatMap(n => [...readFileSync(join(out, n), 'utf8').matchAll(/<script>(.*?)<\/script>/gs)].map(m => `'sha256-${createHash('sha256').update(m[1]).digest('base64')}'`)));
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
`);
const files = readdirSync(out, { recursive: true }).map(n => join(out, n)).filter(f => statSync(f).isFile());
const big = files.filter(f => statSync(f).size > 25 * 2 ** 20).map(f => basename(f));
console.log(`${out}: ${files.length} files, ${(files.reduce((n, f) => n + statSync(f).size, 0) / 1e6).toFixed(1)} MB${big.length ? `; too big for Cloudflare Pages: ${big}` : ''}`);
