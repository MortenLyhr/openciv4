// The page: a greeting with the player's folders, then the game in a frame inside it. The page stays while games come and go. A game with another
// mod, or the main menu after it, is another program: the frame is taken away and a new one put there, and the page keeps the sound
// allowed, full screen, the leave to use the saves folder, and the mods' files once fetched. The frame's side is civ4-files.js and mods.js.
const oc4Page = {
	packs: null,        // packs/packs.json
	versions: null,     // versions.json: this page's version, what each one brought, and the programs that are kept (tools/server/page.mjs)
	newer: '',          // the version on the site, once it is another than this page's
	arguments: [],      // the program's, for the frame to take
	frame: null,
	fetched: new Map(), // the packs' files
	main: document.querySelector('main'),
	$: selector => document.querySelector(selector),

	// ---------------------------------------------------------------- the game

	modOf(args) {
		const at = args.indexOf('--mod');
		return at < 0 ? '' : args[at + 1].replace(/^\/mods\//, '');
	},

	async list() {
		await this.about();
		return this.packs ??= this.program.packs ?? await fetch('packs/packs.json', { cache: 'no-cache' }).then(a => a.ok ? a.json() : null).catch(() => null) ?? { mods: [], art: null };
	},

	get version() { return this.versions?.version ?? ''; },
	onSite: () => fetch('versions.json', { cache: 'no-cache' }).then(a => a.ok ? a.json() : null).catch(() => null),
	async about() { return this.versions ??= await this.onSite() ?? {}; },
	// Where this version's program is, and its files. It stays there when a new version comes: a page still open goes on with its own.
	get program() { return this.versions?.programs?.[0] ?? { folder: '', data: 'openciv4.data' }; },

	// Is there a new version by now? The main menu says so (Updates.cpp); the first page, where nothing is lost, is loaded again by itself.
	async look() {
		await this.about();
		const now = (await this.onSite())?.version;
		if (now)
			this.newer = now === this.version ? '' : now;
		if (this.newer && !this.main.hidden && !this.frame && this.$('#copying').hidden && this.$('#said').hidden && sessionStorage.getItem('oc4-renewed') !== this.newer) {
			sessionStorage.setItem('oc4-renewed', this.newer); // (once: the new page may take a moment to be everywhere)
			location.reload();
		}
	},
	// The menu's button: this page anew, and on with the same menu.
	async renew(stored) {
		await stored;
		location.reload();
	},

	// The mod loaded in the menu (Load a Mod, main.cpp): the menu's and its new games', until another is. A saved game or a server's game takes its own.
	chosen() { return this.packs.mods.find(m => m.name === localStorage.getItem('oc4Mod')); },

	// (stored: a promise, once the program before has put its saves away)
	async start(args, stored) {
		await this.list();
		if (args.includes('--menu') && !this.modOf(args) && this.chosen())
			args = [...args, '--mod', '/mods/' + this.chosen().name];
		const mod = this.packs.mods.find(m => m.name === this.modOf(args));
		if (!mod && this.modOf(args))
			return this.ended(`This page does not have the mod “${this.modOf(args)}”.`);
		for (const [name, value] of [['--civ4', '/civ4'], ['--python-home', '/python']])
			if (!args.includes(name))
				args.push(name, value);
		args = args.map(String);
		this.$('#said').textContent = '';
		if (args.includes('--menu'))
			this.look();
		console.log(`OpenCiv4 ${this.version || 'without a version'}, rules ${this.versions.rules ?? 'not known'}, ${mod ? `${mod.label} ${mod.sum ?? ''}` : 'no mod'}`);
		const last = this.arguments; // (a list of this page's own: one of the frame's would keep all of that program in memory)
		this.arguments = args;
		sessionStorage.setItem('oc4-now', JSON.stringify(args)); // (this page loaded again: on with the same)
		await Promise.all([this.tell(args, mod, last), stored]);
		await this.clear();
		this.step('mod');
		this.main.hidden = true;
		const frame = this.frame = document.createElement('iframe');
		frame.allow = 'autoplay; fullscreen; clipboard-write; clipboard-read; gamepad; cross-origin-isolated';
		frame.src = `${this.program.folder}${mod?.page ?? ''}openciv4.html`; // (a mod is played on the page that has its game core)
		frame.onload = () => frame.contentWindow.focus();
		document.body.append(frame);
	},

	// ---------------------------------------------------------------- what happens between two programs, and that it is done

	async tell(args, mod, last) {
		const menu = args.includes('--menu'), swap = this.$('#swap'), before = !!this.frame, [title, note] = [swap.querySelector('h2'), swap.querySelector('p')];
		const what = args.includes('--relay') ? 'Joining the game' : args.includes('--load') ? 'Loading your saved game' : 'Starting your game';
		this.menu = menu;
		const other = this.modOf(args) !== this.modOf(last), kept = this.chosen(), withMod = m => m ? `with ${m.label}` : 'without a mod';
		title.textContent = oc4Words.say(!menu ? what + (mod ? ' ' + withMod(mod) : '') : args.includes('art') ? 'Turning on Blue Marble' : !before ? 'Starting OpenCiv4' :
			last.includes('--menu') && other ? mod ? `Loading ${mod.label}` : 'Going on without a mod' : 'Back to the main menu');
		note.textContent = oc4Words.say(menu ? last.includes('--menu') && other && before ? `New games are played ${withMod(mod)} from now on. Load a Mod in the main menu changes it.` : '' :
			mod !== kept ? `This game is played ${withMod(mod)}. Your main menu stays ${withMod(kept)}.` : '');
		this.steps = [before && ['leave', menu ? last.includes('--menu') ? 'Closing the menu' : 'Leaving the game' : last.includes('--menu') ? 'Closing the menu' : 'Leaving the game before'],
			mod && ['mod', `Loading ${mod.label}`], this.packs.art && localStorage.getItem('oc4Art') === '1' && ['art', 'Loading Blue Marble'], ['rules', 'Reading the game\'s rules'],
			!menu && ['world', args.includes('--relay') ? 'Meeting the other players' : args.includes('--load') ? 'Opening the saved game' : 'Making the world']].filter(Boolean)
			.map(([name, text]) => { const line = document.createElement('li'); line.textContent = oc4Words.say(text); return { name, text, line }; });
		swap.querySelector('ol').replaceChildren(...this.steps.map(s => s.line));
		swap.className = 'up';
		this.step('leave');
		await new Promise(resolve => setTimeout(resolve, before ? 300 : 0)); // (the old picture fades out first)
	},

	starting() { return this.$('#swap').classList.contains('up'); },

	// The program is at that step (its bytes so far, for one that is fetched): those before are done. After a minute without another, the player is told.
	step(name, bytes) {
		clearTimeout(this.slow);
		if (!this.arguments.includes('--relay')) // (the others may take their time)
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
		if (mod)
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
		frame.focus();
	},

	// The program before is gone, with its threads and memory, before the next one asks for its own.
	async clear() {
		const frame = this.frame;
		this.frame = null;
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
		document.title = 'OpenCiv4';
		this.$('#swap').className = '';
		await this.greet(why, why && this.version && ['OpenCiv4 ' + this.version, this.packs.mods.find(m => m.name === this.modOf(this.arguments))?.label].filter(Boolean).join(', '));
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
				const files = await Promise.all((pack.parts ?? [pack]).map(async name => {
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
					if (kept && !before)
						await kept.put('packs/' + name, new Response(whole)).catch(() => {}); // (no room: fetched again another time)
					return whole;
				}));
				// (those of no version on the site are thrown away; another tab may be of another version than this one)
				const programs = kept && (await this.onSite())?.programs, wanted = programs?.flatMap(({ packs }) => [...packs.mods.map(m => m.pack), packs.art].flatMap(p => p?.parts ?? []));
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

	// 'ready', 'no movies' (copied before they came along), '' none.
	async copied() {
		try {
			const index = await (await navigator.storage.getDirectory()).getFileHandle('civ4.json');
			return /\.bik"/i.test(await (await index.getFile()).text()) ? 'ready' : 'no movies';
		} catch {
			return '';
		}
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
		const cannot = this.cannot(), said = this.$('#said'), state = await this.copied(), text = this.$('#game .text');
		oc4Front.said = [why, where];
		said.textContent = oc4Words.say(cannot || why || '') + (where && !cannot ? ` (${where})` : '');
		said.hidden = !said.textContent;
		text.textContent = oc4Words.say(state === 'ready' ? 'Ready: its files are in this browser, and are sent nowhere.' : state ? 'Ready, but without the movies. Choose the folder again to add them (0.4 GB more).' :
			'Choose the folder the game is installed in. Its files are copied into this browser once (about 3 GB), and are sent nowhere.');
		this.$('#game').hidden = !cannot && state === 'ready';
		this.$('#game label').hidden = !!cannot || state === 'ready';
		this.$('#game label span').textContent = oc4Words.say(state ? 'Choose it again…' : 'Choose the game\'s folder…');
		const invited = !!sessionStorage.getItem('oc4-invite');
		this.$('#join').hidden = !invited;
		this.$('#join span').textContent = oc4Words.say('Join the game');
		this.$('#play span').textContent = oc4Words.say(invited ? 'Main menu' : 'Play');
		for (const button of [this.$('#join'), this.$('#play')])
			button.disabled = !!cannot || !state;
		if (state)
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

	// What the game reads, but for mods and the intro films (0.2 GB), which are not played.
	wanted: path => /^((Warlords|Beyond the Sword)\/)?(Assets|PublicMaps|Resource)\//i.test(path) && !/\/Movies\/Intros\//i.test(path),

	async copy(all) {
		const text = this.$('#game .text'), tell = (words, part) => { text.textContent = oc4Words.say(words); this.$('#bar').style.transform = `scaleX(${part ?? 0})`; };
		// (the game's folder, or one above it)
		const game = all.map(f => /^(.*?\/)Warlords\/Assets\//i.exec(f.webkitRelativePath)?.[1]).find(Boolean) ?? '';
		const files = all.filter(f => f.webkitRelativePath.startsWith(game)).map(f => [f.webkitRelativePath.slice(game.length), f]).filter(([path]) => this.wanted(path));
		if (!['Assets/', 'Warlords/Assets/', 'Beyond the Sword/Assets/'].every(folder => files.some(([path]) => path.startsWith(folder))))
			return this.greet(`You chose “${all[0]?.webkitRelativePath.split('/')[0] ?? ''}” with ${all.length} files. That is not it: Assets, Warlords/Assets and Beyond the Sword/Assets are not all in it.`);
		this.$('#said').hidden = this.$('#game label').hidden = this.$('#play').disabled = this.$('#join').disabled = true;
		this.$('#copying').hidden = false;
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
				worker.postMessage({ files, total });
			}).finally(() => worker.terminate());
		} catch (e) {
			why = `The game's files could not be copied: ${e.message}.`;
		}
		this.$('#copying').hidden = true;
		await this.greet(why);
	},

	async begin() {
		oc4Front.begin();
		Promise.all([this.list(), this.about()]).then(() => oc4Front.news());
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
		input.oncancel = () => this.greet();
		input.onchange = () => this.copy([...input.files]).finally(() => { input.value = ''; });
		this.$('#play').onclick = () => this.go(false);
		this.$('#join').onclick = () => this.go(true);
		addEventListener('pagehide', ({ persisted }) => persisted || this.sound.close());
		// (the page is what is full screen, so that it stays so from one program to the next: shell.html)
		document.onfullscreenchange = () => this.frame?.contentDocument?.getElementById('canvas')?.dispatchEvent(new Event('fullscreenchange', { bubbles: true }));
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
oc4Page.begin();
