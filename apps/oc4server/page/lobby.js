const $ = id => document.getElementById(id);
const said = $('said'), list = $('games'), make = $('make'), form = make.querySelector('form'), sitting = $('sit'), sit = sitting.querySelector('form');
const only = new URLSearchParams(location.search).get('game');
// The server this page speaks to ('': the one it comes from). A page for many servers (servers.json names the first ones) has a key for
// each where the player signed in: the page of the game takes it from here too (tools/wasm/shell.html).
const SPEAKS = 1, keyAt = where => 'oc4-key ' + where;
let at = '', begun = false;
let mods = [], about, shown = '', me = null, lists = null;

async function ask(path, body) {
	const key = at && localStorage.getItem(keyAt(at)), headers = key ? { Authorization: 'Bearer ' + key } : {};
	if (body !== undefined)
		headers['Content-Type'] = 'application/json';
	const answer = await fetch(at ? `${at}/${path}` : path, body === undefined ? { headers } : { method: 'POST', headers, body: JSON.stringify(body) })
		.catch(() => { throw new Error(at ? `${new URL(at).host} cannot be reached, or does not let players in from this page.` : 'The server cannot be reached.'); });
	const what = await answer.json();
	if (!answer.ok)
		throw new Error(what.error ?? 'The server did not answer.');
	return what;
}
const trying = (work, tell = said) => async event => {
	event?.preventDefault();
	const button = event?.submitter ?? event?.currentTarget;
	if (button) button.disabled = true;
	tell.textContent = '';
	try { await work(); } catch (e) { tell.textContent = e.message; }
	if (button) button.disabled = false;
};
const element = (tag, text, name = '') => Object.assign(document.createElement(tag), { textContent: text, className: name });
const button = (text, work, name = '') => { const b = element('button', text, name); b.type = 'button'; b.onclick = trying(work); return b; };
const modOf = game => mods.find(m => m.name === game.settings.Mod);

async function play(game) {
	said.textContent = 'The game is getting ready…';
	await ask(`api/games/${game.id}/enter`, {});
	const link = new URL(`play/${game.id}`, at ? at + '/' : location.href), mod = modOf(game);
	link.protocol = link.protocol.replace('http', 'ws');
	link.search = link.hash = '';
	const args = ['--civ4', '/civ4', '--python-home', '/python', '--play', '--relay', link.href, ...(mod.name ? ['--mod', '/mods/' + mod.name] : [])];
	location.href = `${mod.page}openciv4.html?` + new URLSearchParams(args.map(a => ['arg', a]));
}

async function take(game, number, before) {
	const f = sit.elements, civs = game.started ? [] : await ask(`api/games/${game.id}/leaders`) ?? [];
	sit.querySelector('h2').textContent = game.settings.Name;
	sit.querySelector('p').textContent = '';
	f.Name.value = before?.name || me.name;
	f.Password.value = '';
	f.Password.parentElement.hidden = !game.locked;
	f.Leader.parentElement.hidden = game.started;
	f.Leader.replaceChildren(new Option('By chance', ''), ...civs.map(c => {
		const group = document.createElement('optgroup');
		group.label = c.name;
		group.append(...c.leaders.map(l => new Option(l.name, `${c.type}/${l.type}`)));
		return group;
	}));
	f.Leader.value = before?.civ ? `${before.civ}/${before.leader}` : '';
	sit.onsubmit = event => {
		if (event.submitter?.value !== 'sit')
			return;
		trying(async () => {
			const [Civ = '', Leader = ''] = f.Leader.value.split('/');
			await ask(`api/games/${game.id}/sit`, { Seat: number, Name: f.Name.value, Password: f.Password.value, Civ, Leader });
			me.name = f.Name.value;
			sitting.close();
			await show();
		}, sit.querySelector('p'))(event);
	};
	sitting.showModal();
}

function card(game) {
	const host = game.runs;
	const box = element('section', '', 'game'), mod = modOf(game), s = game.settings, live = game.status?.seats ?? [];
	const mine = game.seats.findIndex(p => p.mine), free = game.seats.filter(p => !p.taken).length;
	box.append(element('h2', (game.locked ? '🔒 ' : '') + s.Name));
	const facts = [mod?.label ?? s.Mod, s.Map.replaceAll('_', ' '), game.size, game.speed, game.difficulty, `${s.Civs} civilizations`,
		game.status ? `turn ${game.status.turn}` : game.started ? 'started' : 'waiting for players'];
	box.append(element('p', facts.filter(Boolean).join(' · ')));
	game.seats.forEach((seat, i) => {
		const row = element('div', '', 'seat' + (seat.mine ? ' mine' : '')), nav = document.createElement('nav'), now = live[i];
		const here = game.running && now?.state === 'here';
		row.append(element(seat.taken ? 'b' : 'span', seat.taken ? (seat.name || 'A player') + (seat.mine ? ' (you)' : '') : 'Free seat'),
			element('span', now ? `${now.leader}, ${now.civ}` : seat.plays || (game.started ? '' : 'Leader by chance')),
			element('span', here ? 'here' : !seat.taken ? (game.started ? 'computer plays' : '') : game.started ? (game.running && now?.state === 'ai' ? 'computer plays' : 'away') : 'ready'), nav);
		if (me && !seat.taken && (mine < 0 || !game.started))
			nav.append(button(mine < 0 ? 'Take' : 'Move here', () => take(game, i, mine < 0 ? null : game.seats[mine]), 'small'));
		if (seat.mine && !game.started)
			nav.append(button('Change', () => take(game, i, seat), 'small'));
		if (seat.taken && (seat.mine || host))
			nav.append(button(seat.mine ? 'Leave' : 'Free it', async () => {
				if (!game.started || confirm(seat.mine ? 'Leave your seat? The computer plays on, and somebody else can take it.' : `Free ${seat.name}'s seat? Somebody else can take it then.`)) {
					await ask(`api/games/${game.id}/stand`, { Seat: i });
					await show();
				}
			}, 'small'));
		box.append(row);
	});
	const nav = document.createElement('nav');
	if (mine >= 0 && (game.started || !free))
		nav.append(mod ? button('Play', () => play(game), 'main') : element('span', 'This page does not have the game\'s mod in the server\'s version. Play it on the server\'s own page.'));
	if (host) {
		if (!game.started && free && free < game.seats.length)
			nav.append(button('Start now, the computer plays the free seats', async () => { await ask(`api/games/${game.id}/start`, {}); await show(); }));
		nav.append(button('Copy link', () => navigator.clipboard.writeText(new URL('?' + new URLSearchParams({ ...(at && { server: at }), game: game.id }), location.origin).href), 'small'),
			button('Referee…', async () => {
				if (!confirm('A referee hosts the game without playing. It is a program on somebody\'s computer. This makes its link; a link made before ends.')) return;
				const link = await ask(`api/games/${game.id}/referee`, {});
				if (!/^https?:\/\/[a-z0-9.:-]+\/#referee=[A-Z0-9]+\.[A-Z0-9]+$/i.test(link)) // (it goes into a command line)
					throw new Error('The server\'s answer is no referee\'s link.');
				prompt('Start it with this (once the game has started):', `node referee.mjs '${link}' --civ4 '…'${s.Mod && ' --mods \'…\''}`);
			}, 'small'),
			button('Delete', async () => { if (confirm(`Delete “${s.Name}” for everyone, with its save?`)) { await ask(`api/games/${game.id}/end`, {}); await show(); } }, 'small'));
	}
	if (nav.children.length)
		box.append(nav);
	return box;
}

async function show() {
	const all = await ask('api/games' + (only ? `?game=${encodeURIComponent(only)}` : '')), now = JSON.stringify(all);
	if (now === shown)
		return; // (nothing new: a button about to be pressed stays where it is)
	shown = now;
	const games = all.games.filter(g => !only || g.id === only), mine = games.filter(g => g.made || g.seats.some(p => p.mine)), others = games.filter(g => !mine.includes(g));
	list.replaceChildren(...mine.length && others.length ? [element('h3', 'My games'), ...mine.map(card), element('h3', 'Other games'), ...others.map(card)] : games.map(card));
	if (!games.length)
		list.textContent = only ? 'This game is not here any more.' : 'No games yet.';
	if (me?.creates === 'yes' && mods.length && make.hidden) {
		form.elements.Mod.append(...mods.map(m => new Option(m.label, m.name)));
		make.hidden = false;

	}
}

// What a game can be made with, a mod's or the plain game's own: said by the player's copy of it, in the page a game is played in.
const words = 'server-lists ';
let asked = null; // (the frame it runs in)
async function listsOf(mod) {
	const kept = sessionStorage.getItem(words + mod.name);
	if (kept)
		return JSON.parse(kept);
	asked?.remove();
	const args = ['--civ4', '/civ4', '--python-home', '/python', '--server-lists', ...(mod.name ? ['--mod', '/mods/' + mod.name] : [])];
	const frame = asked = Object.assign(document.createElement('iframe'), { title: 'Your game', src: `${mod.page}openciv4.html?` + new URLSearchParams(args.map(a => ['arg', a])) });
	$('reading').after(frame);
	const text = await new Promise(done => {
		const hear = e => {
			if (e.source === frame.contentWindow && e.origin === location.origin && typeof e.data === 'string' && e.data.startsWith(words)) {
				removeEventListener('message', hear);
				done(e.data.slice(words.length));
			}
		};
		addEventListener('message', hear);
	});
	frame.remove();
	const now = JSON.parse(text);
	now.maps = now.maps.filter(m => m !== 'aDebugMap');
	sessionStorage.setItem(words + mod.name, JSON.stringify(now));
	return now;
}

async function fill() {
	const f = form.elements, mod = mods.find(m => m.name === f.Mod.value), send = form.querySelector('button');
	send.disabled = !(lists = null);
	$('reading').hidden = false;
	const l = await listsOf(mod);
	if (f.Mod.value !== mod.name)
		return; // (another was chosen meanwhile)
	lists = l;
	$('reading').hidden = true;
	send.disabled = false;
	const put = (field, items, first) => {
		const before = field.value;
		field.replaceChildren(...items.map(([value, name]) => new Option(name, value)));
		field.value = items.some(([v]) => v === before) ? before : first;
	};
	const pairs = items => items.map(i => [i.type, i.name]);
	put(f.Map, l.maps.map(m => [m, m.replaceAll('_', ' ')]), 'Continents');
	put(f.Size, pairs(l.sizes), 'WORLDSIZE_SMALL');
	put(f.Speed, pairs(l.speeds), 'GAMESPEED_NORMAL');
	put(f.Difficulty, pairs(l.difficulties), 'HANDICAP_NOBLE');
	put(f.Timer, [['-1', 'no limit'], ...l.timers.map((t, i) => [String(i), t.name])], '-1');
}
form.elements.Mod.onchange = fill;
make.ontoggle = () => { if (make.open && !lists) fill(); };

form.onsubmit = trying(async () => {
	const f = form.elements, in_ = { Hidden: f.Hidden.checked, Referee: f.Referee.checked, Through: f.Through.checked, Lists: lists };
	for (const name of ['Name', 'Password', 'Mod', 'Map', 'Size', 'Speed', 'Difficulty'])
		in_[name] = f[name].value;
	for (const name of ['Seats', 'Civs', 'Timer', 'Wait'])
		in_[name] = Number(f[name].value);
	await ask('api/games', in_);
	f.Name.value = f.Password.value = '';
	make.open = false;
	await show();
});

const problems = {
	steam: 'Steam did not confirm who you are. Try again.',
	discord: 'Discord did not confirm who you are. Try again. If it stays like this, whoever runs this server has to look at its Discord settings.',
	cancelled: 'You did not sign in.', again: 'Signing in took too long or began in another tab. Try again.', blocked: 'You are blocked on this server.',
	taken: 'That account already belongs to another player here.', setup: 'This server is still being set up. Only its setup link lets you in now.',
};
const link = (text, href, name = '') => Object.assign(element('a', text, 'button ' + name), { href });
const base64url = bytes => btoa(String.fromCharCode(...new Uint8Array(bytes))).replace(/[+/=]/g, c => ({ '+': '-', '/': '_', '=': '' })[c]);
function door(service, text, name, add) {
	const to = link(text, `${at && at + '/'}signin/${service}?` + new URLSearchParams({ ...(only && { game: only }), ...(add && { add: 1 }) }), name);
	if (at)
		to.onclick = trying(async () => { // (back comes a code, which is worth nothing without the verifier kept here)
			const verifier = base64url(crypto.getRandomValues(new Uint8Array(32)));
			const challenge = base64url(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(`${verifier} ${at}`)));
			sessionStorage.setItem('oc4-journey', JSON.stringify({ at, verifier, search: location.search }));
			location.href = `${at}/signin/${service}?` + new URLSearchParams({ page: location.origin, challenge });
		});
	return to;
}

// The servers of a page for many.
const added = () => JSON.parse(localStorage.getItem('oc4-servers') ?? '[]');
function serverAt(text) { // as it is kept, or '' if it is no address
	try {
		const url = new URL(text.includes('://') ? text : 'https://' + text);
		return url.protocol === 'https:' || url.protocol === 'http:' && url.hostname === 'localhost' ? url.origin : '';
	} catch {
		return '';
	}
}
function goTo(server) {
	localStorage.setItem('oc4-server', server);
	location.href = location.pathname;
}
function add(server) {
	localStorage.setItem('oc4-servers', JSON.stringify([...new Set([...added(), server])]));
	goTo(server);
}
async function whichServer() {
	const first = await fetch('servers.json').then(a => a.json());
	if (first.includes(''))
		return true;
	const all = [...new Set([...first, ...added()])], journey = JSON.parse(sessionStorage.getItem('oc4-journey') ?? 'null'), hash = new URLSearchParams(location.hash.slice(1));
	sessionStorage.removeItem('oc4-journey');
	if (journey && hash.has('server')) {
		at = journey.at;
		if (hash.get('server') !== at) { // (a server must not get the code of another)
			history.replaceState(null, '', location.pathname);
			throw new Error(`You went to ${new URL(at).host} to sign in, but another server answered. Nothing was sent to it.`);
		}
		if (journey.search)
			history.replaceState(null, '', location.pathname + journey.search + location.hash);
		if (hash.has('code'))
			localStorage.setItem(keyAt(at), await ask('api/key', { Code: hash.get('code'), Verifier: journey.verifier }));
		if (journey.search) { // (the game a link led to)
			location.replace(location.pathname + journey.search);
			return false;
		}
	}
	const wanted = new URLSearchParams(location.search).get('server');
	at = wanted ? serverAt(wanted) : at || localStorage.getItem('oc4-server') || all[0];
	if (!at || !all.includes(at)) {
		if (wanted && at && confirm(`This link leads to the server ${new URL(at).host}, which you have not used before. Only go there if you know who sent it. Go there?`)) {
			localStorage.setItem('oc4-servers', JSON.stringify([...added(), at]));
			all.push(at);
		} else
			at = all[0];
	}
	localStorage.setItem('oc4-server', at);
	$('menu').href = './';
	$('servers').querySelector('div').replaceChildren(...all.map(s => {
		const one = button(new URL(s).host, () => goTo(s));
		if (s === at)
			one.setAttribute('aria-current', 'true');
		return one;
	}));
	$('servers').querySelector('nav').append(button('Add a server…', async () => {
		const text = prompt('The server\'s address, like games.example.com');
		if (!text) return;
		const server = serverAt(text.trim());
		if (!server) throw new Error('A server\'s address is like games.example.com');
		add(server);
	}, 'small'), ...(added().includes(at) ? [button('Forget it', async () => {
		await ask('api/signout', {}).catch(() => {});
		localStorage.removeItem(keyAt(at));
		localStorage.setItem('oc4-servers', JSON.stringify(added().filter(s => s !== at)));
		goTo(first[0]);
	}, 'small')] : []), link('Its own page', at + '/', 'small'));
	$('servers').hidden = false;
	return true;
}
// A page for many servers brings its own mods, and plays with those the server has too.
async function modsOf() {
	const theirs = await ask('api/mods');
	if (!at)
		return theirs;
	const packs = await fetch('packs/packs.json').then(a => a.ok ? a.json() : { mods: [] });
	return [{ name: '', label: 'Beyond the Sword', page: '' }, ...packs.mods].filter(m => theirs.some(t => t.name === m.name && (!t.sum || !m.sum || t.sum === m.sum)));
}

// Blue Marble, for the page of the game (tools/wasm/mods.js): a large download, so only for those who want it.
async function pictures() {
	const art = (await fetch('packs/packs.json').then(a => a.ok ? a.json() : {}).catch(() => ({}))).art, tick = $('art').querySelector('input');
	if (!art?.parts)
		return;
	tick.checked = localStorage.getItem('oc4Art') === '1';
	tick.onchange = () => localStorage.setItem('oc4Art', tick.checked ? '1' : '');
	$('art').querySelector('span').textContent = `Play with Blue Marble's pictures (${Math.round(art.size / 1e6)} MB the first time). Its parts are turned on and off in the game, in Options (Ctrl+O).`;
	$('art').hidden = false;
}

function people(about) {
	me = about.me ?? null;
	const services = about.discord ? ['steam', 'discord'] : ['steam'], names = { steam: 'Steam', discord: 'Discord' };
	const doors = () => services.map(s => {
		const way = door(s, `Sign in through ${names[s]}`, '');
		if (s === 'steam') { // (Steam's own picture, as it asks of sites)
			way.className = 'picture';
			way.replaceChildren(Object.assign(new Image(180, 35), { src: 'steam.png', alt: way.textContent }));
		}
		return way;
	});
	$('who').replaceChildren(...me ? [element('span', me.name ? `Signed in as ${me.name}` : 'Signed in'), ...services.filter(s => !at && !me[s]).map(s => door(s, `Add ${names[s]}`, 'small', true)),
		...(me.admin ? [link(me.asking ? `Administration (${me.asking} asking)` : 'Administration', 'admin.html', 'small')] : []), button('Sign out', async () => { await ask('api/signout', {}); localStorage.removeItem(keyAt(at)); location.reload(); }, 'small')] : []);
	$('setup').hidden = !about.setup || !!me?.admin;
	$('run').hidden = $('discord').hidden = !!me?.admin;
	$('first').replaceChildren(...me?.admin ? [] : doors());
	$('back').textContent = about.back ?? '';
	$('discord').querySelector('input').value = about.discordID ?? '';
	$('called').hidden = !me || !!me.name;
	const may = $('may');
	may.hidden = !me || !['ask', 'asked'].includes(me.creates);
	may.querySelector('p').textContent = me?.creates === 'asked' ? 'You have asked to make games. An administrator will look at it.' : 'You can join games. To make your own, ask an administrator of this server.';
	may.querySelector('nav').replaceChildren(...me?.creates === 'ask' ? [button('Ask to make games', async () => { await ask('api/ask', {}); await again(); })] : []);
	const enter = $('enter');
	enter.hidden = !!me || about.setup;
	$('why').textContent = about.ready ? 'Sign in to join a game or make your own. This server gets your player number there, and your name from Discord. Never your password or e-mail.' : 'This server is still being set up. Come back later.';
	enter.querySelector('nav').replaceChildren(...about.ready ? doors() : []);
}

async function again() {
	about = await ask('api/me');
	people(about);
	shown = '';
	await show();
}
$('called').querySelector('form').onsubmit = trying(async () => {
	await ask('api/name', { Name: $('called').querySelector('input').value });
	await again();
});

$('discord').querySelector('form').onsubmit = trying(async () => {
	await ask('api/discord', { ID: $('discord').querySelector('input').value });
	people(await ask('api/me'));
	said.textContent = 'Saved.';
});

trying(async () => {
	try {
		if (!await whichServer())
			return;
	} catch (e) {
		said.textContent = e.message;
		return;
	}
	const hash = new URLSearchParams(location.hash.slice(1)), key = hash.get('setup'), problem = problems[hash.get('problem')];
	if (location.hash)
		history.replaceState(null, '', location.pathname + location.search); // (the key does not stay in the address)
	let trouble = problem ?? '';
	if (key && !at)
		await ask('api/setup', { Key: key }).catch(e => trouble = e.message);
	let all;
	[about, all] = await Promise.all([ask('api/me'), modsOf()]);
	if (at && about.speaks !== SPEAKS)
		throw new Error('This server is of another version than this page. Use the server\'s own page.');
	begun = true;
	mods = all;
	pictures();
	people(about);
	await show();
	said.textContent = trouble;
})();
setInterval(() => { if (!document.hidden && begun) show().catch(() => {}); }, 3000);
setInterval(() => { if (!document.hidden && me && me.creates !== 'yes') ask('api/me').then(now => { if (now.me?.creates !== me.creates) again(); }).catch(() => {}); }, 15000);
