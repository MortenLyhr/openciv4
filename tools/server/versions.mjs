// versions(folder): in the folder's pages each script and style is asked for by its content too (openciv4.js?v=1a2b3c4d). A browser, or a
// host between (Cloudflare keeps scripts for four hours, whatever it is told), may have the one before: with a new page it would not fit.
import { createHash } from 'crypto';
import { existsSync, readFileSync, readdirSync, writeFileSync } from 'fs';
import { dirname, join } from 'path';
export function versions(folder) {
	for (const name of readdirSync(folder, { recursive: true }).filter(n => /\.(html|js)$/.test(n))) { // (first: scripts that scripts ask for)
		const file = join(folder, name), text = readFileSync(file, 'utf8');
		const now = text.replace(/(['"`])(civ4-files-worker|isolation)\.js(?:\?v=\w+)?\1/g, (all, mark, asked) => {
			const at = join(dirname(file), asked + '.js');
			return existsSync(at) ? `${mark}${asked}.js?v=${createHash('sha256').update(readFileSync(at)).digest('hex').slice(0, 10)}${mark}` : all;
		});
		if (now !== text)
			writeFileSync(file, now);
	}
	for (const name of readdirSync(folder, { recursive: true }).filter(n => n.endsWith('.html'))) {
		const file = join(folder, name), page = readFileSync(file, 'utf8');
		const now = page.replace(/(<(?:script|link)\b[^>]*?\b(?:src|href)=)"?([\w-]+\.(?:js|css))(?:\?v=\w+)?"?(?=[\s>])/g, (all, tag, asked) => {
			const at = join(dirname(file), asked);
			return existsSync(at) ? `${tag}"${asked}?v=${createHash('sha256').update(readFileSync(at)).digest('hex').slice(0, 10)}"` : all;
		});
		if (now !== page)
			writeFileSync(file, now);
	}
}
