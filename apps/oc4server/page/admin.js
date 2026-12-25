const $ = id => document.getElementById(id), said = $('said'), discord = $('discord');

async function ask(path, body) {
	const answer = await fetch(path, body === undefined ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
	const what = await answer.json();
	if (!answer.ok)
		throw new Error(what.error ?? 'The server did not answer.');
	return what;
}
const trying = work => async event => {
	event?.preventDefault();
	said.textContent = '';
	try { await work(); } catch (e) { said.textContent = e.message; }
};
const cell = (...inside) => { const td = document.createElement('td'); td.append(...inside); return td; };
const button = (text, work) => Object.assign(document.createElement('button'), { textContent: text, className: 'small', type: 'button', onclick: trying(work) });

async function show() {
	const [all, about] = await Promise.all([ask('api/admin'), ask('api/me')]);
	$('numbers').textContent = `Games: ${all.games}, running: ${all.running} of at most ${all.most}. ${(all.disk / 1e6).toFixed(1)} MB on disk.`;
	$('back').textContent = about.back;
	discord.elements.ID.value = about.discordID;
	$('players').replaceChildren(...all.accounts.map(p => {
		const row = document.createElement('tr'), nav = document.createElement('nav');
		const set = (what, sure) => async () => {
			if (!sure || confirm(sure)) {
				await ask(`api/admin/accounts/${p.id}`, { Blocked: p.blocked, Admin: p.admin, ...what });
				await show();
			}
		};
		if (!p.me)
			nav.append(p.blocked ? button('Unblock', set({ Blocked: false })) : button('Block', set({ Blocked: true }, `Block ${p.name || 'this player'}? They are signed out and out of their games at once.`)),
				...(p.blocked ? [] : [p.admin ? button('No administrator', set({ Admin: false })) : button('Make administrator', set({ Admin: true }, `${p.name || 'This player'} can then do all you can do here.`))]));
		const steam = p.steam && Object.assign(document.createElement('a'), { textContent: 'Steam', href: `https://steamcommunity.com/profiles/${p.steam}`, target: '_blank', rel: 'noopener' });
		row.append(cell((p.name || 'no name yet') + (p.me ? ' (you)' : '') + (p.admin ? ', administrator' : '') + (p.blocked ? ', blocked' : '')),
			cell(...[steam, steam && p.discord && ', ', p.discord && `Discord (${p.discord})`].filter(Boolean)), cell(p.made), cell(p.seated), cell(new Date(p.seen).toLocaleString()), cell(nav));
		return row;
	}));
}

discord.onsubmit = trying(async () => {
	await ask('api/discord', { ID: discord.elements.ID.value });
	await show();
	said.textContent = 'Saved.';
});
trying(show)();
