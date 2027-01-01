// In the browser: the player's Civ4 folder, copied once into the browser's storage, at /civ4 (start.js copies it); saves and settings at /documents.
const civ4Files = {
	WINDOW: 1 << 20,
	shared: null,
	start: 0,
	length: 0,

	// Bytes of the pack at `at`, at most a window's: main() cannot wait for a promise in a read, so it spins on the worker's answer.
	fetch(at, length, least) {
		if (at < this.start || at + length > this.start + this.length) {
			const control = new Int32Array(this.shared, 0, 2);
			new Float64Array(this.shared, 8, 1)[0] = at;
			control[1] = Math.max(length, least);
			Atomics.store(control, 0, 1);
			this.ring(control);
			while (Atomics.load(control, 0) !== 2);
			this.start = at;
			this.length = control[1];
		}
		const from = at - this.start;
		return new Uint8Array(this.shared, 16 + from, Math.max(0, Math.min(length, this.length - from)));
	},

	// The worker waits on the page's control word until a thread's channel is open (PackRead.cpp), then on that channel's bell.
	channel: -1,
	ring(control) {
		Atomics.notify(control, 0);
		if (this.channel >= 0) {
			Atomics.add(HEAP32, this.channel, 1);
			Atomics.notify(HEAP32, this.channel);
		}
	},

	// Opens the way for the program's other threads to ask the worker themselves: `channel` is the address of its words.
	offMain(channel) {
		if (this.channel >= 0)
			return 1;
		if (!this.shared)
			return 0;
		const control = new Int32Array(this.shared, 0, 2);
		new Float64Array(this.shared, 8, 1)[0] = channel;
		Atomics.store(control, 0, 3);
		Atomics.notify(control, 0);
		while (Atomics.load(control, 0) !== 2);
		if (!control[1]) // (a worker given no memory)
			return 0;
		this.channel = channel >> 2;
		return 1;
	},

	mount(mount) {
		const create = (parent, name, mode, size, at) => {
			const node = FS.createNode(parent, name, mode);
			Object.assign(node, { size, at, node_ops: civ4Files.node_ops, stream_ops: civ4Files.stream_ops, contents: {} });
			if (parent)
				parent.contents[name] = node;
			return node;
		};
		const root = create(null, '/', 0o40555, 4096);
		let at = 0;
		for (const [path, size] of mount.opts.index) {
			const parts = path.split('/'), name = parts.pop();
			let folder = root;
			for (const part of parts)
				folder = folder.contents[part] ??= create(folder, part, 0o40555, 4096);
			create(folder, name, 0o100444, size, at);
			at += size;
		}
		return root;
	},

	node_ops: {
		getattr: node => ({ dev: 1, ino: node.id, mode: node.mode, nlink: 1, uid: 0, gid: 0, rdev: 0, size: node.size,
			atime: new Date(0), mtime: new Date(0), ctime: new Date(0), blksize: 4096, blocks: Math.ceil(node.size / 4096) }),
		// The game's files name each other in any case, as on Windows: a name not there as written is found without its case.
		lookup(parent, name) {
			parent.byLower ??= new Map(Object.entries(parent.contents).map(([n, node]) => [n.toLowerCase(), node]));
			const node = parent.byLower.get(name.toLowerCase());
			if (!node)
				throw new FS.ErrnoError(44); // ENOENT
			return node;
		},
		readdir: node => ['.', '..', ...Object.keys(node.contents)],
	},

	stream_ops: {
		read(stream, buffer, offset, length, position) {
			length = Math.max(0, Math.min(length, stream.node.size - position));
			for (let done = 0; done < length;) {
				const bytes = civ4Files.fetch(stream.node.at + position + done, Math.min(length - done, civ4Files.WINDOW),
					/\.bik$/i.test(stream.node.name) ? civ4Files.WINDOW : 1 << 16); // (a movie is read from end to end)
				if (!bytes.length)
					throw new FS.ErrnoError(29); // EIO
				buffer.set(bytes, offset + done);
				done += bytes.length;
			}
			return length;
		},
		llseek(stream, offset, whence) {
			const position = offset + (whence === 1 ? stream.position : whence === 2 ? stream.node.size : 0);
			if (position < 0)
				throw new FS.ErrnoError(28); // EINVAL
			return position;
		},
	},
};

Module['preRun'] = [].concat(Module['preRun'] || [], async () => {
	addRunDependency('civ4');
	try {
		await Module['oc4Mods']?.(Module['arguments']);
	} catch (e) {
		Module['oc4Ended']('The mod\'s files could not be loaded: ' + e.message);
		throw e;
	}
	civ4Files.shared = new SharedArrayBuffer(16 + civ4Files.WINDOW);
	const worker = new Worker('civ4-files-worker.js');
	worker.onmessage = ({ data }) => {
		if (data.error)
			Module['oc4Ended'](`The game's files could not be opened: ${data.error}.`);
		else if (!data.index)
			Module['oc4Ended']('The game\'s files are not in this browser any more. Choose the folder again.');
		else {
			Module.setStatus('Starting…');
			FS.mkdirTree('/civ4');
			FS.mount(civ4Files, { index: data.index }, '/civ4');
			FS.mkdirTree('/documents');
			FS.mount(IDBFS, { autoPersist: true }, '/documents');
			ENV.OC4_DOCUMENTS = '/documents';
			ENV.OC4_FONTS = '/civ4/Assets/res/Fonts'; // Sylfaen, the one font at hand
			// IDBFS stores what changes by itself, and takes the files it reads here for changes: it would store the first ones
			// while the others are still to come, and so delete those from the storage. Nothing is stored until all are read.
			civ4Stores().forEach(m => { m.idbPersistState = 'reading'; });
			FS.syncfs(true, async e => {
				civ4Stores().forEach(m => { m.idbPersistState = 0; });
				if (e)
					console.error('saved games:', e);
				FS.mkdirTree('/documents/My Games/Beyond the Sword/Saves'); // (BUG looks for it as it starts, before anything was saved)
				Module['oc4StorageRead']?.(); // (one syncfs reads every mount's storage, a mod's settings too)
				await Module['oc4Folder'].start();
				removeRunDependency('civ4');
			});
		}
	};
	worker.postMessage({ shared: civ4Files.shared, memory: wasmMemory });
});

// main() waits for the page through JSPI (the next frame, a pause, the graphics card), its call stack put aside meanwhile. A browser keeps a stack that
// was put aside until it has gone on to its end, and with it all of the program's memory: a wait that is open when the program is left has to end.
const civ4Waits = new Set(); // (how to end each that is open)
let civ4Gone = null; // the program is left: what its waits end with
if (typeof document !== 'undefined' && WebAssembly.Suspending) { // (the threads never wait this way)
	const Suspending = WebAssembly.Suspending;
	WebAssembly.Suspending = function (work) {
		return new Suspending((...args) => {
			if (civ4Gone)
				throw civ4Gone;
			const answer = work(...args);
			return typeof answer?.then !== 'function' ? answer : new Promise((go, end) => {
				civ4Waits.add(end);
				answer.then(go, end).finally(() => civ4Waits.delete(end));
			});
		});
	};
}

// The program is left for good: its threads end with it (WebWaits.cpp says why they have to be told), and main() ends where it waits. By a trap of
// WebAssembly's own: another error would run the destructors of all that main() has, and they wait for threads that are gone.
addEventListener('pagehide', ({ persisted }) => {
	if (persisted || typeof _oc4_left === 'undefined')
		return;
	Atomics.store(HEAP32, _oc4_left() >>> 2, 1);
	civ4Left = true; // (main()'s end is not the player's news)
	try {
		___trap();
	} catch (trap) {
		civ4Gone = trap;
	}
	for (const end of civ4Waits)
		end(civ4Gone);
});
addEventListener('unhandledrejection', e => civ4Gone && e.reason === civ4Gone && e.preventDefault());

// The folders kept in the browser's storage.
function civ4Stores() {
	return FS.getMounts(FS.root.mount).filter(m => m.idbPersistState !== undefined);
}

// The program started again with other arguments, or ended: a matter of the page around this frame (start.js), once the saves are stored. IDBFS
// does that by itself, and one more syncfs beside it could delete what the other just stored.
async function civ4Stored() {
	for (let i = 0; i < 1000 && civ4Stores().some(m => m.idbPersistState); ++i)
		await new Promise(resolve => setTimeout(resolve, 10));
}
let civ4Left = false; // (what comes first counts)
Module['startAgain'] = async args => {
	if (civ4Left)
		return;
	civ4Left = true;
	parent.oc4Page.start(args, civ4Stored());
};
// (the menu's line about a new version, and what notice.js waits for before the page is loaded again)
Module['oc4Renew'] = () => parent.oc4Page.notice.back();
Module['oc4Stored'] = civ4Stored;
Module['oc4Ended'] = async why => {
	if (civ4Left)
		return;
	civ4Left = true;
	await civ4Stored().catch(() => {});
	parent.oc4Page.ended(why);
};
