// In the browser: the mods packed beside the page (tools/wasm/pack_mods.py), and an art pack. The menu's Load a Mod chooses one
// (start.js keeps which); a saved game or a server's game is started with its own. A mod's files are fetched when it is played, to /mods/<name>; what it writes into its
// UserSettings is kept in the browser's storage. Without packs/packs.json there is only the game.
Module['oc4Page'] ??= ''; // (which page this is: "mod/" and "mod2/" have a mod's game core linked in)
const oc4Mods = {
	get root() { return new URL('.', parent.location.href).href; }, // (this program may be an older version's, in a folder of its own; the threads' workers, which run this file too, have no page around them)
	packs: null, // packs.json

	async loadInto(folder, pack, step) {
		const bytes = await (await parent.oc4Page.pack(pack, done => Module['oc4Step'](step, done))).arrayBuffer(), length = new DataView(bytes).getUint32(0, true); // (start.js keeps them)
		let at = 4 + length;
		for (const [path, size] of JSON.parse(new TextDecoder().decode(new Uint8Array(bytes, 4, length)))) {
			const full = `${folder}/${path}`;
			FS.mkdirTree(full.slice(0, full.lastIndexOf('/')));
			FS.writeFile(full, new Uint8Array(bytes, at, size), { canOwn: true });
			at += size;
		}
	},

	// An add-on over a mod with BUG: its files, and its lines in BUG's init.xml, where its own instructions put them.
	async addOn(folder, { name, load, tab, pack }) {
		await this.loadInto(folder, pack, 'mod');
		const file = `${folder}/Assets/Config/init.xml`;
		let text = Array.from(FS.readFile(file), byte => String.fromCharCode(byte)).join(''); // (not UTF-8: its bytes stay as they are)
		for (const [line, before] of [[`<load mod="${load}"/>`, '<!-- Options Screen -->'], ...(tab ? [[`<tab module="${tab}"/>`, '<tab module="BugSystemOptionsTab"/>']] : [])]) {
			const at = text.indexOf(before);
			if (at < 0)
				throw new Error(`no place for ${name}`);
			text = `${text.slice(0, at)}${line}\r\n\t${text.slice(at)}`;
		}
		FS.writeFile(file, Uint8Array.from(text, letter => letter.charCodeAt(0)));
	},

	// Others' pictures over the game's own, once the player has turned some on (the menu's Blue Marble page).
	art() { return !!this.packs?.art && localStorage.getItem('oc4Art') === '1'; },
};

// (called by civ4-files.js before anything else is read; the arguments are filled in here)
Module['oc4Mods'] = async args => {
	const packs = oc4Mods.packs = parent.oc4Page.packs, mods = parent.oc4Page.mods; // (the page's, and those that came with the game)
	Module['oc4Lobby'] = !!packs.lobby;
	if (packs.lobby)
		ENV.OC4_LOBBY = '1'; // (oc4menu.py: its multiplayer page is the servers', servers.js)
	// (for oc4menu.py: a line for each, its name and label)
	if (mods.length)
		ENV.OC4_MODS = mods.map(m => `${m.name}\t${m.label}`).join('\n');
	if (args.includes('--mod'))
		ENV.OC4_MOD = args[args.indexOf('--mod') + 1].replace(/^\/mods\//, '');
	ENV.OC4_RELEASE = parent.oc4Page.version; // (the menu's corner)
	if (packs.art)
		ENV.OC4_ART = '1';
	// (what else the player's own game has for this browser, for oc4menu.py's _morePage: the mods' names, and the movies)
	const { more } = parent.oc4Page;
	if (more)
		ENV.OC4_MORE = [...more.mods, ...(more.movies ? ['*movies'] : [])].join('\t');
	if (localStorage.getItem('oc4Language'))
		ENV.OC4_LANGUAGE = localStorage.getItem('oc4Language'); // (oc4options.py)
	// The game lists the folders with Assets in them; only the one played gets its files.
	FS.mkdirTree('/mods'); // (looked up below, also on a page without mods)
	for (const { name, games } of mods)
		games ? FS.symlink(games, `/mods/${name}`) : FS.mkdirTree(`/mods/${name}/Assets`); // (the game's files come to /civ4 later, civ4-files.js)
	// Files name each other in any case, as on Windows: one not there as written is found without its case.
	const folder = FS.lookupPath('/mods').node.node_ops;
	folder.lookup = (parent, name) => {
		const found = Object.keys(parent.contents).find(n => n.toLowerCase() === name.toLowerCase());
		if (found === undefined)
			throw new FS.ErrnoError(44); // ENOENT
		return parent.contents[found];
	};
	const mod = args.includes('--mod') && mods.find(m => args[args.indexOf('--mod') + 1] === '/mods/' + m.name);
	const loads = [];
	if (mod?.pack)
		loads.push(oc4Mods.loadInto('/mods/' + mod.name, mod.pack, 'mod'));
	if (oc4Mods.art()) {
		loads.push(oc4Mods.loadInto('/art', packs.art, 'art'));
		if (!args.includes('--art'))
			args.push('--art', '/art');
	} else if (args.includes('--art'))
		args.splice(args.indexOf('--art'), 2);
	await Promise.all(loads);
	const { addOns } = parent.oc4Page;
	for (const addOn of mod ? addOns : [])
		await oc4Mods.addOn('/mods/' + mod.name, addOn);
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
	Module['oc4StorageRead'] = () => {
		fill(packed, settings);
		for (const { settings: own, level } of addOns)
			if (own) // (what was chosen in the menu)
				FS.writeFile(`${settings}/${own[0]}`, `[${own[1]}]\r\n` + Object.entries(own[2]).map(([key, value]) => `${key} = ${value.replace('%s', level)}\r\n`).join(''));
	};
};

// The player's game folder once more, from that page of the menu.
Module['oc4GameFolder'] = page => parent.oc4Page.askFolder(page);

// The menu's add-ons (oc4menu.py): which are ticked, once words say so; what it answers: { list, on, mods: the mods that take them, here: whether
// the loaded one does }.
Module['oc4AddOns'] = words => {
	if (words)
		localStorage.setItem('oc4AddOns', words);
	const { packs, ticked } = parent.oc4Page, at = Module['arguments'].indexOf('--mod');
	const mod = at >= 0 && packs.mods.find(m => Module['arguments'][at + 1] === '/mods/' + m.name);
	return JSON.stringify({ list: (packs.addOns ?? []).map(({ name, by, about, levels, level }) => ({ name, by, about, levels, level })), on: ticked(),
		mods: packs.mods.filter(m => m.addOns).map(m => m.label), here: !!mod?.addOns });
};
// Whether this program has other add-ons than one started for that ('--menu', '--load') would (main.cpp).
Module['oc4OtherAddOns'] = what => {
	const { packs, addOns } = parent.oc4Page, at = Module['arguments'].indexOf('--mod');
	const mod = at >= 0 && packs.mods.find(m => Module['arguments'][at + 1] === '/mods/' + m.name), names = list => list.map(a => a.name).join();
	return names(parent.oc4Page.addOnsFor([what], mod, {})) !== names(addOns);
};

// The menu's Blue Marble page (oc4menu.py): "get" fetches the pack and starts the menu again with it, "on" and "off" say whether the next
// program needs it. What it answers: { size, here, loading (0 to 1), trouble }.
const oc4Art = { loading: null, trouble: '' };
Module['oc4Art'] = word => {
	const { art } = oc4Mods.packs, size = art?.size ?? 0;
	if (word === 'on' || word === 'off')
		localStorage.setItem('oc4Art', word === 'on' ? '1' : '');
	else if (word === 'get' && oc4Art.loading === null) {
		oc4Art.loading = 0;
		oc4Art.trouble = '';
		parent.oc4Page.pack(art, done => { oc4Art.loading = size ? done / size : 0; }).then(() => {
			localStorage.setItem('oc4Art', '1');
			return Module['startAgain'](['--menu', '--menu-page', 'art']);
		}).catch(e => { oc4Art.loading = null; oc4Art.trouble = e.message; });
	}
	return JSON.stringify({ size, here: Module['arguments'].includes('--art'), ...oc4Art });
};
