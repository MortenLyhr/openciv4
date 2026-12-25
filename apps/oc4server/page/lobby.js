const said = document.getElementById('said'), list = document.getElementById('games'), make = document.getElementById('make'), form = make.querySelector('form');
const only = new URLSearchParams(location.search).get('game');
const words = name => name.replaceAll('_', ' ').replace(/^(.)(.*)$/, (_, a, b) => a + (b === b.toUpperCase() ? b.toLowerCase() : b));

async function ask(path, body) {
	const answer = await fetch(path, body === undefined ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
	const what = await answer.json();
	if (!answer.ok)
		throw new Error(what.error ?? 'The server did not answer.');
	return what;
}
const trying = work => async event => {
	event?.preventDefault();
	const button = event?.submitter ?? event?.target;
	if (button) button.disabled = true;
	said.textContent = '';
	try { await work(); } catch (e) { said.textContent = e.message; }
	if (button) button.disabled = false;
};

async function join(game) {
	let Password = '';
	if (game.locked && (Password = prompt(`The password of “${game.name}”`)) === null)
		return;
	said.textContent = 'The game is getting ready…';
	await ask(`api/games/${game.id}/enter`, { Password });
	const link = new URL(`play/${game.id}`, location.href);
	link.protocol = link.protocol.replace('http', 'ws');
	link.search = link.hash = '';
	const args = ['--civ4', '/civ4', '--python-home', '/python', '--play', '--join', link.href];
	location.href = 'openciv4.html?' + new URLSearchParams(args.map(a => ['arg', a]));
}

function card(game, host) {
	const box = document.createElement('div'), nav = document.createElement('nav'), seats = game.status?.seats ?? [];
	const line = (tag, text) => { const e = document.createElement(tag); e.textContent = text; return e; };
	const add = (...what) => { const d = document.createElement('div'); d.append(...what); box.append(d); };
	const button = (text, work, small) => { const b = line('button', text); b.className = small ? 'small' : ''; b.onclick = trying(work); nav.append(b); };
	box.className = 'game';
	const here = seats.filter(s => s.state === 'here').length;
	add(line('strong', (game.locked ? '🔒 ' : '') + game.name));
	add(line('span', `${words(game.map)}, ${words(game.size)}, ${words(game.speed)}` + (game.status ? ` · turn ${game.status.turn}` : ' · not started yet') + ` · ${here} of ${game.seats} players here`));
	if (seats.length)
		add(line('span', seats.map(s => `${s.leader} (${s.civ}): ${{ here: 'here', free: 'free', ai: 'the computer plays' }[s.state]}`).join(' · ')));
	button('Join', () => join(game));
	if (host) {
		button('Copy link', () => navigator.clipboard.writeText(new URL(`?game=${game.id}`, location.origin).href), true);
		button('End', async () => { if (confirm(`End “${game.name}” for everyone? Its save stays on the server.`)) { await ask(`api/games/${game.id}/end`, {}); await show(); } }, true);
	}
	box.append(nav);
	return box;
}

async function show() {
	const all = await ask('api/games' + (only ? `?game=${encodeURIComponent(only)}` : ''));
	list.replaceChildren(...all.games.filter(g => !only || g.id === only).map(g => card(g, all.host)));
	if (!list.children.length)
		list.textContent = only ? 'This game is not here any more.' : 'No games yet.';
	if (all.host && make.hidden) {
		for (const [name, values, first] of [['Map', all.maps, 'Continents'], ['Size', all.sizes, 'SMALL'], ['Speed', all.speeds, 'NORMAL']])
			form.elements[name].append(...values.map(v => new Option(words(v), v, v === first, v === first)));
		make.hidden = false;
	}
}

form.onsubmit = trying(async () => {
	const f = form.elements;
	await ask('api/games', { Name: f.Name.value, Password: f.Password.value, Seats: Number(f.Seats.value), Map: f.Map.value, Size: f.Size.value, Speed: f.Speed.value, Hidden: f.Hidden.checked });
	form.reset();
	await show();
});

trying(async () => {
	const key = new URLSearchParams(location.hash.slice(1)).get('host');
	if (key) {
		history.replaceState(null, '', location.pathname + location.search); // (the key does not stay in the address)
		await ask('api/host', { Key: key });
	}
	await show();
})();
setInterval(() => { if (!document.hidden) show().catch(() => {}); }, 3000);
