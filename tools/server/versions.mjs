// versions(folder): in the folder's pages each script and style is asked for by its content too (openciv4.js?v=1a2b3c4d). A browser, or a
// host between (Cloudflare keeps scripts for four hours, whatever it is told), may have the one before: with a new page it would not fit.
import { createHash } from 'crypto';
import { existsSync, readFileSync, readdirSync, writeFileSync } from 'fs';
import { dirname, join } from 'path';
export function versions(folder) {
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
