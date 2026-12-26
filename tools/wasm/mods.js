// In the browser: the mods packed beside the page (tools/wasm/pack_mods.py), and an art pack. With no arguments the page asks
// what to play; the game's own list of mods has them too. A mod's files are fetched when it is played, to /mods/<name>; what it
// writes into its UserSettings is kept in the browser's storage. Without packs/packs.json there is only the game.
Module['oc4Page'] ??= ''; // (which page this is: "mod/" the one with a mod's game core linked in)
const oc4Mods = {
	root: Module['oc4Page'] ? '../' : './',
	packs: null, // packs.json

	// (a pack is one file, or the pieces of one packed small: tools/server/art.mjs)
	async fetchInto(folder, pack) {
		const files = await Promise.all((pack.parts ?? [pack]).map(async name => {
			const answer = await fetch(`${this.root}packs/${name}`);
			if (!answer.ok)
				throw new Error(`${name}: ${answer.status}`);
			return answer.blob();
		}));
		const whole = pack.parts ? new Response(new Blob(files).stream().pipeThrough(new DecompressionStream('gzip'))) : files[0];
		const bytes = await whole.arrayBuffer(), length = new DataView(bytes).getUint32(0, true);
		let at = 4 + length;
		for (const [path, size] of JSON.parse(new TextDecoder().decode(new Uint8Array(bytes, 4, length)))) {
			const full = `${folder}/${path}`;
			FS.mkdirTree(full.slice(0, full.lastIndexOf('/')));
			FS.writeFile(full, new Uint8Array(bytes, at, size), { canOwn: true });
			at += size;
		}
	},

	// Others' pictures over the game's own, when the player wants them: a large download. (On one's own computer they are just there.)
	art() { return !!this.packs?.art && (localStorage.getItem('oc4Art') ?? (this.packs.art.parts ? '' : '1')) === '1'; },

	// What to play: a mod's name, '' for the game alone.
	async ask() {
		const noMovies = await Module['oc4MoviesMissing'](), folder = Module['oc4Folder'], shared = await folder.line(), invited = await Module['oc4Invited']();
		return new Promise(resolve => {
			const panel = document.createElement('div');
			panel.id = 'choose';
			panel.innerHTML = `<style>
	#choose { width: min(22em, 90%); display: flex; flex-direction: column; gap: 10px; pointer-events: auto; text-align: center; }
	#choose button { padding: 12px; border: 1px solid #54627f; border-radius: 6px; background: #1c2a4a; color: #eee; font: 16px sans-serif; cursor: pointer; }
	#choose button:hover, #choose button:focus { background: #2a3d6b; border-color: #c9a545; outline: 0; }
	#choose p button { padding: 3px 10px; font-size: 14px; }
	#choose a { color: inherit; }
	#choose p { margin: 6px 0 0; color: #99a; line-height: 1.4; }
</style>`;
			const last = localStorage.getItem('oc4Played') ?? '';
			if (invited) { // (a game's link: into its room, with its mod when that is known)
				const button = document.createElement('button');
				button.textContent = invited.name ? `Join “${invited.name}”` : 'Join the multiplayer game';
				button.id = 'join';
				button.onclick = async () => { await folder.allow(); panel.remove(); resolve(invited.mod ?? (this.packs.mods.some(m => m.name === last) ? last : '')); };
				panel.append(button);
			}
			for (const { name, label } of [{ name: '', label: 'Civilization IV: Beyond the Sword' }, ...this.packs.mods]) {
				const button = document.createElement('button');
				button.textContent = label;
				button.dataset.mod = name;
				button.onclick = async () => { await folder.allow(); panel.remove(); resolve(name); };
				panel.append(button);
			}
			if (this.packs.art) {
				const note = document.createElement('p'), tick = document.createElement('input'), label = document.createElement('label'), size = this.packs.art.size;
				tick.type = 'checkbox';
				tick.id = 'art';
				tick.checked = this.art();
				tick.onchange = () => localStorage.setItem('oc4Art', tick.checked ? '1' : '');
				label.append(tick, ` Blue Marble, by Kai Fiebach: other ground, sea, clouds and leaders${size ? ` (${Math.round(size / 1e6)} MB the first time)` : ''}. Its parts are turned on and off in the game, in Options (Ctrl+O).`);
				note.append(label);
				panel.append(note);
			}
			if (noMovies) {
				const line = document.createElement('p'), again = document.createElement('input'), label = document.createElement('label');
				again.type = 'checkbox';
				again.id = 'movies';
				again.checked = !!sessionStorage.getItem('oc4CopyAgain');
				again.onchange = () => again.checked ? sessionStorage.setItem('oc4CopyAgain', '1') : sessionStorage.removeItem('oc4CopyAgain');
				label.append(again, ' The movies are not here yet: copy them too (0.4 GB more). You are asked for the game\'s folder again.');
				line.append(label);
				panel.append(line);
			}
			panel.append(shared);
			const credits = document.createElement('p');
			credits.innerHTML = `<small>OpenCiv4 is free and has nothing to do with Firaxis or Take-Two. You need your own copy of Civilization IV: Beyond the Sword; its files stay on your computer.
				In this page: <a href="https://ffmpeg.org" target="_blank" rel="noopener">FFmpeg</a> 8.0 (LGPL 2.1 or later), the mods BUG and BULL by their authors, Blue Marble by Kai Fiebach, after pictures of NASA's Blue Marble.</small>`;
			panel.append(credits);
			document.getElementById('start').prepend(panel);
			([...panel.querySelectorAll('button')].find(b => b.id === 'join' || b.dataset.mod === last) ?? panel.querySelector('button')).focus();
		});
	},

	pageOf(name) { return this.packs?.mods.find(m => m.name === name)?.page ?? ''; },

	// The page's address for these arguments: a mod is played on the page that has its game core.
	address(args) {
		const at = args.indexOf('--mod'), mod = at < 0 ? '' : args[at + 1].replace(/^\/mods\//, '');
		const url = new URL(`${this.root}${this.pageOf(mod)}openciv4.html`, location.href);
		// (kept in this tab, not in the address: a link from elsewhere cannot say any of it, shell.html)
		const kept = Object.keys(sessionStorage).filter(k => k.startsWith('oc4-go '));
		if (kept.length > 20)
			kept.forEach(k => sessionStorage.removeItem(k));
		const go = crypto.randomUUID();
		sessionStorage.setItem('oc4-go ' + go, JSON.stringify(args));
		url.search = new URLSearchParams({ go });
		return url;
	},
};

// (called by civ4-files.js before anything else is read; the arguments are filled in here)
Module['oc4Mods'] = async args => {
	const answer = await fetch(`${oc4Mods.root}packs/packs.json`, { cache: 'no-cache' }).catch(() => null);
	if (!answer?.ok)
		return;
	const packs = oc4Mods.packs = await answer.json();
	Module['oc4Lobby'] = !!packs.lobby;
	if (packs.lobby)
		ENV.OC4_LOBBY = '1'; // (oc4menu.py: its multiplayer page is the servers', servers.js)
	if (!args.length) {
		Module.setStatus('');
		const name = await oc4Mods.ask();
		localStorage.setItem('oc4Played', name);
		args.push('--civ4', '/civ4', '--python-home', '/python', '--menu', ...(sessionStorage.getItem('oc4-invite') ? ['--menu-page', 'multi'] : []), ...(name ? ['--mod', '/mods/' + name] : []));
	}
	// Never a mod on the other page's game core (an address typed or kept by hand too): the game would differ.
	const played = args.includes('--mod') ? args[args.indexOf('--mod') + 1].replace(/^\/mods\//, '') : '';
	if (oc4Mods.pageOf(played) !== Module['oc4Page']) {
		location.replace(oc4Mods.address(args));
		return new Promise(() => {}); // (this page ends here)
	}
	// The game lists the folders with Assets in them; only the one played gets its files.
	for (const { name } of packs.mods)
		FS.mkdirTree(`/mods/${name}/Assets`);
	// Files name each other in any case, as on Windows: one not there as written is found without its case.
	const folder = FS.lookupPath('/mods').node.node_ops;
	folder.lookup = (parent, name) => {
		const found = Object.keys(parent.contents).find(n => n.toLowerCase() === name.toLowerCase());
		if (found === undefined)
			throw new FS.ErrnoError(44); // ENOENT
		return parent.contents[found];
	};
	Module.setStatus('Loading the mod\'s files…');
	const mod = packs.mods.find(m => args[args.indexOf('--mod') + 1] === '/mods/' + m.name);
	const loads = [];
	if (mod)
		loads.push(oc4Mods.fetchInto('/mods/' + mod.name, mod.pack));
	if (oc4Mods.art()) {
		loads.push(oc4Mods.fetchInto('/art', packs.art));
		if (!args.includes('--art'))
			args.push('--art', '/art');
	}
	await Promise.all(loads);
	const settings = mod && `/mods/${mod.name}/UserSettings`, packed = settings + '.packed';
	if (!mod || !FS.analyzePath(packed).exists)
		return;
	FS.mkdirTree(settings);
	FS.mount(IDBFS, { autoPersist: true }, settings);
	// The settings kept from before win; the mod's own fill in the files that are missing.
	const fill = (from, to) => {
		for (const name of FS.readdir(from).filter(n => n !== '.' && n !== '..')) {
			const a = `${from}/${name}`, b = `${to}/${name}`, there = FS.analyzePath(b).exists;
			if (FS.isDir(FS.stat(a).mode)) {
				if (!there)
					FS.mkdir(b);
				fill(a, b);
			} else if (!there)
				FS.writeFile(b, FS.readFile(a));
		}
	};
	Module['oc4StorageRead'] = () => fill(packed, settings);
};
Module['oc4Address'] = args => oc4Mods.address(args);
