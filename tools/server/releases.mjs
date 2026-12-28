// The page's releases, the newest first: releases.json. What a game needs alike on every computer has marks: the rules (tools/rules-mark.cmake)
// and each mod's files. "art" is Blue Marble's sum, "server" (by hand, if it needs one) the oldest server the version works with. With the same marks two versions can play one game, so the last part of the number goes up; with others the middle one.
//   node releases.mjs <browser version's bin>             what the next version would be, and why
//   node releases.mjs <browser version's bin> <version>   writes it down, with today's date; its lines in "new" are written by hand
import { createHash } from 'crypto';
import { readFileSync, realpathSync, writeFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
const FILE = join(dirname(fileURLToPath(import.meta.url)), 'releases.json');
export const releases = () => JSON.parse(readFileSync(FILE, 'utf8'));
export const sumOf = file => createHash('sha256').update(readFileSync(file)).digest('hex').slice(0, 20);

// A mod's units, buildings and so on, in their order (a save has their numbers): with the same sum, a game's save can be read with either pack.
export function typesOf(pack) {
	const bytes = readFileSync(pack), size = bytes.readUInt32LE(0), sum = createHash('sha256');
	let at = 4 + size;
	const lists = [];
	for (const [name, length] of JSON.parse(bytes.toString('utf8', 4, at))) {
		if (/^Assets\/XML\/(?!Art\/|Text\/).*\.xml$/i.test(name))
			lists.push([name.toLowerCase(), [...bytes.toString('latin1', at, at + length).replace(/<!--.*?-->/gs, '').matchAll(/<Type>\s*(\w+)\s*<\/Type>/g)].map(m => m[1])]);
		at += length;
	}
	return sum.update(JSON.stringify(lists.filter(([, types]) => types.length).sort(([a], [b]) => a < b ? -1 : 1))).digest('hex').slice(0, 20);
}

export function marksOf(bin) {
	const rules = /OC4_RULES_MARK "(\w+)"/.exec(readFileSync(join(bin, '../generated/RulesMark.h'), 'utf8'))[1];
	const { mods, art } = JSON.parse(readFileSync(join(bin, 'packs/packs.json')));
	return { rules, mods: Object.fromEntries(mods.map(m => [m.name, sumOf(join(bin, 'packs', m.pack))])), ...(art && { art: sumOf(join(bin, 'packs', art)) }) };
}

// What differs, in words; nothing: a game can go from one to the other.
export function differences(a, b) {
	const names = [...new Set([...Object.keys(a.mods), ...Object.keys(b.mods)])];
	return [...(a.rules === b.rules ? [] : ['the rules']), ...names.filter(n => a.mods[n] !== b.mods[n])];
}

// The versions that have to stay on the site: the newest, each other one for half a year after the next came, and those named (a game is still played with them).
export function promised(all, also = [], now = Date.now()) {
	return all.filter((r, i) => !i || now - Date.parse(all[i - 1].date) < 183 * 86400000 || also.includes(r.version)).map(r => r.version);
}

const parts = version => version.split('.').map(Number);
export const above = (a, b) => { const [x, y] = [parts(a), parts(b)], i = x.findIndex((n, k) => n !== y[k]); return i >= 0 && x[i] > y[i]; };
export function next(version, differ) {
	const [first, middle, last] = parts(version);
	return differ.length ? `${first}.${middle + 1}.0` : `${first}.${middle}.${last + 1}`;
}

if (process.argv[1] && realpathSync(process.argv[1]) === fileURLToPath(import.meta.url)) {
	const [, , bin, version] = process.argv, all = releases(), marks = marksOf(bin), last = all[0];
	const differ = last ? differences(last, marks) : [], least = last ? next(last.version, differ) : '0.9.0';
	console.log(last ? `After ${last.version} comes ${least}: ${differ.length ? `another ${differ.join(', ')}; games under way cannot go on with it` : 'the same rules and mods; games go on'}.` : `The first: ${least}.`);
	if (version) {
		if (!/^\d+\.\d+\.\d+$/.test(version) || version !== least && !above(version, least))
			throw new Error(`${version} is no version, or lower than ${least}`);
		all.unshift({ version, date: new Date().toISOString().slice(0, 10), ...marks, new: [] });
		writeFileSync(FILE, JSON.stringify(all, null, '\t') + '\n');
		console.log(`${version} is in releases.json. Write its lines in "new".`);
	}
}
