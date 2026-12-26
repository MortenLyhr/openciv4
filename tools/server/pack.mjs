// node pack.mjs <folder>: puts <file>.br beside each file that gets clearly smaller by it. oc4server hands those out.
import { createHash } from 'crypto';
import { existsSync, readdirSync, readFileSync, statSync, utimesSync, writeFileSync } from 'fs';
import { join } from 'path';
import { promisify } from 'util';
import zlib from 'zlib';
import { versions } from './versions.mjs';
const folder = process.argv[2], brotli = promisify(zlib.brotliCompress), c = zlib.constants;
let before = 0, after = 0;
const list = join(folder, 'packs/packs.json'); // (each mod's checksum, for pages of other sites that have the same mods)
if (existsSync(list)) {
	const packs = JSON.parse(readFileSync(list));
	for (const mod of packs.mods)
		mod.sum = createHash('sha256').update(readFileSync(join(folder, 'packs', mod.pack))).digest('hex').slice(0, 20);
	packs.lobby = true; // (multiplayer.html is there: the menu's Multiplayer leads to it)
	writeFileSync(list, JSON.stringify(packs));
}
versions(folder);
await Promise.all(readdirSync(folder, { recursive: true }).map(async name => {
	const file = join(folder, name), about = statSync(file);
	if (!about.isFile() || about.size < 1000 || /\.(br|part)$/.test(name))
		return;
	const bytes = readFileSync(file);
	const quick = zlib.gzipSync(bytes.subarray(0, 4 << 20), { level: 1 }).length / Math.min(bytes.length, 4 << 20);
	const small = quick < 0.9 && await brotli(bytes, { params: { [c.BROTLI_PARAM_QUALITY]: 11, [c.BROTLI_PARAM_LGWIN]: 24, [c.BROTLI_PARAM_SIZE_HINT]: bytes.length } });
	before += bytes.length;
	after += small ? small.length : bytes.length;
	if (small) {
		writeFileSync(file + '.br', small);
		utimesSync(file + '.br', about.mtime, about.mtime);
	}
}));
console.log(`${folder}: ${(before / 1e6).toFixed(1)} MB, sent as ${(after / 1e6).toFixed(1)} MB`);
