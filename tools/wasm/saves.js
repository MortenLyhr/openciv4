// In the browser: the saved games out of the page and into it, as files. A tab at the left edge opens the list: a save
// clicked is downloaded, one chosen (or dropped on the page) goes to the single player saves, where Load Game finds it.
// The files are copied as they are.
if (typeof document !== 'undefined') { // (the threads' workers run this file too)
	const SAVES = '/documents/My Games/Beyond the Sword/Saves', ENDING = '.CivBeyondSwordSave';
	const panel = document.createElement('div');
	panel.id = 'saves';
	panel.innerHTML = `<style>
	#saves { position: absolute; left: 0; top: 50%; transform: translateY(-50%); display: flex; align-items: center; font: 13px sans-serif; color: #ddd; }
	#saves > button { writing-mode: vertical-rl; padding: 10px 3px; border: 0; border-radius: 0 6px 6px 0; background: #1c2a4a; color: #ddd; opacity: .35; cursor: pointer; }
	#saves > button:hover, #saves.open > button { opacity: 1; }
	#saves > div { display: none; width: 24em; max-height: 70vh; overflow: auto; padding: 12px; background: #121a30f0; border: 1px solid #54627f; border-left: 0; }
	#saves.open > div { display: block; }
	#saves p { margin: 0 0 8px; }
	#saves label, #saves li { cursor: pointer; }
	#saves label { display: inline-block; padding: 5px 12px; border: 1px solid #888; border-radius: 4px; }
	#saves ul { list-style: none; margin: 10px 0 0; padding: 0; }
	#saves li { padding: 5px 4px; border-top: 1px solid #2c3a5a; overflow-wrap: anywhere; }
	#saves li:hover, #saves label:hover { background: #2a3d6b; }
	#saves small { display: block; color: #99a; }
</style><div><p></p><label>Add a saved game… <input type="file" multiple hidden></label><ul></ul></div><button>Saves</button>`;
	const text = panel.querySelector('p'), list = panel.querySelector('ul'), input = panel.querySelector('input');
	const HELP = 'Click a saved game to download it.';

	const find = (folder, into = []) => {
		for (const name of FS.analyzePath(folder).exists ? FS.readdir(folder) : []) {
			const path = `${folder}/${name}`;
			if (name === '.' || name === '..')
				continue;
			const { mode, mtime } = FS.stat(path);
			if (FS.isDir(mode))
				find(path, into);
			else if (name.toLowerCase().endsWith(ENDING.toLowerCase()))
				into.push({ path, name, mtime });
		}
		return into;
	};
	const show = message => {
		text.textContent = message;
		list.replaceChildren(...find(SAVES).sort((a, b) => b.mtime - a.mtime).map(({ path, name, mtime }) => {
			const item = document.createElement('li'), about = document.createElement('small');
			about.textContent = `${path.slice(SAVES.length + 1, -name.length - 1)}, ${mtime.toLocaleString()}`;
			item.append(name.slice(0, -ENDING.length), about);
			item.onclick = () => {
				const link = document.createElement('a');
				link.href = URL.createObjectURL(new Blob([FS.readFile(path)], { type: 'application/octet-stream' }));
				link.download = name;
				link.click();
				setTimeout(() => URL.revokeObjectURL(link.href), 60000);
			};
			return item;
		}));
	};
	const add = async files => {
		const added = [];
		for (const file of files) {
			if (!file.name.toLowerCase().endsWith(ENDING.toLowerCase()))
				continue;
			const bytes = new Uint8Array(await file.arrayBuffer()), stem = file.name.slice(0, -ENDING.length);
			let name = stem;
			for (let n = 2; FS.analyzePath(`${SAVES}/single/${name}${ENDING}`).exists; ++n)
				name = `${stem} (${n})`; // (no save is written over)
			FS.mkdirTree(`${SAVES}/single`);
			FS.writeFile(`${SAVES}/single/${name}${ENDING}`, bytes);
			added.push(name);
		}
		panel.classList.add('open');
		show(added.length ? `Added: ${added.join(', ')}. Load Game in the game's menu has it.` : `Only saved games (${ENDING}) can be added.`);
	};

	panel.querySelector(':scope > button').onclick = () => {
		if (panel.classList.toggle('open'))
			show(HELP);
		Module.canvas.focus(); // (the keys stay the game's)
	};
	input.onchange = () => add([...input.files]).then(() => { input.value = ''; Module.canvas.focus(); });
	addEventListener('dragover', e => e.preventDefault(), true);
	addEventListener('drop', e => {
		e.preventDefault();
		e.stopPropagation();
		if (panel.isConnected)
			add([...e.dataTransfer.files]);
	}, true);
	// (once the storage is read and the game runs)
	Module['onRuntimeInitialized'] = (before => () => {
		before?.();
		document.body.append(panel);
		Module['oc4Folder'].line().then(line => text.after(line));
	})(Module['onRuntimeInitialized']);
}
