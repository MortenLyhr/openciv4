// node packs.mjs <packs folder>: the mods' and add-ons' packs and the art pack there packed small and cut into pieces no host of static pages finds too big
// (Cloudflare Pages takes 25 MB a file, and sends packs as they are); packs.json then lists the pieces, named after what is in them, and the sum of each.
// tools/wasm/start.js puts them together again and keeps them in the browser.
import { createHash } from 'crypto';
import { existsSync, readFileSync, rmSync, writeFileSync } from 'fs';
import { join } from 'path';
import { gzipSync } from 'zlib';
const folder = process.argv[2], list = join(folder, 'packs.json'), packs = JSON.parse(readFileSync(list)), PIECE = 20 * 2 ** 20;
const small = (pack, name) => {
	if (typeof pack !== 'string' || !existsSync(join(folder, pack)))
		return pack;
	const whole = readFileSync(join(folder, pack)), packed = gzipSync(whole, { level: 9 }), sum = createHash('sha256').update(whole).digest('hex').slice(0, 8), parts = [], sums = [];
	for (let at = 0; at < packed.length; at += PIECE) {
		parts.push(`${name}-${sum}-${parts.length}.part`);
		const piece = packed.subarray(at, at + PIECE);
		writeFileSync(join(folder, parts.at(-1)), piece);
		sums.push(createHash('sha256').update(piece).digest('hex').slice(0, 20));
	}
	rmSync(join(folder, pack));
	return { parts, sums, size: packed.length };
};
packs.mods.forEach((mod, i) => { mod.pack = small(mod.pack, `mod${i}`); });
(packs.addOns ?? []).forEach((addOn, i) => { addOn.pack = small(addOn.pack, `addon${i}`); });
if (packs.art)
	packs.art = small(packs.art, 'art');
writeFileSync(list, JSON.stringify(packs));
