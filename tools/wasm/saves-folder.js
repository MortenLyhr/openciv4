// In the browser: the saved games shared with a folder of the player's, "My Games", where the original and the normal
// openciv4 keep theirs. The game goes on reading and writing the page's own storage; this keeps the two alike, as files
// copied unchanged: at the start, whenever the page is looked at again, and a moment after the game writes a save.
// What it never does: write over a save that something else changed since it was last seen (both are kept, the page's as
// "name (2)"), or delete one it did not write itself (the game deletes its own old autosaves). Edge and Chrome only.
const oc4Folder = {
	ROOT: '/documents/My Games',
	PARTS: ['Beyond the Sword/Saves', 'openciv4/Saves'],
	// The page's own start files of a multiplayer game (main.cpp's multiplayerFolder): what a host
	// sent lies there as it came. Never to the player's disk, where other programs read saves.
	OWN: /^openciv4\/Saves\/multi(\/|$)/i,
	folder: null,
	open: false,      // the page may read and write it now
	trouble: '',
	known: {},        // path: { disk, fs: the two files' times when they were last alike, ours: written by the page }
	seen: new Set(),  // the paths in the page's storage since this start (one gone since then was deleted by the game)
	lines: [],
	last: Promise.resolve(),

	// (a database of its own: a folder's handle can be kept nowhere else)
	stored(mode, act) {
		return new Promise((resolve, reject) => {
			const open = indexedDB.open('openciv4-folder', 1);
			open.onupgradeneeded = () => open.result.createObjectStore('folder');
			open.onerror = () => reject(open.error);
			open.onsuccess = () => {
				const done = act(open.result.transaction('folder', mode).objectStore('folder'));
				done.onsuccess = () => { open.result.close(); resolve(done.result); };
				done.onerror = () => { open.result.close(); reject(done.error); };
			};
		});
	},

	async find() {
		if (!this.folder && typeof showDirectoryPicker === 'function') {
			this.folder = await this.stored('readonly', s => s.get('saves')).catch(() => null) ?? null;
			this.known = JSON.parse(localStorage.getItem('oc4SavesKnown') ?? '{}');
		}
		this.open = !!this.folder && await this.folder.queryPermission({ mode: 'readwrite' }) === 'granted';
		if (this.open && await this.isGame(this.folder)) { // (chosen when that was let through: no saves belong there)
			await this.stored('readwrite', s => s.delete('saves'));
			localStorage.removeItem('oc4SavesKnown');
			this.known = {};
			this.folder = null;
			this.open = false;
		}
		return this.open;
	},

	// The folder the game is installed in has a "Beyond the Sword" too.
	async isGame(folder) {
		return !!await this.inside(folder, 'Assets') || !!await this.inside(folder, 'Warlords') && !!await this.inside(folder, 'Mods');
	},

	async inside(folder, name) {
		return folder.getDirectoryHandle(name).catch(e => { if (e.name === 'NotFoundError') return null; throw e; });
	},

	async keep(folder) {
		if (await this.isGame(folder))
			throw new Error('That is the folder of the game itself. The saved games are in another one, called "My Games".');
		// (macOS: openciv4's is in "My Games (OpenCiv4)")
		if (!await this.inside(folder, 'Beyond the Sword'))
			folder = await this.inside(folder, 'My Games') ?? folder;
		if (!await this.inside(folder, 'Beyond the Sword'))
			throw new Error('That folder has no "Beyond the Sword" in it: choose the one called "My Games".');
		await this.stored('readwrite', s => s.put(folder, 'saves'));
		localStorage.setItem('oc4SavesKnown', '{}');
		this.known = {};
		this.folder = folder;
	},

	// Asked in a click: the browser shows its question only then.
	async allow() {
		if (this.folder && !this.open)
			await this.folder.requestPermission({ mode: 'readwrite' }).catch(() => {});
		return this.find();
	},

	async onDisk() {
		const found = new Map();
		const walk = async (folder, path) => {
			for await (const [name, handle] of folder.entries())
				if (handle.kind === 'directory')
					await walk(handle, `${path}/${name}`);
				else if (/\.CivBeyondSword(WB)?Save$/i.test(name))
					found.set(`${path}/${name}`.normalize('NFC'), { folder, name, file: await handle.getFile() });
		};
		for (const part of this.PARTS) {
			let at = this.folder;
			for (const name of part.split('/'))
				at = at && await this.inside(at, name);
			if (at)
				await walk(at, part);
		}
		return found;
	},

	inPage() {
		const found = new Map();
		const walk = path => {
			for (const name of FS.analyzePath(`${this.ROOT}/${path}`).exists ? FS.readdir(`${this.ROOT}/${path}`) : []) {
				if (name === '.' || name === '..')
					continue;
				const inner = `${path}/${name}`, { mode, mtime } = FS.stat(`${this.ROOT}/${inner}`);
				if (this.OWN.test(inner))
					continue;
				if (FS.isDir(mode))
					walk(inner);
				else if (/\.CivBeyondSword(WB)?Save$/i.test(name))
					found.set(inner.normalize('NFC'), { path: `${this.ROOT}/${inner}`, time: Math.round(mtime.getTime()) });
			}
		};
		this.PARTS.forEach(walk);
		return found;
	},

	// The time of the page's file, now; undefined: none.
	timeNow(path) {
		return FS.analyzePath(path).exists ? Math.round(FS.stat(path).mtime.getTime()) : undefined;
	},

	// Both look again right before they write: what changed since the lists were made is left for the next look.
	async read(path, { file }, mine) {
		const full = `${this.ROOT}/${path}`, bytes = new Uint8Array(await file.arrayBuffer());
		if (this.timeNow(mine?.path ?? full) !== mine?.time)
			return;
		FS.mkdirTree(full.slice(0, full.lastIndexOf('/')));
		FS.writeFile(full, bytes);
		FS.utime(full, file.lastModified, file.lastModified); // (Load Game lists the newest first)
		this.known[path] = { disk: file.lastModified, fs: Math.round(FS.stat(full).mtime.getTime()) };
	},

	async write(path, mine, theirs) {
		const names = path.split('/'), name = names.pop(), bytes = FS.readFile(mine.path);
		let at = this.folder;
		for (const n of names)
			at = await at.getDirectoryHandle(n, { create: true });
		const there = await at.getFileHandle(name).catch(e => { if (e.name === 'NotFoundError') return null; throw e; });
		if ((await there?.getFile())?.lastModified !== theirs?.file.lastModified)
			return;
		const handle = there ?? await at.getFileHandle(name, { create: true }), out = await handle.createWritable();
		await out.write(bytes); // (into a file beside it, which takes its place when closed)
		await out.close();
		this.known[path] = { disk: (await handle.getFile()).lastModified, fs: mine.time, ours: true };
	},

	async alike() {
		const disk = await this.onDisk(), page = this.inPage();
		// (a folder with none of the saves known from it is not there as it was: nothing is taken for deleted)
		const same = Object.keys(this.known).some(path => disk.has(path));
		const one = async path => {
			const theirs = disk.get(path), mine = page.get(path), known = this.known[path];
			const newMine = mine && mine.time !== known?.fs, newTheirs = theirs && theirs.file.lastModified !== known?.disk;
			if (newMine && Date.now() - mine.time >= 0 && Date.now() - mine.time < 1000)
				return; // (perhaps still being written: the next look takes it)
			if (theirs && !mine) {
				if (this.seen.has(path) && known?.ours && !newTheirs) {
					await theirs.folder.removeEntry(theirs.name);
					delete this.known[path];
				} else
					await this.read(path, theirs);
			} else if (mine && !theirs) {
				if (known && !newMine && same && this.timeNow(mine.path) === mine.time) { // (deleted in the folder)
					FS.unlink(mine.path);
					delete this.known[path];
				} else
					await this.write(path, mine);
			} else if (newMine && newTheirs) {
				const a = FS.readFile(mine.path), b = new Uint8Array(await theirs.file.arrayBuffer());
				if (a.length !== b.length || !a.every((v, i) => v === b[i])) {
					const stem = path.replace(/\.[^.]*$/, ''), ending = path.slice(stem.length);
					let n = 2;
					while (disk.has(`${stem} (${n})${ending}`) || page.has(`${stem} (${n})${ending}`))
						++n;
					const other = `${stem} (${n})${ending}`, full = `${this.ROOT}/${other}`;
					FS.writeFile(full, a);
					FS.utime(full, mine.time, mine.time);
					await this.write(other, { path: full, time: Math.round(FS.stat(full).mtime.getTime()) });
				}
				await this.read(path, theirs, mine);
			} else if (newMine)
				await this.write(path, mine, theirs);
			else if (newTheirs)
				await this.read(path, theirs, mine);
		};
		for (const path of new Set([...disk.keys(), ...page.keys()]))
			await one(path).catch(e => { this.trouble ||= `${path.split('/').pop()}: ${e.message}`; }); // (the others go on)
		this.seen = new Set(this.inPage().keys());
	},

	// The two made alike, one time after another.
	sync() {
		return this.last = this.last.then(async () => {
			try {
				if (!await this.find())
					return;
				this.trouble = '';
				await this.alike();
			} catch (e) {
				this.trouble = e.message; // (tried again when the page is looked at)
				console.error('the saves folder:', e.message);
			} finally {
				if (this.folder)
					localStorage.setItem('oc4SavesKnown', JSON.stringify(this.known));
				this.show();
			}
		});
	},

	// Once the page's storage is read, before the game starts; then on.
	async start() {
		await Promise.race([this.sync(), new Promise(resolve => setTimeout(resolve, 15000))]);
		let looks = 0;
		setInterval(() => {
			if (!this.open || this.trouble && ++looks % 20)
				return; // (with trouble only every half minute)
			const page = this.inPage();
			if ([...page].some(([path, { time }]) => time !== this.known[path]?.fs) || [...this.seen].some(path => !page.has(path)))
				this.sync();
		}, 1500);
		addEventListener('focus', () => this.sync());
	},

	// A line about it with a button, for the start page and the list of saves.
	async line() {
		const line = document.createElement('p');
		if (typeof showDirectoryPicker !== 'function')
			return line;
		const text = document.createElement('span'), button = document.createElement('button');
		button.className = 'folder';
		button.onclick = async () => {
			let message;
			try {
				if (this.folder && !this.open)
					await this.allow();
				else
					await this.keep(await showDirectoryPicker({ id: 'saves', mode: 'readwrite', startIn: 'documents' }));
				if (started)
					await this.sync();
				else
					await this.find();
			} catch (e) {
				message = e.name === 'AbortError' ? undefined : e.message + ' ';
			}
			this.show();
			if (message)
				text.textContent = typeof oc4Words === 'undefined' ? message : oc4Words.say(message);
		};
		const started = typeof FS !== 'undefined' && FS.analyzePath('/documents').exists; // (else the start page, start.js)
		line.append(text, button);
		this.lines.push({ text, button });
		await this.find();
		this.show();
		return line;
	},

	show() {
		const say = text => typeof oc4Words === 'undefined' ? text : oc4Words.say(text); // (the start page's, words.js)
		for (const { text, button } of this.lines) {
			text.textContent = say(this.trouble ? `Your saves folder: ${this.trouble} ` : this.open ? 'Saved games are shared with your folder. ' :
				this.folder ? 'Your saves folder needs your yes again. ' : `Share saved games with the normal game: choose its folder "My Games${/Mac/.test(navigator.platform) ? ' (OpenCiv4)' : ''}" in your Documents. `);
			button.textContent = say(this.folder && !this.open ? 'Allow' : this.folder ? 'Another saves folder…' : 'Choose the saves folder…');
		}
	},
};
Module['oc4Folder'] = oc4Folder;
