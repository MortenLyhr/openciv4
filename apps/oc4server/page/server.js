const $ = id => document.getElementById(id), said = $('said'), discord = $('discord').querySelector('form');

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

const size = bytes => `${(bytes / 1e6).toFixed(1)} MB`;
const row = (tag, ...cells) => { const r = document.createElement(tag); r.append(...cells); return r; };

const problems = {
	steam: 'Steam did not confirm who you are. Try again.', discord: 'Discord did not confirm who you are. Try again, and look at this server\'s Discord settings if it stays like this.',
	cancelled: 'You did not sign in.', again: 'Signing in took too long or began in another tab. Try again.', blocked: 'You are blocked on this server.',
	taken: 'That account already belongs to another player here.', setup: 'This server is still being set up. Only its setup link lets you in now.',
};
function door(service, text, small) {
	const way = Object.assign(document.createElement('a'), { href: `api/v1/signin/${service}${small ? '?add=1' : ''}`, textContent: text, className: small ? 'button small' : 'button' });
	if (service === 'steam' && !small) { // (Steam's own picture, as it asks of sites)
		way.className = 'picture';
		way.replaceChildren(Object.assign(new Image(180, 35), { src: 'steam.png', alt: text }));
	}
	return way;
}

async function show() {
	const about = await ask('api/v1/me'), me = about.me, services = about.discord ? ['steam', 'discord'] : ['steam'], names = { steam: 'Steam', discord: 'Discord' };
	$('who').replaceChildren(...me ? [`Signed in as ${me.name || 'a player'}`, ...(me.admin ? services.filter(s => !me[s]).map(s => door(s, `Add ${names[s]}`, true)) : []), button('Sign out', async () => { await ask('api/v1/signout', {}); await show(); })] : []);
	$('enter').hidden = !!me;
	$('why').textContent = about.setup ? 'Sign in, and you run this server. The setup link works once.' : about.ready ? 'Sign in.' : 'This server is still being set up. Come back later.';
	$('enter').querySelector('nav').replaceChildren(...about.ready || about.setup ? services.map(s => door(s, `Sign in through ${names[s]}`)) : []);
	$('player').hidden = !me || me.admin;
	Object.assign($('page'), { href: about.page + '/', textContent: about.page?.replace(/^https?:\/\//, '') });
	$('admin').hidden = !me?.admin;
	$('discord').hidden = !about.setup;
	$('back').textContent = about.back ?? '';
	discord.elements.ID.value = about.discordID ?? '';
	if (!me?.admin)
		return;
	const [all, { games }] = await Promise.all([ask('api/v1/admin'), ask('api/v1/games')]);
	$('games').replaceChildren(...games.map(g => {
		const live = g.status?.seats ?? [], s = g.settings;
		return row('tr', cell((g.locked || g.settings.Hidden ? '🔒 ' : '') + s.Name), cell([s.ModLabel || s.Mod || 'Beyond the Sword', s.Map.replaceAll('_', ' '), g.size, g.speed, g.difficulty].filter(Boolean).join(' · ')),
			cell(g.status ? String(g.status.turn) : g.started ? 'started' : 'waits for players'),
			cell(g.seats.map((p, i) => !p.taken ? 'free' : `${p.name}${g.running && live[i]?.state === 'here' ? ' (here)' : ''}`).join(', ')),
			cell(button('Delete', async () => { if (confirm(`Delete “${s.Name}” for everyone, with its saves here?`)) { await ask(`api/v1/games/${g.id}/end`, {}); await show(); } })));
	}));
	if (!games.length)
		$('games').append(row('tr', Object.assign(cell('No games yet.'), { colSpan: 5 })));
	const o = all.options;
	$('numbers').textContent = `Games: ${all.games}, running: ${all.running} of at most ${all.most}. ${size(all.disk)} on disk.`;
	for (const name of ['Creates', 'Made', 'Running'])
		$('options').elements[name].value = o[name];
	const asking = p => p.creates === 'asked' && !p.blocked;
	$('players').replaceChildren(...all.accounts.toSorted((a, b) => asking(b) - asking(a)).map(p => {
		const nav = document.createElement('nav'), may = document.createElement('nav'), many = document.createElement('nav');
		const set = (what, sure) => async () => {
			if (!sure || confirm(sure))
				await ask(`api/v1/admin/accounts/${p.id}`, { Blocked: p.blocked, Admin: p.admin, Creates: p.creates, MostMade: p.mostMade, MostRunning: p.mostRunning, ...what });
			await show();
		};
		if (!p.me)
			nav.append(p.blocked ? button('Unblock', set({ Blocked: false })) : button('Block', set({ Blocked: true }, `Block ${p.name || 'this player'}? They are signed out and out of their games at once.`)),
				...(p.blocked ? [] : [p.admin ? button('No administrator', set({ Admin: false })) : button('Make administrator', set({ Admin: true }, `${p.name || 'This player'} can then do all you can do here.`))]));
		if (p.admin || p.blocked) {
			may.append(p.admin ? 'yes' : 'no');
		} else {
			const now = { yes: 'yes', no: 'no', asked: 'asks for it' }[p.creates] ?? (o.Creates === 'all' ? 'yes' : 'not asked');
			may.append(p.creates === 'asked' ? Object.assign(document.createElement('b'), { textContent: now }) : now, ...(p.creates === 'yes' ? [] : [button('Let', set({ Creates: 'yes' }))]), ...(p.creates === 'no' ? [] : [button('Refuse', set({ Creates: 'no' }))]));
		}
		if (p.admin) {
			many.append('any number');
		} else {
			for (const [name, value, usual, what] of [['MostMade', p.mostMade, o.Made, 'Games'], ['MostRunning', p.mostRunning, o.Running, 'Running at once']]) {
				const field = Object.assign(document.createElement('input'), { type: 'number', min: 1, max: 100, value: value || '', placeholder: usual, title: `${what} (empty: ${usual}, as everybody)`, ariaLabel: what });
				field.onchange = trying(set({ [name]: Number(field.value) }));
				const label = document.createElement('label');
				label.append(field, what === 'Games' ? 'games' : 'at once');
				many.append(label);
			}
		}
		const steam = p.steam && Object.assign(document.createElement('a'), { textContent: 'Steam', href: `https://steamcommunity.com/profiles/${p.steam}`, target: '_blank', rel: 'noopener' });
		return row('tr', cell((p.name || 'no name yet') + (p.me ? ' (you)' : '') + (p.admin ? ', administrator' : '') + (p.blocked ? ', blocked' : '')),
			cell(...[steam, steam && p.discord && ', ', p.discord && `Discord (${p.discord})`].filter(Boolean)), cell(may), cell(`has ${p.made}, may have:`, many), cell(p.seated), cell(new Date(p.seen).toLocaleString()), cell(nav));
	}));
	const warning = 'The server becomes what this copy says: its players, games and saves. All games stop, and everybody but you signs in again. What is here now is kept as a copy first. Go on?';
	const file = Object.assign(document.createElement('input'), { type: 'file', accept: '.zip', hidden: true });
	file.onchange = trying(async () => {
		if (!file.files.length || !confirm(warning))
			return;
		said.textContent = 'Sending the copy…';
		const answer = await fetch('api/v1/admin/restore', { method: 'POST', headers: { 'Content-Type': 'application/zip' }, body: file.files[0] });
		if (!answer.ok)
			throw new Error((await answer.json().catch(() => ({}))).error ?? 'The server did not take it.');
		await show();
		said.textContent = 'The server is now as in the copy.';
	});
	$('copy').replaceChildren(button('Make a copy now', async () => { said.textContent = 'Making the copy…'; await ask('api/v1/admin/backups', {}); await show(); said.textContent = 'Made.'; }), button('Restore from a file…', async () => file.click()), file);
	$('copies').replaceChildren(...all.backups.map(name => {
		const [, day, h, m] = name.match(/server-(\d+-\d+-\d+)-(\d\d)(\d\d)/);
		return row('li', `${day} ${h}:${m} `, Object.assign(document.createElement('a'), { textContent: 'Download', href: `api/v1/admin/backups/${name}`, className: 'button small' }), ' ',
			button('Restore', async () => { if (confirm(warning)) { said.textContent = 'Restoring…'; await ask(`api/v1/admin/backups/${name}/restore`, {}); await show(); said.textContent = 'The server is now as in the copy.'; } }));
	}));
}

$('options').onsubmit = trying(async () => {
	const f = $('options').elements;
	await ask('api/v1/admin/options', { Creates: f.Creates.value, Made: Number(f.Made.value), Running: Number(f.Running.value) });
	await show();
	said.textContent = 'Saved.';
});
discord.onsubmit = trying(async () => {
	await ask('api/v1/discord', { ID: discord.elements.ID.value });
	await show();
	said.textContent = 'Saved.';
});
trying(async () => {
	const hash = new URLSearchParams(location.hash.slice(1)), key = hash.get('setup'), problem = problems[hash.get('problem')];
	if (location.hash)
		history.replaceState(null, '', location.pathname); // (the key does not stay in the address)
	let trouble = problem ?? '';
	if (key)
		await ask('api/v1/setup', { Key: key }).catch(e => { trouble = e.message; });
	await show();
	said.textContent = trouble;
})();
