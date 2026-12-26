// In the browser: the games a player saves when they play alone, kept on the server they are signed in to as well (apps/oc4server/saves.go),
// as files copied unchanged. A second place: the page's own storage stays the first. What the game writes from the first time on goes there;
// what was saved before does not. A shared game's saves are kept by its server and by each player anyway.
const oc4Kept = {
	ROOT: '/documents/My Games',
	PARTS: { 'Beyond the Sword/Saves/single': 'single', 'Beyond the Sword/Saves/quick': 'quick', 'openciv4/Saves/auto': 'openciv4/auto' },
	since: 0,  // saves from then on may not be there yet (kept: the page may be closed right after a save)
	times: {}, // path: the time of the file that is there
	trouble: '',
	shows: () => {},

	server() { return localStorage.getItem('oc4-server') ?? ''; },
	key() { return localStorage.getItem('oc4-key ' + this.server()); },
	on() { return !!this.key() && localStorage.getItem('oc4SavesKept') !== ''; },
	host() { return new URL(this.server()).host; },

	async ask(path, what = {}) {
		const answer = await fetch(`${this.server()}/api/v1/saves${path}`, { ...what, headers: { Authorization: 'Bearer ' + this.key(), ...what.headers } })
			.catch(() => { throw new Error('it cannot be reached'); });
		if (!answer.ok)
			throw new Error(answer.status === 401 ? 'sign in again, in Multiplayer' : (await answer.json().catch(() => ({}))).error ?? answer.status);
		return answer;
	},
	list() { return this.ask('').then(a => a.json()); },
	get(id) { return this.ask('/' + id).then(a => a.arrayBuffer()); },

	inPage() {
		const found = [];
		const walk = (folder, as) => {
			for (const name of FS.analyzePath(folder).exists ? FS.readdir(folder) : []) {
				if (name === '.' || name === '..')
					continue;
				const { mode, mtime } = FS.stat(`${folder}/${name}`);
				if (FS.isDir(mode))
					walk(`${folder}/${name}`, `${as}/${name}`);
				else if (name.endsWith('.CivBeyondSwordSave'))
					found.push({ file: `${folder}/${name}`, path: `${as}/${name}`, time: Math.round(mtime.getTime()) });
			}
		};
		for (const [folder, as] of Object.entries(this.PARTS))
			walk(`${this.ROOT}/${folder}`, as);
		return found;
	},

	busy: false,
	async look() {
		if (this.busy || !this.on())
			return;
		this.busy = true;
		const before = this.trouble;
		try {
			const now = Date.now();
			const all = this.inPage().filter(s => s.time >= this.since && s.time !== this.times[s.path] && now - s.time >= 1000); // (perhaps still being written)
			for (const { file, path, time } of all.sort((a, b) => b.time - a.time).slice(0, 100)) {
				await this.ask('?' + new URLSearchParams({ path, time }), { method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: FS.readFile(file) });
				this.times[path] = time;
			}
			this.trouble = '';
			this.from(now - 1000);
		} catch (e) {
			this.trouble = e.message;
		} finally {
			this.busy = false;
			if (this.trouble !== before)
				this.shows();
		}
	},
	from(time) {
		this.since = time;
		localStorage.setItem('oc4SavesSince', time);
	},

	start() {
		let looks = 0;
		this.from(this.key() && +localStorage.getItem('oc4SavesSince') || Date.now());
		setInterval(() => { if (!this.trouble || ++looks % 15 === 0) this.look(); }, 2000); // (with trouble only every half minute)
	},
};
Module['oc4Kept'] = oc4Kept;
