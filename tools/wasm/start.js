// The page: a greeting with the player's folders, then the game in a frame inside it. The page stays while games come and go. A game with another
// mod, or the main menu after it, is another program: the frame is taken away and a new one put there, and the page keeps the sound
// allowed, full screen, the leave to use the saves folder, and the mods' files once fetched. The frame's side is civ4-files.js and mods.js.
const oc4Page = {
	versions: null,     // this page's version and all that belongs to it: version.js beside this file (tools/server/page.mjs)
	site: null,         // versions.json as the site last answered: the newest version, what each one brought, and the programs that are kept
	newer: '',          // the version on the site, once it is another than this page's
	other: null,        // the program of another version than this page's, while a server's game that needs it is played (of site.programs)
	arguments: [],      // the program's, for the frame to take
	frame: null,
	addOns: [],         // those the program is started with
	fetched: new Map(), // the packs' files
	// Mods that came with the game and play on its own game core (the others need scenarios, or a game core of their own): they are read from the
	// player's files, so the page has nothing of them. Only for games alone: a server's players could have other files of the same name.
	// (then the scenarios that play on the game's own core. Without the two big ones, Afterworld and Age of Ice, 0.25 GB more)
	GAMES: ['Next War', 'Gods of Old', 'Broken Star', 'Charlemagne', 'Crossroads of the World', 'Defense', 'MesoAmerica'],
	gamesMods: null,    // those of them that were copied (copied)
	more: null,         // what else the player's game has, not looked for yet: { mods: their names, movies } (copied); the menu offers it (oc4menu.py, _morePage)
	from: '',           // the menu's page the game's folder was asked for from (askFolder)
	main: document.querySelector('main'),
	$: selector => document.querySelector(selector),

	// ---------------------------------------------------------------- the game

	modOf(args) {
		const at = args.indexOf('--mod');
		return at < 0 ? '' : args[at + 1].replace(/^\/mods\//, '');
	},

	async list() {
		await this.about();
		if (!this.gamesMods)
			await this.copied();
		return this.ownPacks ??= this.versions.programs?.[0].packs ?? await fetch('packs/packs.json', { cache: 'no-cache' }).then(a => a.ok ? a.json() : null).catch(() => null) ?? { mods: [], art: null };
	},

	get own() { return this.versions?.version ?? ''; }, // this page's version
	// What the frame asks for, and an older version's frame too: the version that plays, its program's place and its files, its mods and Blue Marble.
	get version() { return this.other?.version ?? this.own; },
	get program() { return this.other ?? this.versions?.programs?.[0] ?? { folder: '', data: 'openciv4.data' }; },
	get packs() { return this.other?.packs ?? this.ownPacks; },
	get mods() { return [...this.packs.mods, ...this.gamesMods.map(name => ({ name, label: name, page: '', games: `/civ4/Beyond the Sword/Mods/${name}` }))]; },
	// What the site has now; null when it does not say (no connection, a page of somebody else's in between, nothing after ten seconds): the player may well play without it, and hears nothing.
	onSite: (seconds = 10) => fetch('versions.json', { cache: 'no-cache', signal: AbortSignal.timeout(seconds * 1000) }).then(a => a.ok ? a.json() : null).then(a => /^\d+\.\d+\.\d+/.test(a?.version) ? a : null).catch(() => null),
	// (a build tried at home has no version)
	about() { return this.versions ??= typeof oc4Version === 'undefined' ? {} : oc4Version; },
	above(a, b) {
		const [x, y] = [a, b].map(v => v.match(/\d+/g).map(Number)), i = x.findIndex((n, k) => n !== y[k]);
		return i >= 0 && x[i] > y[i];
	},

	// Is there a new version by now? The menu and the game say so (notice.js); the first page, where nothing is lost, is loaded again by itself.
	async look() {
		const site = this.own && await this.onSite();
		if (!site)
			return;
		this.site = site;
		this.newer = this.above(site.version, this.own) ? site.version : ''; // (a lower one: the page before was put back)
		oc4Notice.draw();
		if (this.newer && !this.main.hidden && !this.frame && this.$('#copying').hidden && this.$('#said').hidden && sessionStorage.getItem('oc4-renewed') !== this.newer && await this.ready(this.newer) === 'yes' && !this.main.hidden && !this.frame) {
			sessionStorage.setItem('oc4-renewed', this.newer); // (once: the new page may take a moment to be everywhere)
			location.reload();
		}
	},
	// Whether this page, loaded again, would be that version: 'yes', 'no' (not everywhere yet), '' no answer. The first page names its version's folder, and with it all the rest.
	ready: version => fetch(location.pathname, { cache: 'no-cache', signal: AbortSignal.timeout(5000) }).then(a => a.ok ? a.text() : '').then(text => !text ? '' : text.includes(`"v/${version}/start.js`) ? 'yes' : 'no').catch(() => ''),
	// Whether a multiplayer game of this version cannot go on in the newest one (releases.mjs, differences).
	otherRules() {
		const names = [this.versions, this.site].flatMap(v => Object.keys(v?.mods ?? {}));
		return !!this.site && (this.site.rules !== this.versions.rules || names.some(n => this.site.mods?.[n] !== this.versions.mods?.[n]));
	},
	// This page anew, and on with those arguments (begin).
	renew(args) {
		sessionStorage.setItem('oc4-now', JSON.stringify(args));
		location.reload();
	},

	// The mod loaded in the menu (Load a Mod, main.cpp): the menu's and its new games', until another is. A saved game or a server's game takes its own.
	chosen() { return this.mods.find(m => m.name === localStorage.getItem('oc4Mod')); },

	// The version a server's game is played with, --of-version: kept over a reload, also when a new version has come meanwhile, and when that game starts its
	// program again. Everything else is played with this page's own.
	async take(args) {
		const at = args.indexOf('--of-version'), relay = args.includes('--relay') || args.includes('--referee'), wanted = at >= 0 ? args.splice(at, 2)[1] : relay ? this.version : '';
		this.other = null;
		if (!relay || !wanted || wanted === this.own)
			return wanted;
		if (!this.site)
			await this.look();
		this.other = this.site?.programs?.find(p => p.version === wanted) ?? null;
		if (!this.other)
			throw new Error(this.site ? `This game needs OpenCiv4 ${wanted}, which is not on this site any more.` : 'openciv4.org cannot be reached right now. Try again later.');
		return wanted;
	},

	// BUG's add-ons (packs.json), several at once: { name: its level, '' for one without }, as they were ticked last (mods.js: the menu's page of
	// them). A new game says which it is played with, --add-on <name>=<level>. A saved game gets those that only show something, as they are ticked
	// now: what the others did as it began is in it. The menu has none, nor a game with others.
	ticked() {
		try {
			return JSON.parse(localStorage.getItem('oc4AddOns')) ?? {};
		} catch {
			return {};
		}
	},
	addOnsFor(args, mod, asked) {
		if (!mod?.addOns || ['--menu', '--menu-join', '--relay', '--referee', '--host', '--join'].some(a => args.includes(a)))
			return [];
		const ticked = this.ticked();
		return (this.packs.addOns ?? []).filter(a => args.includes('--load') ? a.kind === 'look' && a.name in ticked : a.name in asked)
			.map(a => ({ ...a, level: a.levels?.some(([level]) => level === asked[a.name]) ? asked[a.name] : a.level }));
	},

	// (stored: a promise, once the program before has put its saves away)
	async start(args, stored) {
		await this.list();
		args = [...args];
		const asked = {};
		for (let at; (at = args.indexOf('--add-on')) >= 0;) { // (the page's own: the program does not know them)
			const [, addOn] = args.splice(at, 2), cut = addOn.lastIndexOf('=');
			asked[addOn.slice(0, cut)] = addOn.slice(cut + 1);
		}
		let version;
		try {
			version = await this.take(args);
		} catch (e) {
			await stored;
			return this.ended(e.message);
		}
		if (args.includes('--menu') && !this.modOf(args) && this.chosen())
			args = [...args, '--mod', '/mods/' + this.chosen().name];
		const mod = this.mods.find(m => m.name === this.modOf(args));
		if (!mod && this.modOf(args))
			return this.ended(`This page does not have the mod “${this.modOf(args)}”.`);
		for (const [name, value] of [['--civ4', '/civ4'], ['--python-home', '/python']])
			if (!args.includes(name))
				args.push(name, value);
		args = args.map(String);
		this.addOns = this.addOnsFor(args, mod, asked);
		this.$('#said').textContent = '';
		if (args.includes('--menu'))
			this.look();
		console.log(`OpenCiv4 ${this.version || 'without a version'}, rules ${(this.other ?? this.versions).rules ?? 'not known'}, ${mod ? `${mod.label} ${mod.sum ?? ''}` : 'no mod'}`);
		const last = this.arguments; // (a list of this page's own: one of the frame's would keep all of that program in memory)
		this.arguments = args;
		// (this page loaded again: on with the same, but a new game does not begin once more)
		sessionStorage.setItem('oc4-now', JSON.stringify(version && (args.includes('--relay') || args.includes('--referee')) ? [...args, '--of-version', version] : ['--menu', '--load', '--relay', '--referee', '--menu-join'].some(a => args.includes(a)) ? args : ['--menu']));
		oc4Notice.gone();
		await Promise.all([this.tell(args, mod, last), stored]);
		await this.clear();
		oc4Notice.gone(); // (the program before went on for a moment)
		this.step('mod');
		this.main.hidden = true;
		const frame = this.frame = document.createElement('iframe');
		frame.allow = 'autoplay; fullscreen; clipboard-write; clipboard-read; gamepad; cross-origin-isolated';
		frame.src = `${this.program.folder}${mod?.page ?? ''}openciv4.html`; // (a mod is played on the page that has its game core)
		frame.onload = () => {
			frame.contentWindow.focus();
			for (const name of ['pointerdown', 'keydown']) {
				frame.contentWindow.addEventListener(name, this.pressed, true);
				if (this.appFull)
					frame.contentWindow.addEventListener(name, this.appFull, true);
			}
		};
		document.body.append(frame);
	},

	// ---------------------------------------------------------------- what happens between two programs, and that it is done

	async tell(args, mod, last) {
		const menu = args.includes('--menu'), swap = this.$('#swap'), before = !!this.frame, [title, note] = [swap.querySelector('h2'), swap.querySelector('p')];
		const what = args.includes('--referee') ? 'Getting the game to host it' : args.includes('--relay') ? 'Joining the game' : args.includes('--load') ? 'Loading your saved game' : 'Starting your game';
		this.menu = menu;
		const other = this.modOf(args) !== this.modOf(last), kept = this.chosen(), withMod = m => m ? `with ${m.label}` : 'without a mod';
		title.textContent = oc4Words.say(!menu ? what + (mod ? ' ' + withMod(mod) : '') : args.includes('art') ? 'Turning on Blue Marble' : !before ? 'Starting OpenCiv4' :
			last.includes('--menu') && other ? mod ? `Loading ${mod.label}` : 'Going on without a mod' : 'Back to the main menu');
		note.textContent = [menu ? last.includes('--menu') && other && before ? `New games are played ${withMod(mod)} from now on. Load a Mod in the main menu changes it.` : '' :
			mod?.name !== kept?.name ? `This game is played ${withMod(mod)}. Your main menu stays ${withMod(kept)}.` : '', this.other && `This game needs OpenCiv4 ${this.other.version}. Your main menu stays with ${this.own}.`]
			.filter(Boolean).map(text => oc4Words.say(text)).join(' ');
		this.steps = [before && ['leave', menu ? last.includes('--menu') ? 'Closing the menu' : 'Leaving the game' : last.includes('--menu') ? 'Closing the menu' : 'Leaving the game before'],
			mod && ['mod', `Loading ${[mod, ...this.addOns].map(m => m.label ?? m.name).join(', ')}`], this.packs.art && localStorage.getItem('oc4Art') === '1' && ['art', 'Loading Blue Marble'], ['rules', 'Reading the game\'s rules'],
			!menu && ['world', args.includes('--relay') ? 'Meeting the other players' : args.includes('--load') ? 'Opening the saved game' : 'Making the world']].filter(Boolean)
			.map(([name, text]) => { const line = document.createElement('li'); line.textContent = oc4Words.say(text); return { name, text, line }; });
		swap.querySelector('ol').replaceChildren(...this.steps.map(s => s.line));
		swap.className = 'up';
		this.step('leave');
		await new Promise(resolve => setTimeout(resolve, before ? 300 : 0)); // (the old picture fades out first)
	},

	starting() { return this.$('#swap').classList.contains('up') && !this.referees; },

	// The program is at that step (its bytes so far, for one that is fetched): those before are done. After a minute without another, the player is told.
	step(name, bytes) {
		clearTimeout(this.slow);
		if (!this.arguments.includes('--relay') && !this.arguments.includes('--referee')) // (the others may take their time)
			this.slow = setTimeout(() => {
				if (this.starting())
					this.$('#swap p').textContent = oc4Words.say('This takes longer than usual. If nothing happens, load this page again, or try the newest Edge or Chrome.');
			}, 60000);
		const at = this.steps.findIndex(s => s.name === name);
		this.steps.forEach(({ text, line }, i) => {
			if (at < 0)
				return;
			line.className = i < at ? 'done' : i === at ? 'now' : '';
			if (i === at)
				line.textContent = oc4Words.say(bytes ? `${text}: ${(bytes / 1e6).toFixed(0)} MB` : text);
		});
	},

	// What will be wanted next, fetched while the greeting is read.
	async ahead() {
		await this.list();
		const mod = this.chosen();
		const link = file => {
			if (document.head.querySelector(`link[href="${file}"]`))
				return;
			const next = document.createElement('link');
			next.rel = 'prefetch';
			next.href = file;
			document.head.append(next);
		};
		link(`${this.program.folder}${mod?.page ?? ''}openciv4.wasm`);
		if (mod?.pack)
			this.pack(mod.pack).catch(() => {});
		else
			link(this.program.data);
	},

	// It shows its first pictures: say so, and make way.
	async shown(frame) {
		const swap = this.$('#swap');
		if (frame !== this.frame?.contentWindow || !swap.classList.contains('up'))
			return;
		this.steps.forEach(({ line }) => { line.className = 'done'; });
		swap.classList.add('ready');
		if (!this.menu) {
			swap.querySelector('h2').textContent = oc4Words.say('Ready');
			await new Promise(resolve => setTimeout(resolve, 600));
		}
		swap.classList.remove('up');
		oc4Notice.draw();
		frame.focus();
	},

	// The program hosts a game (Module.oc4Refereeing). Where it cannot show it, there is nothing to see of it but how it goes.
	refereeing({ turn, paused, over, seats }, frame, watched) {
		if (frame !== this.frame?.contentWindow)
			return;
		if (watched) {
			onbeforeunload = e => e.preventDefault(); // (all the others would wait)
			return;
		}
		const swap = this.$('#swap'), say = text => oc4Words.say(text), stop = swap.querySelector('button');
		if (!this.referees) {
			this.referees = true;
			swap.classList.add('referee');
			swap.querySelector('h2').textContent = say('You are the referee');
			stop.hidden = false;
			stop.textContent = say('Stop hosting');
			stop.onclick = () => this.ended('');
			onbeforeunload = e => e.preventDefault(); // (all the others would wait)
		}
		swap.querySelector('p').textContent = say(over ? 'The game is over.' : seats.every(s => s.state !== 'here') ? 'Nobody is here. The game waits.' : paused ? 'The game is paused.' :
			'The game goes on while this page is open, also behind other windows.');
		const names = { here: 'in the game', free: 'away', ai: 'the computer plays' };
		swap.querySelector('ol').replaceChildren(...[[say(`Turn ${turn}`)], ...seats.map(s => [`${s.leader}, ${s.civ}: ${say(names[s.state])}`, s.state === 'here'])].map(([text, here]) => {
			const line = document.createElement('li');
			line.textContent = text;
			line.className = here ? 'done' : '';
			return line;
		}));
		frame.document.title = `${say('Referee')}, ${say(`Turn ${turn}`)}`;
	},

	// The program before is gone, with its threads and memory, before the next one asks for its own.
	async clear() {
		const frame = this.frame;
		this.frame = null;
		onbeforeunload = null;
		if (this.referees) {
			this.referees = false;
			this.$('#swap button').hidden = true;
			this.$('#swap').classList.remove('referee');
		}
		if (!frame)
			return;
		this.sound.close();
		await new Promise(resolve => { frame.onload = resolve; frame.src = 'about:blank'; setTimeout(resolve, 2000); });
		frame.remove();
	},

	// The game was left, or could not go on: `why`.
	async ended(why) {
		sessionStorage.removeItem('oc4-now');
		await this.clear();
		oc4Notice.gone();
		document.title = 'OpenCiv4';
		this.$('#swap').className = '';
		const where = why && this.version && ['OpenCiv4 ' + this.version, this.mods.find(m => m.name === this.modOf(this.arguments))?.label].filter(Boolean).join(', ');
		this.other = null;
		await this.greet(why, where);
		if (!why)
			this.look();
	},

	// A pack's bytes. (It is one file, or the pieces of one packed small: tools/server/packs.mjs)
	pack(pack, progress) {
		const key = JSON.stringify(pack);
		if (!this.fetched.has(key)) {
			const load = (async () => {
				let done = 0;
				const kept = pack.parts && await caches.open('oc4-packs').catch(() => null); // (fetched once: their names change with what is in them)
				const files = await Promise.all((pack.parts ?? [pack]).map(async (name, i) => {
					const before = await kept?.match('packs/' + name), answer = before ?? await fetch('packs/' + name), pieces = [];
					if (!answer.ok)
						throw new Error(`${name}: ${answer.status}`);
					for (const reader = answer.body.getReader(); ;) {
						const { done: end, value } = await reader.read();
						if (end)
							break;
						pieces.push(value);
						progress?.(done += value.length);
					}
					const whole = new Blob(pieces);
					// (a piece that is not this version's own is not played)
					const sum = pack.sums && [...new Uint8Array(await crypto.subtle.digest('SHA-256', await whole.arrayBuffer()))].map(b => b.toString(16).padStart(2, '0')).join('').slice(0, 20);
					if (sum && sum !== pack.sums[i]) {
						await kept?.delete('packs/' + name);
						throw new Error(`${name}: not whole`);
					}
					if (kept && !before)
						await kept.put('packs/' + name, new Response(whole)).catch(() => {}); // (no room: fetched again another time)
					return whole;
				}));
				// (those of no version on the site are thrown away; another tab may be of another version than this one)
				const programs = kept && (await this.onSite())?.programs, wanted = programs?.flatMap(({ packs }) => [...[...packs.mods, ...packs.addOns ?? []].map(m => m.pack), packs.art].flatMap(p => p?.parts ?? []));
				for (const old of wanted ? await kept.keys() : [])
					if (!wanted.includes(old.url.split('/').pop()))
						await kept.delete(old);
				return pack.parts ? new Response(new Blob(files).stream().pipeThrough(new DecompressionStream('gzip'))).blob() : files[0];
			})();
			this.fetched.set(key, load);
			load.catch(() => this.fetched.delete(key));
		}
		return this.fetched.get(key);
	},

	// ---------------------------------------------------------------- the sound

	// The audio context of the program that runs (WebOutput.cpp). Safari never lets go of one with a worklet, and with it would keep all of the
	// program's memory (0.6 GB for each game played): there one context stays, for all programs.
	sound: {
		stays: /^Apple/.test(navigator.vendor),
		context: null,
		node: null, // a promise

		// `ring`: where a program's thread mixes to, in its memory; its `state` is [frames written, frames read, the worklet has started].
		open(ring) {
			this.context ??= new AudioContext({ sampleRate: 48000 });
			this.node ??= this.start(this.context);
			this.node.then(node => node.port.postMessage(ring)).catch(e => { console.error('no sound:', e); this.node = null; });
			return this.context;
		},

		close() {
			this.node?.then(node => node.port.postMessage(null)).catch(() => {});
			if (this.stays || !this.context)
				return;
			this.context.close().catch(() => {});
			this.context = this.node = null;
		},

		async start(context) {
			const processor = () => registerProcessor('oc4', class extends AudioWorkletProcessor {
				constructor() {
					super();
					this.port.onmessage = ({ data }) => {
						this.state = data && new Int32Array(data.memory, data.state, 3);
						this.ring = data && new Float32Array(data.memory, data.ring, data.frames * 2);
					};
				}
				process(inputs, [[left, right]]) {
					if (!this.state)
						return true;
					Atomics.store(this.state, 2, 1);
					const read = Atomics.load(this.state, 1);
					const count = Math.min(left.length, (Atomics.load(this.state, 0) - read) | 0);
					for (let i = 0; i < count; ++i) {
						const at = (read + i) * 2 & this.ring.length - 1;
						left[i] = this.ring[at];
						right[i] = this.ring[at + 1];
					}
					Atomics.add(this.state, 1, count);
					Atomics.notify(this.state, 1);
					return true;
				}
			});
			const url = URL.createObjectURL(new Blob([`(${processor})()`], { type: 'text/javascript' }));
			await context.audioWorklet.addModule(url).finally(() => URL.revokeObjectURL(url));
			const node = new AudioWorkletNode(context, 'oc4', { numberOfInputs: 0, outputChannelCount: [2] });
			node.connect(context.destination);
			return node;
		},
	},

	// ---------------------------------------------------------------- the greeting

	// Whether the game is here, playable. An older copy may lack the movies and the mods, which came along later.
	async copied() {
		this.gamesMods = [];
		this.more = null;
		try {
			const index = await (await navigator.storage.getDirectory()).getFileHandle('civ4.json'), text = await (await index.getFile()).text();
			this.gamesMods = this.GAMES.filter(name => text.toLowerCase().includes(`"beyond the sword/mods/${name.toLowerCase()}/assets/`));
			const looked = localStorage.getItem('oc4GamesMods'); // (which were looked for the last time the folder was chosen; the movies always were by then)
			if (!['none', this.GAMES.join()].includes(looked))
				this.more = { mods: this.GAMES.filter(name => !this.gamesMods.includes(name)), movies: looked === null && !/\.bik"/i.test(text) };
			return true;
		} catch {
			return false;
		}
	},

	// The game's folder once more, for what is not here of it: asked in the menu, right at the click, and back to that page of it after.
	askFolder(page) {
		this.from = page;
		this.$('#files').click();
	},

	// Asked before the files are copied. (Firefox without a window has WebGPU but no card; no answer in five seconds: the start will say.)
	async lookForCard() {
		const card = navigator.gpu?.requestAdapter().then(card => !!card, () => false);
		this.noCard = await Promise.race([card, new Promise(resolve => setTimeout(resolve, 5000))]) === false;
	},

	cannot() {
		if (!navigator.gpu)
			return 'This browser cannot show the game: it has no WebGPU. The newest Edge or Chrome on a computer can.';
		if (this.noCard)
			return 'This browser finds no graphics card that it can show the game with. Try the newest Edge or Chrome, or a newer driver for the graphics card.';
		if (!WebAssembly.Suspending) // (JSPI, which the program is built with)
			return 'This browser is too old for the game, or cannot run it. The newest Edge or Chrome can.';
		return crossOriginIsolated ? '' : 'This browser does not let the page use threads.';
	},

	// (where: the version and the mod it happened in)
	async greet(why, where = '') {
		await (this.looked ??= this.lookForCard());
		const cannot = this.cannot(), said = this.$('#said'), here = await this.copied();
		oc4Front.said = [why, where];
		said.textContent = oc4Words.say(cannot || why || '') + (where && !cannot ? ` (${where})` : '');
		said.hidden = !said.textContent;
		// (once the game is here nothing is said of its folder)
		this.$('#game .text').textContent = oc4Words.say('Choose the folder the game is installed in. Its files are copied into this browser once (about 3 GB), and are sent nowhere.');
		this.$('#game').hidden = here;
		this.$('#game label').hidden = !!cannot;
		this.$('#game label span').textContent = oc4Words.say('Choose the game\'s folder…');
		const invited = !!sessionStorage.getItem('oc4-invite');
		this.$('#join').hidden = !invited;
		this.$('#join span').textContent = oc4Words.say('Join the game');
		this.$('#play span').textContent = oc4Words.say(invited ? 'Main menu' : 'Play');
		for (const button of [this.$('#join'), this.$('#play')])
			button.disabled = !!cannot || !here;
		if (here)
			await oc4Front.dress();
		this.main.hidden = false;
		oc4Front.open();
		if (!cannot)
			this.ahead();
		if (invited)
			this.$('#join').focus();
	},

	async go(multi) {
		await Module['oc4Folder'].allow(); // (right at the click: the browser may ask)
		if (!multi)
			sessionStorage.removeItem('oc4-invite');
		await this.start(['--menu', ...(multi ? ['--menu-page', 'multi'] : [])]);
	},

	// What the game reads, but for the intro films (0.2 GB), which are not played, and all mods but GAMES.
	wanted(path) {
		const mod = /^Beyond the Sword\/Mods\/([^/]+)\/(Assets|PublicMaps|Resource)\//i.exec(path)?.[1].toLowerCase();
		return mod ? this.GAMES.some(name => name.toLowerCase() === mod) : /^((Warlords|Beyond the Sword)\/)?(Assets|PublicMaps|Resource)\//i.test(path) && !/\/Movies\/Intros\//i.test(path);
	},

	async copy(all) {
		const back = this.from;
		this.from = '';
		if (this.frame) { // (asked for in the menu, whose program reads the files that are written now)
			sessionStorage.removeItem('oc4-now');
			await this.clear();
			oc4Notice.gone();
			document.title = 'OpenCiv4';
			this.$('#swap').className = '';
			this.main.hidden = false;
			oc4Front.open();
		}
		const text = this.$('#game .text'), tell = (words, part) => { text.textContent = oc4Words.say(words); this.$('#bar').style.transform = `scaleX(${part ?? 0})`; };
		// (the game's folder, or one above it)
		const game = all.map(f => /^(.*?\/)Warlords\/Assets\//i.exec(f.webkitRelativePath)?.[1]).find(Boolean) ?? '';
		const files = all.filter(f => f.webkitRelativePath.startsWith(game)).map(f => [f.webkitRelativePath.slice(game.length), f]).filter(([path]) => this.wanted(path));
		if (!['Assets/', 'Warlords/Assets/', 'Beyond the Sword/Assets/'].every(folder => files.some(([path]) => path.startsWith(folder))))
			return this.greet(`You chose “${all[0]?.webkitRelativePath.split('/')[0] ?? ''}” with ${all.length} files. That is not it: Assets, Warlords/Assets and Beyond the Sword/Assets are not all in it.`);
		this.$('#said').hidden = this.$('#game label').hidden = this.$('#play').disabled = this.$('#join').disabled = true;
		this.$('#game').hidden = this.$('#copying').hidden = false;
		this.$('#game').classList.toggle('more', !!back); // (who chooses it again has the game already)
		let why = '';
		try {
			// A File's size is slow to ask for the first time (and to send unasked), and it holds the page up.
			let total = 0;
			for (let i = 0; i < files.length; i += 100) {
				tell(`Reading the folder: ${i} of ${files.length} files`, i / files.length);
				await new Promise(resolve => setTimeout(resolve));
				for (const [, file] of files.slice(i, i + 100))
					total += file.size;
			}
			// (Firefox asks the player, and has no answer while they look elsewhere; without it the files are copied all the same)
			const asked = navigator.storage.persist().catch(() => false), wait = ms => new Promise(resolve => setTimeout(resolve, ms, 'none'));
			if (await Promise.race([asked, wait(300)]) === 'none') {
				tell('Your browser asks whether this page may keep its files. Choose Allow, so that they stay here.', 1);
				await Promise.race([asked, wait(30000)]);
			}
			const worker = new Worker(this.program.folder + 'civ4-files-worker.js'), gigabytes = bytes => (bytes / 1e9).toFixed(2);
			await new Promise((resolve, reject) => {
				worker.onerror = e => reject(new Error(e.message));
				worker.onmessage = ({ data }) => {
					if (data.total)
						tell(`Copying the game's files: ${gigabytes(data.done)} of ${gigabytes(data.total)} GB`, data.done / data.total);
					else if (data.storing)
						tell('Storing the files…', 1);
					else
						data.error ? reject(new Error(data.error)) : resolve();
				};
				worker.postMessage({ files, total, add: true });
			}).finally(() => worker.terminate());
			localStorage.setItem('oc4GamesMods', files.some(([path]) => /^Beyond the Sword\/Mods\//i.test(path)) ? this.GAMES.join() : 'none'); // (which were looked for: more of them are offered again)
		} catch (e) {
			why = `The game's files could not be copied: ${e.message}.`;
		}
		this.$('#copying').hidden = true;
		if (!back || why)
			return this.greet(why);
		await this.copied();
		this.$('#game').hidden = true;
		await this.start(['--menu', '--menu-page', back]);
	},

	async begin() {
		oc4Front.begin();
		this.list().then(() => oc4Front.news());
		// Back from signing in to a server: that is a window beside the game. A link to a server's game: the game's multiplayer page finds it.
		if (/[#&]server=/.test(location.hash))
			return location.replace('signed-in.html' + location.hash);
		const asked = new URLSearchParams(location.search);
		if (asked.has('game')) {
			sessionStorage.setItem('oc4-invite', JSON.stringify(Object.fromEntries(asked)));
			sessionStorage.removeItem('oc4-now');
		}
		if (location.search && !asked.has('arg'))
			history.replaceState(null, '', location.pathname);
		if (!crossOriginIsolated && navigator.serviceWorker && !navigator.serviceWorker.controller) // (a host without the headers: isolation.js adds them once the page is loaded again)
			return navigator.serviceWorker.register('isolation.js').then(() => navigator.serviceWorker.ready).then(() => location.reload(), e => this.greet(e.message));
		const input = this.$('#game input');
		input.onclick = () => { this.$('#game .text').textContent = oc4Words.say('Reading the folder…'); }; // (the browser lists all of it before it hands it over)
		input.oncancel = () => this.frame ? this.frame.focus() : this.greet();
		input.onchange = () => this.copy([...input.files]).finally(() => { input.value = ''; });
		this.$('#play').onclick = () => this.go(false);
		this.$('#join').onclick = () => this.go(true);
		addEventListener('pagehide', ({ persisted }) => persisted || this.sound.close());
		// (the page is what is full screen, so that it stays so from one program to the next: shell.html)
		// In full screen Esc is the game's (it closes its screens), where the browser has the Keyboard Lock (Edge, Chrome): holding Esc down leaves
		// full screen then, as the browser says. Elsewhere Esc leaves full screen, as before.
		document.onfullscreenchange = () => {
			this.frame?.contentDocument?.getElementById('canvas')?.dispatchEvent(new Event('fullscreenchange', { bubbles: true }));
			if (document.fullscreenElement)
				navigator.keyboard?.lock?.(['Escape']).catch(() => {});
			else
				navigator.keyboard?.unlock?.();
			if (!this.app)
				return;
			if (document.fullscreenElement)
				return localStorage.setItem('oc4AppWindow', '');
			// Left: by the player (the game's Full screen, Esc held, the window's own button or menu, F11), kept for the next start; or by the
			// browser, which leaves full screen by itself for a question of its own (a folder or file to choose, a permission), opened by a press
			// on the page just before: then the next press goes full screen again. (Firefox drops full screen for its questions, bugzilla.mozilla.org/
			// 1522120; Chromium is not documented, and is thought to: the user's Edge app on a Mac kept its window's bar in a game, 2026-12-28.
			// Before, any way out was kept, and the app stayed in its window for good.)
			const soon = performance.now() - this.lastPress < 2000;
			if (!soon || this.lastPress === this.escPress || window.oc4LeftByGame > performance.now() - 2000)
				localStorage.setItem('oc4AppWindow', '1');
			else
				this.armFull();
		};
		// Installed as an app (manifest.webmanifest): it goes full screen at the first press of a button or a key, as a browser only allows full
		// screen after one; once the player has left full screen there, the app opens in its window from then on (the game's Full screen brings it back): below.
		this.app = ['fullscreen', 'standalone'].some(mode => matchMedia(`(display-mode: ${mode})`).matches);
		// The menu's Install as an app: in Edge and Chrome only while the browser says it can install the page (beforeinstallprompt: not once it is
		// installed), and then the browser's own question; in Safari on a Mac (16.4 on, Add to Dock) a page that says how. Never inside the app, nor in Firefox.
		const install = this.$('#install');
		if (!this.app) {
			addEventListener('beforeinstallprompt', e => {
				e.preventDefault(); // (the browser's own icon in the address bar stays)
				this.installing = e;
				install.hidden = false;
			});
			addEventListener('appinstalled', () => { install.hidden = true; this.installing = null; });
			install.onclick = async () => {
				if (!this.installing)
					return oc4Front.open('app');
				const asked = this.installing;
				this.installing = null;
				install.hidden = true; // (installed, or not now: the line comes back when the browser fires the event again)
				await asked.prompt();
			};
			const safari = /^((?!chrome|chromium|crios|edg|firefox|fxios|android).)*safari/i.test(navigator.userAgent) && !/Mobile/.test(navigator.userAgent);
			install.hidden = !safari;
		}
		// (the presses on the page and in the game's frame, for the above: when the last was, and whether it was Esc)
		this.lastPress = this.escPress = -1e9;
		this.pressed = e => {
			this.lastPress = performance.now(); // (the page's clock, for the frame's presses too)
			if (e.key === 'Escape')
				this.escPress = this.lastPress;
		};
		for (const name of ['pointerdown', 'keydown'])
			addEventListener(name, this.pressed, true);
		// The first press goes full screen: a press the browser lets ask for it (not Shift, Ctrl, Alt or Cmd alone, which it does not count),
		// on the page or in the game's frame; on till the page is full screen.
		this.armFull = () => {
			if (this.appFull || document.fullscreenElement || !document.fullscreenEnabled)
				return;
			const full = e => {
				if (e.type === 'keydown' && ['Shift', 'Control', 'Alt', 'Meta', 'CapsLock', 'Fn'].includes(e.key))
					return;
				if (document.fullscreenElement)
					return this.disarmFull();
				document.documentElement.requestFullscreen().then(() => this.disarmFull(), () => {});
			};
			this.appFull = full; // (the game's frame, once there, hears it too: start)
			for (const where of [window, this.frame?.contentWindow])
				for (const name of ['pointerdown', 'keydown'])
					where?.addEventListener(name, full, true);
		};
		this.disarmFull = () => {
			for (const where of [window, this.frame?.contentWindow])
				for (const name of ['pointerdown', 'keydown'])
					where?.removeEventListener(name, this.appFull, true);
			this.appFull = null;
		};
		if (this.app && !localStorage.getItem('oc4AppWindow'))
			this.armFull();
		setInterval(() => {
			const title = this.frame?.contentDocument?.title;
			if (title && title !== document.title)
				document.title = title;
		}, 500);
		if (typeof showDirectoryPicker === 'function')
			this.$('#folder .line-of').replaceWith(await Module['oc4Folder'].line());
		else {
			const line = this.$('#folder .line-of');
			line.dataset.say = 'They stay in this browser: it cannot share a folder of yours with the page (Edge and Chrome can). Load Game in the main menu can download them (its button Files), and a server you sign in to keeps them too.';
			oc4Words.fill(line.parentElement, {});
		}
		setInterval(() => { if (!document.hidden) this.look(); }, 5 * 60 * 1000);
		document.addEventListener('visibilitychange', () => { if (!document.hidden) this.look(); });
		// Arguments in the address only on one's own computer: a link from elsewhere cannot say any of it.
		if (asked.has('arg') && ['localhost', '127.0.0.1'].includes(location.hostname))
			return this.start(asked.getAll('arg'));
		await (this.looked ??= this.lookForCard());
		const now = JSON.parse(sessionStorage.getItem('oc4-now') ?? 'null');
		if (now && performance.getEntriesByType('navigation')[0]?.type === 'reload' && !this.cannot() && await this.copied())
			return oc4Front.dress(), this.start(now);
		await this.greet();
	},
};
window.oc4Page = oc4Page;
oc4Page.notice = oc4Notice; // (for the frame)
oc4Page.begin();
