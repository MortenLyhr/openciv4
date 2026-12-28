// Civ4's files in the origin private file system: civ4.pack holds them one after another, civ4.json their [path, size].
const PIECE = 8 << 20;

// Safari's handles have no read-only mode: one locks the file for every other program and tab. The program before this one may still be on its
// way out (serve), so it is tried again for some seconds.
async function openPack(root, options) {
	const file = await root.getFileHandle('civ4.pack', options);
	for (const start = Date.now(); ;) {
		try {
			return await file.createSyncAccessHandle({ mode: options?.create ? 'readwrite' : 'read-only' });
		} catch (e) {
			if (!['NoModificationAllowedError', 'InvalidStateError'].includes(e.name)) // (Safari's name for it is the second)
				throw e;
			if (Date.now() - start > 5000)
				throw new Error('the game is open in another tab or window of this browser');
			await new Promise(resolve => setTimeout(resolve, 50));
		}
	}
}

async function readIndex(root) {
	try {
		const index = JSON.parse(await (await (await root.getFileHandle('civ4.json')).getFile()).text());
		return { index, pack: await openPack(root) };
	} catch (e) {
		if (e.name !== 'NotFoundError')
			throw e;
		return null;
	}
}

// The same folder chosen again, for what an earlier page did not copy: only that is written, after the rest, and the index of before holds until then.
// (null: nothing is there, or another game's files are: a file is gone or has another size)
async function missing(root, files) {
	const sizes = new Map(files.map(([path, file]) => [path.toLowerCase(), file.size]));
	const text = await root.getFileHandle('civ4.json').then(f => f.getFile()).then(f => f.text()).catch(() => ''), index = text ? JSON.parse(text) : [];
	if (!index.length || index.some(([path, size]) => sizes.get(path.toLowerCase()) !== size))
		return null;
	const there = new Set(index.map(([path]) => path.toLowerCase()));
	return { index, end: index.reduce((sum, [, size]) => sum + size, 0), files: files.filter(([path]) => !there.has(path.toLowerCase())) };
}

async function importFiles(root, files, total, add) {
	const more = add ? await missing(root, files) : null;
	if (more) {
		files = more.files;
		total = files.reduce((sum, [, file]) => sum + file.size, 0);
	} else // (the index goes first and comes back last: an import cut short leaves none)
		await root.removeEntry('civ4.json').catch(e => { if (e.name !== 'NotFoundError') throw e; });
	const pack = await openPack(root, { create: true });
	try {
		pack.truncate(more?.end ?? 0);
		const pieces = [];
		let at = more?.end ?? 0;
		for (const [, file] of files)
			for (let start = 0; start < file.size; start += PIECE) {
				pieces.push({ file, start, at });
				at += Math.min(PIECE, file.size - start);
			}
		for (let i = 0; i < pieces.length; i += 8) {
			const group = pieces.slice(i, i + 8);
			const bytes = await Promise.all(group.map(p => p.file.slice(p.start, p.start + PIECE).arrayBuffer()));
			group.forEach((p, k) => {
				if (pack.write(bytes[k], { at: p.at }) !== bytes[k].byteLength)
					throw new Error('the browser storage is full');
			});
			postMessage({ done: group.at(-1).at + bytes.at(-1).byteLength - (more?.end ?? 0), total });
		}
		postMessage({ storing: true });
		pack.flush();
	} finally {
		pack.close();
	}
	const index = await (await root.getFileHandle('civ4.json', { create: true })).createSyncAccessHandle();
	index.truncate(0);
	index.write(new TextEncoder().encode(JSON.stringify([...more?.index ?? [], ...files.map(([path, file]) => [path, file.size])])));
	index.close();
}

// Answers the page's reads for good: control is [state (1 asked, 2 answered), length], then the offset. It waits a short while at a time, as
// Safari does not end a worker in the middle of a wait: the program would be gone, and its worker keep the files locked.
function serve(pack, shared) {
	const control = new Int32Array(shared, 0, 2), offset = new Float64Array(shared, 8, 1);
	for (;;) {
		Atomics.wait(control, 0, 0, 100);
		Atomics.wait(control, 0, 2, 100);
		if (Atomics.load(control, 0) !== 1)
			continue;
		control[1] = pack.read(new Uint8Array(shared, 16, control[1]), { at: offset[0] });
		Atomics.store(control, 0, 2);
	}
}

onmessage = async ({ data }) => {
	try {
		const root = await navigator.storage.getDirectory();
		if (data.files)
			await importFiles(root, data.files, data.total, data.add);
		const found = await readIndex(root);
		postMessage({ index: found?.index ?? null });
		if (found && !data.shared) // (only copied, by start.js)
			found.pack.close();
		else if (found)
			serve(found.pack, data.shared);
	} catch (e) {
		postMessage({ error: e.message });
	}
};
