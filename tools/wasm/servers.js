// In the browser: the servers, for the game's own screens (apps/oc4core/python/oc4lobby.py). Everything a player sees is drawn in the
// game; this speaks to the servers' API (apps/oc4server/main.go) and to nobody else. Signing in is Steam's or Discord's own page, in a
// window of its own beside the game (signed-in.html takes what it brings back).
//
// The screens send orders, {n, do, ...}, and get all there is to show, {...}, each time it has changed.
const oc4Servers = {
	first: null,  // servers.json
	at: '',
	about: null,  // api/v1/me
	games: null,
	state: 'none', // none, asking, trouble, out (not signed in), in
	why: '',
	done: null,   // {n, ok, what}: how the last order ended
	play: '',     // a game to go into now: its link and the key
	told: '',
	heard: -1e9,  // when the screens last asked
	orders: Promise.resolve(),
	known: {},    // who the key of the server used last belongs to: {key, me, asked} (who)
	ready: {},    // the ways to sign in, made before they are chosen: a window opens only right at a click
	away: 0,      // since when the server has not answered (0: it answers)

	keyAt: at => 'oc4-key ' + at,
	// Direct links to the host's page in a game: the player's own choice, on until they say no. The lobby is told with the link to a game.
	direct: () => localStorage.getItem('oc4-direct') !== '0',
	chose({ direct }) {
		if (typeof direct === 'boolean')
			localStorage.setItem('oc4-direct', direct ? '1' : '0');
	},
	host: at => new URL(at).host,
	key() { return localStorage.getItem(this.keyAt(this.at)); },
	added: () => JSON.parse(localStorage.getItem('oc4-servers') ?? '[]'),
	all() { return [...new Set([...this.first ?? [], ...this.added()])]; },
	// A game's link was followed (start.js).
	invite() {
		const { server, game } = JSON.parse(sessionStorage.getItem('oc4-invite') ?? '{}'), at = server ? this.address(server) : this.first?.[0];
		return at && game ? { at, game } : null;
	},

	// As an address is kept, or '' if it is none.
	address(text) {
		try {
			const url = new URL(text.includes('://') ? text : 'https://' + text);
			return url.protocol === 'https:' || url.protocol === 'http:' && url.hostname === 'localhost' ? url.origin : '';
		} catch {
			return '';
		}
	},

	// A server that is away for a moment (an update of it, as a rule: a few seconds) is asked again by itself, `tries` times in all.
	// What makes a game is not sent twice, unless it is sure that the first did not arrive.
	async ask(path, body, tries = 4) {
		const at = this.at, key = this.key(), headers = key ? { Authorization: 'Bearer ' + key } : {};
		if (body !== undefined)
			headers['Content-Type'] = 'application/json';
		let answer;
		for (let n = 1; ; n++) {
			answer = await fetch(`${at}/${path}`, body === undefined ? { headers } : { method: 'POST', headers, body: JSON.stringify(body) }).catch(() => null);
			if (at !== this.at)
				throw new Error('You went to another server.');
			if (answer && ![502, 503, 504, 520, 521, 522, 523, 524, 530].includes(answer.status)) // (those: what stands before the server says it is away)
				break;
			this.away ||= Date.now();
			if (n >= tries || !answer && body !== undefined && path === 'api/v1/games')
				throw new Error(answer ? `${this.host(at)} does not answer. It may be being updated: try again in a moment.`
					: `${this.host(at)} cannot be reached, or does not let players in from this page.`);
			await new Promise(r => setTimeout(r, 1500));
		}
		this.away = 0;
		const what = await answer.json().catch(() => ({}));
		if (at !== this.at)
			throw new Error('You went to another server.');
		if (!answer.ok)
			throw new Error(what.error ?? (answer.status === 404 ? `${this.host(at)} is no server of this version of OpenCiv4.` : 'The server did not answer.'));
		return what;
	},

	async go(at) {
		this.at = at;
		this.away = 0;
		this.about = this.games = null;
		this.state = at ? 'asking' : 'none';
		this.why = '';
		if (!at)
			return;
		try {
			const about = await this.ask('api/v1/me').catch(async e => {
				const { versions } = await this.ask('api', undefined, 1).catch(() => ({})); // (another version than this page's)
				throw versions && !versions.includes(1) ? new Error('This server is newer than this page. Load the page again.') : e;
			});
			this.about = about;
			if (about.me) {
				localStorage.setItem('oc4-server', at);
				await this.look(); // (first: who is 'in' has the list of games, or the game of an invite seemed to be gone)
			} else
				await this.prepare();
			this.state = about.me ? 'in' : 'out';
		} catch (e) {
			if (this.at === at) {
				this.state = 'trouble';
				this.why = e.message;
			}
		}
	},
	async look(tries) {
		const invite = this.invite(), games = (await this.ask('api/v1/games', undefined, tries)).games;
		if (invite?.game && invite.at === this.at && !games.some(g => g.id === invite.game)) // (not in the list: only for who has the link)
			games.push(...(await this.ask('api/v1/games?game=' + encodeURIComponent(invite.game))).games.filter(g => g.id === invite.game));
		if (!parent.oc4Page.site)
			await parent.oc4Page.look();
		this.games = games.map(g => ({ ...g, playable: !!this.fits(g), version: this.fits(g)?.version ?? g.settings.Version ?? '', update: this.next(g), back: this.before(g) }));
	},

	// The mods are the page's own: a server has none, it only knows what a game is played with (the same files, or the game would differ).
	// (alone: not offered. With AdvCiv's core only who gives an order is checked, not whether the rules allow it.)
	mods() { return [{ name: '', label: 'Beyond the Sword', sum: '', page: '' }, ...(oc4Mods.packs?.mods ?? []).filter(m => !m.alone)]; },
	// The programs on the site, the newest first (tools/server/page.mjs); without versions there is this one.
	programs() {
		const page = parent.oc4Page;
		return page.site?.programs ?? page.versions?.programs ?? [{ version: page.version, packs: oc4Mods.packs }];
	},
	// The one a game is played with: the newest with its rules and its mod's files. The marks decide, not the number, so a game goes on with 1.0.1 that was
	// begun with 1.0.0 if both play alike. (A game made before games knew their rules: those of 0.9.0 and 0.9.1, which all of them were played with.)
	fits({ settings: s }) {
		const mod = p => !s.Mod || p.packs?.mods.some(m => m.name === s.Mod && (m.sum ?? '') === s.ModSum), of = rules => this.programs().find(p => (!rules || !p.rules || p.rules === rules) && mod(p));
		return s.Rules ? of(s.Rules) : of('203f74d93e9740b6') ?? of('');
	},
	// The version a game can be updated to: the newest, if this is its page and the game plays by other rules or files. `why` not: its mod has other
	// units, buildings and so on there, so the game's save could not be read. (g.updates: the server can do it, and whether this player may.)
	next(g) {
		const s = g.settings, page = parent.oc4Page, [to] = this.programs(), modOf = p => p.packs?.mods.find(m => m.name === s.Mod);
		if (g.updates === undefined || !to?.rules || to.version !== page.own || this.fits(g) === to || page.above(s.Version || '0', page.own))
			return null;
		const mod = s.Mod ? modOf(to) : {}, was = this.programs().map(modOf).find(m => m && (m.sum ?? '') === s.ModSum);
		const reads = mod && (!s.Mod || (mod.sum ?? '') === s.ModSum || !!mod.types && mod.types === was?.types && !mod.page === !was.page);
		return { to: to.version, may: g.updates && !!reads, why: reads ? '' : 'mod' };
	},
	// What a game was before its last update, if that version is still here (its save is on the server).
	before({ settings: s, updates }) {
		const fit = s.Before && this.fits({ settings: { ...s, ...s.Before } });
		return fit ? { to: s.Before.Version || fit.version, turn: s.Before.Turn, may: !!updates } : null;
	},
	loaded() {
		const args = Module['arguments'], i = args.indexOf('--mod');
		return i < 0 ? '' : args[i + 1].replace(/^\/mods\//, '');
	},

	async prepare(add) { // (back comes a code, which is worth nothing without the verifier kept here)
		const base64url = bytes => btoa(String.fromCharCode(...new Uint8Array(bytes))).replace(/[+/=]/g, c => ({ '+': '-', '/': '_', '=': '' })[c]);
		const at = this.at, verifier = base64url(crypto.getRandomValues(new Uint8Array(32)));
		const challenge = base64url(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(`${verifier} ${at}`)));
		this.ready = { at, verifier, query: new URLSearchParams({ page: location.origin, challenge, ...(add && { add: 1 }) }) };
	},
	signIn(service) { // (at once, or the browser takes the window for an advertisement)
		if (this.ready.at !== this.at)
			throw new Error('One moment, then try again.');
		localStorage.setItem('oc4-journey', JSON.stringify({ at: this.at, verifier: this.ready.verifier }));
		const size = [Math.min(980, screen.availWidth), Math.min(820, screen.availHeight)];
		if (!open(`${this.at}/api/v1/signin/${service}?${this.ready.query}`, 'oc4-signin', `popup,width=${size[0]},height=${size[1]},left=${(screen.availWidth - size[0]) / 2},top=${(screen.availHeight - size[1]) / 2}`))
			throw new Error('Your browser stopped the sign-in window. Allow windows for this page, by its address, and try again.');
	},

	// What the screens can order. What it returns, or why it did not go, comes back with its number.
	ways: {
		open() { // (the screens are up)
			const invite = this.invite(), last = localStorage.getItem('oc4-server');
			if (invite?.at && this.all().includes(invite.at))
				return this.go(invite.at);
			if (!this.at && last && this.all().includes(last) && localStorage.getItem(this.keyAt(last)))
				return this.go(last);
		},
		server({ at }) { return this.go(at); },
		again() { return this.go(this.at); },
		async add({ text }) {
			const at = this.address(text.trim());
			if (!at)
				throw new Error('A server\'s address is like games.example.com');
			localStorage.setItem('oc4-servers', JSON.stringify([...new Set([...this.added(), at])]));
			await this.go(at);
		},
		async forget() {
			const at = this.at;
			await this.ask('api/v1/signout', {}).catch(() => {});
			localStorage.removeItem(this.keyAt(at));
			localStorage.setItem('oc4-servers', JSON.stringify(this.added().filter(s => s !== at)));
			if (localStorage.getItem('oc4-server') === at)
				localStorage.removeItem('oc4-server');
			await this.go('');
		},
		uninvite() { sessionStorage.removeItem('oc4-invite'); },
		prepare({ add }) { return this.prepare(add); },
		async signout() {
			await this.ask('api/v1/signout', {}).catch(() => {});
			localStorage.removeItem(this.keyAt(this.at));
			await this.go(this.at);
		},
		async deleteaccount() {
			await this.ask('api/v1/forget', {});
			localStorage.removeItem(this.keyAt(this.at));
			await this.go(this.at);
		},
		async name({ name }) { await this.ask('api/v1/name', { Name: name }); await this.go(this.at); },
		async askleave() { await this.ask('api/v1/ask', {}); await this.go(this.at); },
		leaders({ id }) { return this.ask(`api/v1/games/${id}/leaders`); },
		async make(what) {
			this.chose(what);
			const { game } = what, mod = this.mods().find(m => m.name === game.Mod);
			if (!mod) // (one that came with the game, start.js, GAMES, or is marked alone)
				throw new Error(`${game.Mod} is only for games you play alone. Load another mod or none in the main menu.`);
			const id = await this.ask('api/v1/games', { ...game, Mod: mod.name, ModSum: mod.sum ?? '', ModLabel: mod.label, ModCore: !!mod.page, Rules: parent.oc4Page.versions?.rules ?? '', Version: parent.oc4Page.own });
			await this.look();
			return id;
		},
		async sit(what) {
			const { id, seat } = what;
			this.chose(what);
			await this.ask(`api/v1/games/${id}/sit`, seat); this.about.me.name = seat.Name; await this.look();
		},
		async stand({ id, seat }) { await this.ask(`api/v1/games/${id}/stand`, { Seat: seat }); await this.look(); },
		async judge(what) {
			const { id, name, password } = what;
			this.chose(what);
			await this.ask(`api/v1/games/${id}/referee/sit`, { Name: name, Password: password }); this.about.me.name = name; await this.look();
		},
		async accept({ id, name }) { await this.ask(`api/v1/games/${id}/referee/accept`, { Name: name }); await this.look(); },
		async unjudge({ id }) { await this.ask(`api/v1/games/${id}/referee/stand`, {}); await this.look(); },
		// Substitute referees (docs/spectator-plan.md): a place in line, which whoever made a hidden game accepts; standing by, a page that waits.
		async substitute(what) {
			const { id, name, password } = what;
			this.chose(what);
			await this.ask(`api/v1/games/${id}/substitute/sit`, { Name: name, Password: password }); this.about.me.name = name; await this.look();
		},
		async subaccept({ id, name }) { await this.ask(`api/v1/games/${id}/substitute/accept`, { Name: name }); await this.look(); },
		async unsubstitute({ id, name }) { await this.ask(`api/v1/games/${id}/substitute/stand`, { Name: name ?? '' }); await this.look(); },
		async start({ id }) { await this.ask(`api/v1/games/${id}/start`, {}); await this.look(); },
		async end({ id }) { await this.ask(`api/v1/games/${id}/end`, {}); await this.look(); },
		async update({ id }) {
			const g = this.games.find(g => g.id === id), to = this.programs()[0], mod = to.packs?.mods.find(m => m.name === g?.settings.Mod);
			if (!g?.update?.may)
				throw new Error('This game cannot be updated here.');
			await this.ask(`api/v1/games/${id}/update`, { Rules: to.rules, Version: to.version, ModSum: mod?.sum ?? '', ModLabel: mod?.label ?? g.settings.ModLabel, ModCore: !!mod?.page }, 1); // (once: the answer may be lost after it was done)
			await this.look();
		},
		async back({ id }) { await this.ask(`api/v1/games/${id}/back`, {}, 1); await this.look(); },
		async referee({ id }) {
			const link = await this.ask(`api/v1/games/${id}/referee`, {});
			if (!/^https?:\/\/[a-z0-9.:-]+\/#referee=[A-Z0-9]+\.[A-Z0-9]+$/i.test(link)) // (it goes into a command line)
				throw new Error('The server\'s answer is no referee\'s link.');
			const mod = this.games.find(g => g.id === id)?.settings.Mod;
			await navigator.clipboard.writeText(`node referee.mjs '${link}' --civ4 '…'${mod ? ' --mods \'…\'' : ''}`);
		},
		async watch({ id }) { // (docs/spectator-plan.md: no seat and no say; the server links the page only directly to whoever hosts)
			const game = this.games.find(g => g.id === id), fit = game && this.fits(game), mod = game?.settings.Mod, all = this.programs(), own = parent.oc4Page.own;
			if (!fit)
				throw new Error('This page does not have the version this game is played with.');
			if (all.indexOf(fit) < all.findIndex(p => p.version === own))
				throw new Error(`This game is played with OpenCiv4 ${fit.version}. Load the page again, and you have it.`);
			await this.ask(`api/v1/games/${id}/watch`, {});
			const link = `${this.at.replace(/^http/, 'ws')}/api/v1/watch/${id}${game.settings.Edition ? '?edition=' + game.settings.Edition : ''}`;
			await Module['startAgain'](['--play', '--relay', link, ...(mod ? ['--mod', '/mods/' + mod] : []), ...(fit.version === own ? [] : ['--of-version', fit.version])]);
		},
		async standby({ id }) { // (the link only: it shows nothing, and becomes the referee's page if the players choose it)
			const game = this.games.find(g => g.id === id), fit = game && this.fits(game), mod = game?.settings.Mod, all = this.programs(), own = parent.oc4Page.own;
			if (!fit)
				throw new Error('This page does not have the version this game is played with.');
			if (all.indexOf(fit) < all.findIndex(p => p.version === own))
				throw new Error(`This game is played with OpenCiv4 ${fit.version}. Load the page again, and you have it.`);
			await this.ask(`api/v1/games/${id}/standby`, {});
			const link = `${this.at.replace(/^http/, 'ws')}/api/v1/standby/${id}${game.settings.Edition ? '?edition=' + game.settings.Edition : ''}`;
			await Module['startAgain'](['--play', '--relay', link, ...(mod ? ['--mod', '/mods/' + mod] : []), ...(fit.version === own ? [] : ['--of-version', fit.version])]);
		},
		async play({ id }) {
			const game = this.games.find(g => g.id === id), fit = game && this.fits(game), mod = game?.settings.Mod, all = this.programs(), own = parent.oc4Page.own;
			if (!fit)
				throw new Error('This page does not have the version this game is played with.');
			if (all.indexOf(fit) < all.findIndex(p => p.version === own)) // (this page is older than the program: they may not know each other)
				throw new Error(`This game is played with OpenCiv4 ${fit.version}. Load the page again, and you have it.`);
			await this.ask(`api/v1/games/${id}/enter`, {});
			sessionStorage.removeItem('oc4-invite');
			const link = `${this.at.replace(/^http/, 'ws')}/api/v1/play/${id}${game.settings.Edition ? '?edition=' + game.settings.Edition : ''}`;
			if (game.referee?.mine) // (it hosts the game, and shows it)
				await Module['startAgain'](['--play', '--referee', link, ...(mod ? ['--mod', '/mods/' + mod] : []), ...(fit.version === own ? [] : ['--of-version', fit.version])]);
			else if (mod === this.loaded() && fit.version === own)
				this.play = `${link}${link.includes('?') ? '&' : '?'}direct=${this.direct() ? 1 : 0} ${this.key()}`; // (as shell.html does for a page that starts with the game)
			else // (the program of that version, with that mod: start.js)
				await Module['startAgain'](['--play', '--relay', link, ...(mod ? ['--mod', '/mods/' + mod] : []), ...(fit.version === own ? [] : ['--of-version', fit.version])]);
		},
	},
	// (only right at the click)
	atOnce: {
		signin({ service }) { this.signIn(service); },
		web() { open(this.at + '/', '_blank', 'noopener'); },
		privacy() { open(new URL(oc4Mods.root + 'privacy', location.href), '_blank', 'noopener'); },
		link({ id }) {
			const text = new URL('?' + new URLSearchParams({ ...(this.at !== this.first?.[0] && { server: this.at }), game: id }), new URL(oc4Mods.root, location.href)).href;
			return navigator.clipboard.writeText(text);
		},
	},

	order(what) {
		const end = (ok, result) => { this.done = { n: what.n, ok, what: result ?? null }; };
		if (what.do in this.atOnce) {
			try {
				Promise.resolve(this.atOnce[what.do].call(this, what)).then(r => end(true, r), e => end(false, e.message));
			} catch (e) {
				end(false, e.message);
			}
		} else
			this.orders = this.orders.then(() => this.start()).then(() => this.ways[what.do].call(this, what)).then(r => end(true, r), e => end(false, e.message));
	},

	start() {
		return this.started ??= (async () => {
			this.first = await fetch(oc4Mods.root + 'servers.json').then(a => a.json()).catch(() => []);
			new BroadcastChannel('oc4-signed-in').onmessage = ({ data }) => { // (signed-in.html)
				if (data.at === this.at)
					data.problem ? this.done = { n: 'signin', ok: false, what: data.problem } : this.orders = this.orders.then(() => this.go(this.at));
			};
			let looks = 0;
			setInterval(() => {
				if (document.hidden || performance.now() - this.heard > 2000 || this.state !== 'in')
					return;
				this.orders = this.orders.then(async () => {
					await this.look(1); // (it comes again in a moment anyway: an order of the player's does not wait for it)
					if (++looks % 5 === 0 && this.about?.me.creates !== 'yes') // (an administrator may have said yes)
						this.about = await this.ask('api/v1/me', undefined, 1);
				}).catch(e => { if (/sign in/i.test(e.message)) return this.go(this.at); });
			}, 3000);
		})();
	},

	// Who is signed in at the server used last, for the main menu, where nothing else is asked: once, and again in half a minute when it did
	// not answer. null: nobody, or not known yet.
	who() {
		const at = localStorage.getItem('oc4-server'), key = at && localStorage.getItem(this.keyAt(at));
		if (!key)
			return null;
		if (this.state === 'in' && this.at === at)
			this.known = { key, me: this.about.me };
		else if (this.known.key !== key || this.known.asked && performance.now() - this.known.asked > 30000) {
			const known = this.known = { key, me: null };
			fetch(at + '/api/v1/me', { headers: { Authorization: 'Bearer ' + key } }).then(a => a.json()).then(({ me }) => { known.me = me; }, () => { known.asked = performance.now(); });
		}
		return this.known.me ? { name: this.known.me.name, at } : null;
	},

	now() {
		const invite = this.invite(), trouble = sessionStorage.getItem('oc4-trouble');
		return JSON.stringify({
			servers: this.all().map(at => ({ at, host: this.host(at), added: !this.first?.includes(at), key: !!localStorage.getItem(this.keyAt(at)) })),
			at: this.at, host: this.at && this.host(this.at), state: this.first ? this.state : 'asking', why: this.why,
			version: parent.oc4Page.own, ready: this.about?.ready ?? false, discord: this.about?.discord ?? false, me: this.about?.me ?? null, games: this.games ?? [],
			invite: invite && { ...invite, host: this.host(invite.at), known: this.all().includes(invite.at) }, trouble, done: this.done, play: this.play,
			away: this.away && this.state === 'in' ? Math.max(1, Math.round((Date.now() - this.away) / 1000)) : 0,
			own: !this.first || this.at === this.first[0], // (the page's own server; another one is somebody's)
			privacy: !!oc4Mods.packs?.privacy && this.at === this.first?.[0], // (the page's own is about its first server)
			direct: this.direct(),
		});
	},
};
Module['oc4Servers'] = words => {
	if (words && JSON.parse(words).do === 'who')
		return JSON.stringify(oc4Servers.who());
	oc4Servers.heard = performance.now();
	if (words) {
		const what = JSON.parse(words);
		if (what.do === 'open')
			oc4Servers.told = '';
		if (what.do === 'heard') // (what went wrong in a game has been read)
			sessionStorage.removeItem('oc4-trouble');
		else
			oc4Servers.order(what);
	}
	const now = oc4Servers.now();
	if (now === oc4Servers.told)
		return '';
	oc4Servers.told = now;
	oc4Servers.play = '';
	return now;
};
