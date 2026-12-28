// What is on the site now, for the next release (.github/workflows/site.yml): node live.mjs <https://the.site> <folder> <browser version's bin>
// The folder gets the live versions as page.mjs --before takes them. The bin gets the mods' packs and Blue Marble's from there, each checked
// against its sum in releases.json (a changed mod has another: it is not there yet, and the release has to bring it).
// So do the add-ons' packs; what is said about them is this version's own (tools/wasm/addons).
import { createHash } from 'crypto';
import { mkdirSync, readdirSync, readFileSync, writeFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { gunzipSync } from 'zlib';
import { releases } from './releases.mjs';
const [, , site, folder, bin] = process.argv, sum = bytes => createHash('sha256').update(bytes).digest('hex').slice(0, 20);
const put = (file, bytes) => { mkdirSync(dirname(file), { recursive: true }); writeFileSync(file, bytes); };
async function get(name, may) {
	const answer = await fetch(`${site}/${name}?at=${Date.now()}`, { cache: 'no-store' }); // (not one Cloudflare kept)
	if (answer.status === 404 && may)
		return null;
	if (!answer.ok)
		throw new Error(`${name}: ${answer.status}`);
	const bytes = Buffer.from(await answer.arrayBuffer());
	put(join(folder, name), bytes);
	return bytes;
}

const { programs, version } = JSON.parse(await get('versions.json'));
if (!programs?.length)
	throw new Error('the site names no programs');
await get('servers.json');
for (const program of programs) {
	for (const part of ['', 'mod/', ...(program.packs.mods.some(m => m.page === 'mod2/') ? ['mod2/'] : [])])
		for (const name of ['openciv4.html', 'openciv4.js', 'openciv4.wasm', 'civ4-files-worker.js', 'page.js'])
			await get(program.folder + part + name, name === 'page.js' || part && name === 'civ4-files-worker.js');
	for (const name of program.folder ? ['version.js', 'start.js', 'front.js', 'notice.js', 'words.js', 'saves-folder.js'] : [])
		await get(program.folder + name, true); // (0.9.2 and before had one of each, beside all versions)
	await get(program.data);
	for (const pack of [...[...program.packs.mods, ...program.packs.addOns ?? []].map(m => m.pack), program.packs.art].filter(Boolean))
		for (const piece of pack.parts)
			await get('packs/' + piece);
}
const { mods, addOns = [], art } = programs[0].packs, whole = pack => gunzipSync(Buffer.concat(pack.parts.map(n => readFileSync(join(folder, 'packs', n)))));
const list = { mods: mods.map(({ name, label, page, addOns, alone }, i) => ({ name, label, page, addOns, alone, pack: `mod-${i}.pack` })), addOns: [], art: art ? 'art.pack' : null };
mods.forEach((mod, i) => {
	const bytes = whole(mod.pack), wanted = releases()[0].mods[mod.name];
	if (sum(bytes) !== wanted)
		throw new Error(`${mod.name} on the site is ${sum(bytes)}, the release has ${wanted}`);
	put(join(bin, 'packs', `mod-${i}.pack`), bytes);
});
const about = join(dirname(fileURLToPath(import.meta.url)), '../wasm/addons');
for (const file of readdirSync(about).filter(n => n.endsWith('.json')).sort()) {
	const addOn = JSON.parse(readFileSync(join(about, file))), there = addOns.find(a => a.name === addOn.name), pack = `add-on-${list.addOns.length}.pack`;
	if (!there)
		throw new Error(`the add-on ${addOn.name} is not on the site yet: the first page with it has to be sent by hand`);
	const bytes = whole(there.pack);
	if (!there.pack.parts[0].includes(sum(bytes).slice(0, 8)))
		throw new Error(`${addOn.name} is not whole`);
	put(join(bin, 'packs', pack), bytes);
	list.addOns.push({ ...addOn, pack });
}
if (art) {
	const bytes = whole(art);
	if (!art.parts[0].includes(sum(bytes).slice(0, 8)))
		throw new Error('Blue Marble is not whole');
	put(join(bin, 'packs/art.pack'), bytes);
}
put(join(bin, 'packs/packs.json'), JSON.stringify(list));
console.log(`${site} has ${programs.map(p => p.version).join(', ')} (${version}); its packs are in ${bin}`);
