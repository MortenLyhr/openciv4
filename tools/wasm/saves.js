// In the browser: the saved games out of the page and into it, as files. The menu's Load Game page opens the list (its button Files): a save
// clicked is downloaded, one chosen (or dropped on the page) goes to the single player saves, where Load Game finds it.
// The files are copied as they are.
if (typeof document !== 'undefined') { // (the threads' workers run this file too)
	const SAVES = '/documents/My Games/Beyond the Sword/Saves', ENDING = '.CivBeyondSwordSave';
	const panel = document.createElement('div');
	panel.id = 'saves';
	panel.innerHTML = `<style>
	#saves { position: absolute; inset: 0; display: none; align-items: center; justify-content: center; background: #0008; font: 13px sans-serif; color: #ddd; }
	#saves.open { display: flex; }
	#saves > div { width: 32em; max-width: 90vw; max-height: 80vh; overflow: auto; padding: 16px; background: #121a30; border: 1px solid #54627f; border-radius: 6px; }
	#saves button.close { float: right; padding: 5px 12px; border: 1px solid #888; border-radius: 4px; background: none; color: inherit; font: inherit; cursor: pointer; }
	#saves p { margin: 0 0 8px; }
	#saves label, #saves li { cursor: pointer; }
	#saves label { display: inline-block; padding: 5px 12px; border: 1px solid #888; border-radius: 4px; }
	#saves ul { list-style: none; margin: 10px 0 0; padding: 0; }
	#saves li { padding: 5px 4px; border-top: 1px solid #2c3a5a; overflow-wrap: anywhere; }
	#saves li:hover, #saves label:hover, #saves button.close:hover { background: #2a3d6b; }
	#saves p.kept { margin: 14px 0 0; } #saves p.kept label { display: block; padding: 0; border: 0; }
	#saves small { display: block; color: #99a; }
</style><div><button class="close">Close</button><p></p><label>Add a saved game… <input type="file" multiple hidden></label><ul></ul><p class="kept"></p><ul class="kept"></ul></div>`;
	const text = panel.querySelector('p'), list = panel.querySelector('ul'), keptText = panel.querySelector('p.kept'), keptList = panel.querySelector('ul.kept'), input = panel.querySelector('input');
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
	// The second place, on the server: what lies there can be brought back, on another computer too.
	const kept = Module['oc4Kept'];
	const showKept = async () => {
		keptList.replaceChildren();
		if (!kept.key()) {
			keptText.textContent = Module['oc4Lobby'] ? 'Sign in to a server in Multiplayer, and the games you save here are kept there too.' : '';
			return;
		}
		const label = document.createElement('label'), tick = document.createElement('input'), state = document.createElement('span');
		tick.type = 'checkbox';
		tick.checked = kept.on();
		tick.onchange = () => { localStorage.setItem('oc4SavesKept', tick.checked ? '1' : ''); kept.from(Date.now()); kept.trouble = ''; showKept(); };
		label.append(tick, ` Keep the games I save here on ${kept.host()} too`);
		keptText.replaceChildren(label, state);
		try {
			const all = await kept.list();
			state.textContent = kept.trouble ? `The last one did not get there: ${kept.trouble}.` : all.length ? 'There now (click one to bring it here):' : 'None is there yet.';
			keptList.replaceChildren(...all.map(({ id, path, time }) => {
				const item = document.createElement('li'), about = document.createElement('small'), name = path.split('/').pop();
				about.textContent = `${path.slice(0, -name.length - 1)}, ${new Date(time).toLocaleString()}`;
				item.append(name.slice(0, -ENDING.length), about);
				item.onclick = async () => {
					state.textContent = 'Bringing it here…';
					try {
						await add([new File([await kept.get(id)], name)]);
					} catch (e) {
						state.textContent = `It did not come: ${e.message}.`;
					}
				};
				return item;
			}));
		} catch (e) {
			state.textContent = `${kept.host()}: ${e.message}.`;
		}
	};
	kept.shows = () => { if (panel.classList.contains('open')) showKept(); };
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
			++put;
		}
		panel.classList.add('open');
		show(added.length ? `Added: ${added.join(', ')}. Load Game in the game's menu has it.` : `Only saved games (${ENDING}) can be added.`);
	};

	const close = () => { panel.classList.remove('open'); Module.canvas.focus(); };
	panel.querySelector('button.close').onclick = close;
	panel.onclick = e => { if (e.target === panel) close(); };
	addEventListener('keydown', e => {
		if (!panel.classList.contains('open'))
			return;
		e.stopImmediatePropagation(); // (none of the menu's)
		if (e.key === 'Escape')
			close();
	}, true);
	// (for the menu, oc4menu.py: opens the list; how many saves were put in so far)
	let put = 0;
	Module['oc4Files'] = open => {
		if (open) {
			panel.classList.add('open');
			show(HELP);
			showKept();
		}
		return put;
	};
	input.onchange = () => add([...input.files]).then(() => { input.value = ''; });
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
		kept.start();
		Module['oc4Folder'].line().then(line => text.after(line));
	})(Module['onRuntimeInitialized']);
}
