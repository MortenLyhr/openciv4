// node art.mjs <packs folder>: the art pack there packed small and cut into pieces no host of static pages finds too big (Cloudflare Pages
// takes 25 MB a file); packs.json then lists the pieces, and tools/wasm/mods.js puts them together again.
import { createHash } from 'crypto';
import { existsSync, readFileSync, rmSync, writeFileSync } from 'fs';
import { join } from 'path';
import { gzipSync } from 'zlib';
const folder = process.argv[2], list = join(folder, 'packs.json'), packs = JSON.parse(readFileSync(list)), PIECE = 20 * 2 ** 20;
if (typeof packs.art === 'string' && existsSync(join(folder, packs.art))) {
	const whole = readFileSync(join(folder, packs.art)), small = gzipSync(whole, { level: 9 }), sum = createHash('sha256').update(whole).digest('hex').slice(0, 8), parts = [];
	for (let at = 0; at < small.length; at += PIECE) {
		parts.push(`art-${sum}-${parts.length}.part`);
		writeFileSync(join(folder, parts.at(-1)), small.subarray(at, at + PIECE));
	}
	rmSync(join(folder, packs.art));
	packs.art = { parts, size: small.length };
	writeFileSync(list, JSON.stringify(packs));
}
