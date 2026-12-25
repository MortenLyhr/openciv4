// A page made for one mod (OC4_WEB_MOD_DIR): the mod's files are packed into the page at /mods/<name> and its game core
// is linked in. What it writes into its UserSettings is kept in the browser's storage.
Module['preRun'] = [].concat(Module['preRun'] || [], () => {
	const mod = '/mods/' + Module['oc4Mod'], settings = mod + '/UserSettings', packed = mod + '/UserSettings.packed';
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
	// The mod's files name each other in any case, as on Windows: one not there as written is found without its case.
	const folder = FS.lookupPath('/mods').node.node_ops;
	folder.lookup = (parent, name) => {
		const found = Object.keys(parent.contents).find(n => n.toLowerCase() === name.toLowerCase());
		if (found === undefined)
			throw new FS.ErrnoError(44); // ENOENT
		return parent.contents[found];
	};
	// (called by civ4-files.js once the storage is read)
	Module['oc4StorageRead'] = done => {
		// The packed files are there once their download is unpacked: the last one is a mark.
		const wait = setInterval(() => {
			if (!FS.analyzePath('/mods/ready').exists)
				return;
			clearInterval(wait);
			if (FS.analyzePath(packed).exists)
				fill(packed, settings);
			done();
		}, 50);
	};
});
