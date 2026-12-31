// In the browser: the player's Civ4 folder, copied once into the browser's storage, at /civ4; saves and settings at /documents.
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

// What the game reads, but for mods and the intro films (0.2 GB), which are not played.
function civ4Wanted(path) {
	return /^((Warlords|Beyond the Sword)\/)?(Assets|PublicMaps|Resource)\//i.test(path) && !/\/Movies\/Intros\//i.test(path);
}

// Whether the files are here, copied before the movies were among them.
async function civ4WithoutMovies() {
	try {
		const index = await (await navigator.storage.getDirectory()).getFileHandle('civ4.json');
		return !/\.bik"/i.test(await (await index.getFile()).text());
	} catch {
		return false; // (nothing copied yet)
	}
}

// The folder's files; none when `without`, the other button, is chosen.
function askForCiv4(message, without) {
	return new Promise(resolve => {
		const panel = document.createElement('div');
		panel.id = 'import';
		panel.innerHTML = '<p></p><label>Choose the folder… <input type="file" webkitdirectory hidden></label>';
		panel.firstChild.textContent = message;
		const input = panel.querySelector('input');
		if (without) {
			const button = document.createElement('button');
			button.textContent = without;
			button.onclick = () => {
				panel.remove();
				resolve(null);
			};
			panel.append(' ', button);
		}
		// The browser lists the whole folder before it hands it over.
		input.onclick = () => Module.setStatus('Reading the folder…');
		input.oncancel = () => Module.setStatus('');
		input.onchange = () => {
			const files = [...input.files].map(f => [f.webkitRelativePath.replace(/^[^/]*\//, ''), f]).filter(([path]) => civ4Wanted(path));
			panel.remove();
			resolve(files);
		};
		document.getElementById('start').prepend(panel);
	});
}

Module['preRun'] = [].concat(Module['preRun'] || [], () => {
	if (!Module['arguments'].length)
		Module['arguments'].push('--civ4', '/civ4', '--python-home', '/python', '--menu');
	civ4Files.shared = new SharedArrayBuffer(16 + civ4Files.WINDOW);
	const gigabytes = bytes => (bytes / 1e9).toFixed(2);
	const intro = 'openciv4 plays with the files of your own Civilization IV: Beyond the Sword. Choose the folder it is installed in ' +
		'(with Assets, Warlords and Beyond the Sword in it): its files are copied into this browser\'s storage, once, and are sent nowhere.';
	const worker = new Worker('civ4-files-worker.js');
	const ask = async (message, without) => {
		Module.setStatus('');
		for (;;) {
			const files = await askForCiv4(message, without);
			if (!files) {
				localStorage.setItem('oc4NoMovies', '1');
				Module.setStatus('Starting…');
				worker.postMessage({ shared: civ4Files.shared, memory: wasmMemory });
				return;
			}
			const has = folder => files.some(([path]) => path.startsWith(folder));
			if (has('Assets/') && has('Warlords/Assets/') && has('Beyond the Sword/Assets/')) {
				// A File's size is slow to ask for the first time (and to send unasked), and it holds the page up.
				let total = 0;
				for (let i = 0; i < files.length; i += 100) {
					Module.setStatus(`Reading the folder: ${i} of ${files.length} files`, i / files.length);
					await new Promise(resolve => setTimeout(resolve));
					for (const [, file] of files.slice(i, i + 100))
						total += file.size;
				}
				Module.setStatus('Copying the game\'s files…', 0);
				await navigator.storage.persist();
				worker.postMessage({ shared: civ4Files.shared, memory: wasmMemory, files, total });
				return;
			}
			message = 'That folder is not it: it has no Assets, Warlords/Assets and Beyond the Sword/Assets. ' + intro;
		}
	};
	addRunDependency('civ4');
	worker.onmessage = ({ data }) => {
		if (data.total)
			Module.setStatus(`Copying the game's files: ${gigabytes(data.done)} of ${gigabytes(data.total)} GB`, data.done / data.total);
		else if (data.storing)
			Module.setStatus('Storing the files…');
		else if (data.error)
			ask(`The game's files could not be copied or opened: ${data.error}. ${intro}`);
		else if (!data.index)
			ask(intro);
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
				await Module['oc4Folder'].start();
				removeRunDependency('civ4');
			});
		}
	};
	civ4WithoutMovies().then(missing => {
		if (missing && !localStorage.getItem('oc4NoMovies'))
			ask('The game\'s movies play here now, but your files were copied without them. Choose the folder of your Civilization IV: ' +
				'Beyond the Sword again to copy its files once more, with the movies (0.4 GB more).', 'Play without the movies');
		else
			worker.postMessage({ shared: civ4Files.shared, memory: wasmMemory });
	});
});

// The folders kept in the browser's storage.
function civ4Stores() {
	return FS.getMounts(FS.root.mount).filter(m => m.idbPersistState !== undefined);
}

// The program started again with other arguments is the page loaded again, once the saves are stored: IDBFS does that by
// itself, and one more syncfs beside it could delete what the other just stored.
Module['startAgain'] = async args => {
	for (let i = 0; i < 1000 && civ4Stores().some(m => m.idbPersistState); ++i)
		await new Promise(resolve => setTimeout(resolve, 10));
	location.search = new URLSearchParams(args.map(a => ['arg', a])).toString();
};
