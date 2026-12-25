const $ = id => document.getElementById(id);
const said = $('said'), list = $('games'), make = $('make'), form = make.querySelector('form'), sitting = $('sit'), sit = sitting.querySelector('form');
const only = new URLSearchParams(location.search).get('game');
let mods = [], shown = '';

async function ask(path, body) {
	const answer = await fetch(path, body === undefined ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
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
const nameOf = (items, type) => items?.find(i => i.type === type)?.name ?? '';
const leaderOf = (mod, seat) => { const civ = mod?.lists.civs.find(c => c.type === seat.civ); return civ ? `${nameOf(civ.leaders, seat.leader)}, ${civ.name}` : 'Leader by chance'; };

async function play(game) {
	said.textContent = 'The game is getting ready…';
	await ask(`api/games/${game.id}/enter`, {});
	const link = new URL(`play/${game.id}`, location.href), mod = modOf(game);
	link.protocol = link.protocol.replace('http', 'ws');
	link.search = link.hash = '';
	const args = ['--civ4', '/civ4', '--python-home', '/python', '--play', '--join', link.href, ...(mod.name ? ['--mod', '/mods/' + mod.name] : [])];
	location.href = `${mod.page}openciv4.html?` + new URLSearchParams(args.map(a => ['arg', a]));
}

function take(game, number, before) {
	const f = sit.elements, civs = modOf(game)?.lists.civs ?? [];
	sit.querySelector('h2').textContent = game.settings.Name;
	sit.querySelector('p').textContent = '';
	f.Name.value = before?.name || localStorage.getItem('oc4Name') || '';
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
			localStorage.setItem('oc4Name', f.Name.value);
			sitting.close();
			await show();
		}, sit.querySelector('p'))(event);
	};
	sitting.showModal();
}

function card(game, host) {
	const box = element('section', '', 'game'), mod = modOf(game), s = game.settings, l = mod?.lists, live = game.status?.seats ?? [];
	const mine = game.seats.findIndex(p => p.mine), free = game.seats.filter(p => !p.taken).length;
	box.append(element('h2', (game.locked ? '🔒 ' : '') + s.Name));
	const facts = [mod?.label ?? s.Mod, s.Map.replaceAll('_', ' '), nameOf(l?.sizes, s.Size), nameOf(l?.speeds, s.Speed), nameOf(l?.difficulties, s.Difficulty), `${s.Civs} civilizations`,
		game.status ? `turn ${game.status.turn}` : game.started ? 'started' : 'waiting for players'];
	box.append(element('p', facts.join(' · ')));
	game.seats.forEach((seat, i) => {
		const row = element('div', '', 'seat' + (seat.mine ? ' mine' : '')), nav = document.createElement('nav'), now = live[i];
		const here = game.running && now?.state === 'here';
		row.append(element(seat.taken ? 'b' : 'span', seat.taken ? seat.name + (seat.mine ? ' (you)' : '') : 'Free seat'),
			element('span', now ? `${now.leader}, ${now.civ}` : leaderOf(mod, seat)),
			element('span', here ? 'here' : !seat.taken ? (game.started ? 'computer plays' : '') : game.started ? (game.running && now?.state === 'ai' ? 'computer plays' : 'away') : 'ready'), nav);
		if (!seat.taken && (mine < 0 || !game.started))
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
		nav.append(button('Play', () => play(game), 'main'));
	if (host) {
		if (!game.started && free && free < game.seats.length)
			nav.append(button('Start now, the computer plays the free seats', async () => { await ask(`api/games/${game.id}/start`, {}); await show(); }));
		nav.append(button('Copy link', () => navigator.clipboard.writeText(new URL(`?game=${game.id}`, location.origin).href), 'small'),
			button('End', async () => { if (confirm(`End “${s.Name}” for everyone? Its save stays on the server.`)) { await ask(`api/games/${game.id}/end`, {}); await show(); } }, 'small'));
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
	list.replaceChildren(...all.games.filter(g => !only || g.id === only).map(g => card(g, all.host)));
	if (!list.children.length)
		list.textContent = only ? 'This game is not here any more.' : 'No games yet.';
	if (all.host && make.hidden) {
		form.elements.Mod.append(...mods.map(m => new Option(m.label, m.name)));
		fill();
		make.hidden = false;
		make.open = !all.games.length;
	}
}

// (each mod has its own lists)
function fill() {
	const f = form.elements, l = mods.find(m => m.name === f.Mod.value).lists;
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

form.onsubmit = trying(async () => {
	const f = form.elements, in_ = { Hidden: f.Hidden.checked };
	for (const name of ['Name', 'Password', 'Mod', 'Map', 'Size', 'Speed', 'Difficulty'])
		in_[name] = f[name].value;
	for (const name of ['Seats', 'Civs', 'Timer', 'Wait'])
		in_[name] = Number(f[name].value);
	await ask('api/games', in_);
	f.Name.value = f.Password.value = '';
	make.open = false;
	await show();
});

trying(async () => {
	const key = new URLSearchParams(location.hash.slice(1)).get('host');
	if (key) {
		history.replaceState(null, '', location.pathname + location.search); // (the key does not stay in the address)
		await ask('api/host', { Key: key });
	}
	mods = await ask('api/mods');
	await show();
})();
setInterval(() => { if (!document.hidden) show().catch(() => {}); }, 3000);
