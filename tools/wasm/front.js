// The first page as the game's opening menu: its lines and pages, the language, and the game's own picture, letters and pointer. Those are taken
// from the files the player has copied into this browser (civ4-files-worker.js); none of them comes with the page.
const oc4Front = {
	LINKS: {
		engine: 'https://github.com/bssth/openciv4', core: 'https://github.com/bssth/openciv4-dll', people: 'https://github.com/bssth/openciv4/graphs/contributors',
		thread: 'https://forums.civfanatics.com/threads/openciv4-clean-room-x64-engine-reimplementation.705223/', coffee: 'https://ko-fi.com/V7V51ZQ1RH',
		mine: 'https://github.com/MortenLyhr/openciv4', issues: 'https://github.com/MortenLyhr/openciv4/issues', bull64: 'https://github.com/MortenLyhr/BULL-x64', marble: 'https://github.com/MortenLyhr/blue-marble-civ4', betterstart: 'https://github.com/MortenLyhr/BetterStart',
		steam: 'https://store.steampowered.com/sub/4323', gog: 'https://www.gog.com/en/game/sid_meiers_civilization_iv_the_complete_edition', // (both: the Complete Edition)
		innoextract: 'https://constexpr.org/innoextract/',
		bug: 'https://sourceforge.net/projects/civ4bug/', bull: 'https://sourceforge.net/projects/civ4bull/',
		sdl: 'https://www.libsdl.org', python: 'https://www.python.org', pybind: 'https://github.com/pybind/pybind11', freetype: 'https://freetype.org', zlib: 'https://zlib.net',
		drlibs: 'https://github.com/mackron/dr_libs', emscripten: 'https://emscripten.org', ffmpeg: 'https://ffmpeg.org',
	},
	// The mods and add-ons whose licence we found (the credits say which). Any other the page has is named there as one without.
	LICENSED: ['BUG Mod', 'BULL', 'BUG + BULL', 'Better Start'],
	$: selector => document.querySelector(selector),
	dressed: null,

	begin() {
		for (const line of document.querySelectorAll('button.line'))
			this.arrows(line);
		for (const line of document.querySelectorAll('button[data-page]'))
			line.onclick = () => this.open(line.dataset.page);
		this.$('#back').onclick = () => this.open();
		new ResizeObserver(([{ target }]) => target.style.setProperty('--high', target.offsetHeight + 'px')).observe(this.$('#menu')); // (it stays above the bar)
		document.addEventListener('keydown', e => {
			if (oc4Page.main.hidden || e.ctrlKey || e.altKey || e.metaKey)
				return;
			if (e.key === 'Escape' && !this.$('#page').hidden)
				this.open();
			const step = { ArrowDown: 1, ArrowUp: -1 }[e.key], lines = [...document.querySelectorAll('button.line')].filter(l => l.offsetParent && !l.disabled);
			if (step && lines.length) {
				e.preventDefault();
				const at = lines.indexOf(document.activeElement);
				lines[at < 0 ? (step > 0 ? 0 : lines.length - 1) : (at + step + lines.length) % lines.length].focus();
			}
			if ((e.key === 'Enter' || e.key === ' ') && document.activeElement.matches('label')) {
				e.preventDefault();
				document.activeElement.click();
			}
		});
		this.select();
		for (const tab of document.querySelectorAll('#kinds button'))
			tab.onclick = () => this.kind(tab.dataset.kind);
		this.kind(/Mac/.test(navigator.platform) ? 'mac' : 'steam');
		for (const button of document.querySelectorAll('.path button'))
			button.onclick = async () => {
				await navigator.clipboard.writeText(button.previousElementSibling.textContent);
				button.textContent = oc4Words.say('Copied');
				setTimeout(() => { button.textContent = oc4Words.say('Copy'); }, 1500);
			};
		this.$('#files').addEventListener('change', () => this.open()); // (chosen from the guide: the menu shows how it goes)
		this.speak();
	},

	// One selection for the mouse and the keys, the focus, as the original's menus have it: what the mouse comes to is selected, and stays so when
	// the mouse leaves; the keys go on from there, and a mouse that lies still takes nothing back.
	select() {
		let place = '', last = null;
		document.addEventListener('pointermove', e => {
			const now = `${e.screenX},${e.screenY}`, still = now === place; // (browsers send a move without one when the page under the mouse changes)
			place = now;
			const thing = e.pointerType !== 'touch' && !still && e.target.closest?.('main :is(button:enabled, a, label.stone), #notice:focus-within button'); // (the notice over a game: only when it has the keys)
			if (thing && thing !== document.activeElement)
				thing.focus({ preventScroll: true });
		});
		document.addEventListener('focusin', e => { last = e.target; });
		// (a click beside everything takes the focus away in every browser, and Safari's on a button too)
		document.addEventListener('click', () => {
			if (!oc4Page.main.hidden && document.activeElement === document.body)
				last?.focus({ preventScroll: true });
		});
	},

	// The guide to the game's folder: for Steam's copy, GOG's, or on a Mac.
	kind(name) {
		for (const tab of document.querySelectorAll('#kinds button'))
			tab.setAttribute('aria-selected', tab.dataset.kind === name);
		for (const part of document.querySelectorAll('#guide section'))
			part.hidden = part.dataset.kind !== name;
	},

	// (a word with the arrows beside it: they are elements, so that the word can be read and set alone)
	arrows(line) {
		const word = document.createElement('span');
		if (line.hasAttribute('data-say')) {
			word.dataset.say = '';
			line.removeAttribute('data-say');
		}
		word.append(...line.childNodes);
		line.append(word, ...[0, 1, 2, 0, 1, 2].map(n => { const i = document.createElement('i'); i.style.setProperty('--n', n); return i; }));
	},

	speak() {
		oc4Words.find();
		oc4Words.fill(document, this.LINKS);
		this.news();
		const list = this.$('#language');
		list.replaceChildren(...oc4Words.names.map((name, i) => {
			const line = document.createElement('button');
			line.className = i === oc4Words.now ? 'line now' : 'line';
			line.textContent = name;
			line.lang = oc4Words.codes[i];
			line.ariaCurrent = i === oc4Words.now;
			this.arrows(line);
			line.onclick = () => { oc4Words.choose(i); this.speak(); oc4Page.greet(...this.said ?? []); Module['oc4Folder'].show(); this.open(); };
			return line;
		}));
	},

	// The mods on the page (not those from the player's own copy of the game) whose licence we did not find.
	unlicensed() {
		const { mods = [], addOns = [] } = oc4Page.ownPacks ?? {}, names = [...mods, ...addOns].filter(m => !this.LICENSED.includes(m.name)).map(m => m.label ?? m.name), line = this.$('#unlicensed');
		line.hidden = !names.length;
		line.textContent = oc4Words.say(`We have not found a licence for: ${names.join(', ')}.`);
	},

	// The version in the bar, and the page about what each one brought.
	news() {
		this.unlicensed();
		const { version, releases = [] } = oc4Page.versions ?? {}, button = this.$('#version');
		button.hidden = !version;
		button.textContent = version ?? '';
		button.title = oc4Words.say('What is new');
		Object.assign(this.$('#privacy'), { hidden: !oc4Page.packs?.privacy, textContent: oc4Words.say('Privacy') });
		this.$('#news').replaceChildren(...releases.flatMap(({ version, date, new: lines }) => {
			const title = document.createElement('h3'), list = document.createElement('ul');
			title.textContent = `${version}, ${new Date(date + 'T12:00').toLocaleDateString(oc4Words.codes[oc4Words.now], { dateStyle: 'long' })}`;
			list.append(...lines.map(text => { const line = document.createElement('li'); line.textContent = oc4Words.say(text); return line; }));
			return [title, list];
		}));
	},

	// One of the pages beside the menu ('saves', 'language', 'credits', 'news'), or the menu.
	open(name) {
		const page = this.$('#page'), before = this.last;
		page.hidden = this.$('#back').hidden = !name;
		this.$('#menu').hidden = !!name;
		this.last = name;
		if (!name && !before && this.$('#menu').contains(document.activeElement))
			return; // (greeted again, after another language: what is selected stays)
		if (!name)
			return document.querySelector(before ? `button[data-page=${before}]` : '#play').focus();
		page.className = `glass ${['credits', 'guide', 'news'].includes(name) ? '' : 'short'} ${name === 'language' ? 'lines' : ''}`;
		for (const inner of page.querySelectorAll(':scope > div'))
			inner.hidden = inner.id !== name;
		page.querySelector('h2').textContent = name === 'news' ? oc4Words.say('What is new') : document.querySelector(`button[data-page=${name}] span`).textContent;
		page.querySelector(':scope > div:not([hidden])').scrollTop = 0;
		(page.querySelector(':scope > div:not([hidden]) .now') ?? this.$('#back')).focus();
	},

	// ---------------------------------------------------------------- the game's own

	// Once its files are here (again and again asked, done once). Whatever is not as thought leaves the page as it is.
	dress() {
		return this.dressed ??= this.take().catch(e => console.warn('the menu\'s picture:', e.message));
	},

	async take() {
		const root = await navigator.storage.getDirectory(), index = JSON.parse(await (await (await root.getFileHandle('civ4.json')).getFile()).text());
		const pack = await (await root.getFileHandle('civ4.pack')).getFile(), places = new Map();
		let at = 0;
		for (const [path, size] of index) {
			places.set(path.toLowerCase(), [at, size]);
			at += size;
		}
		// (the last of the three games that has it is the one the game takes)
		const read = async path => {
			const place = ['beyond the sword/', 'warlords/', ''].map(game => places.get(`${game}assets/${path}`)).find(Boolean);
			if (!place)
				throw new Error('no ' + path);
			return pack.slice(place[0], place[0] + place[1]).arrayBuffer();
		};
		read('res/fonts/sylfaen.ttf').then(async bytes => document.fonts.add(await new FontFace('Civ4', bytes).load())).catch(() => {});
		read('res/cursors/pointer.ani').then(bytes => this.pointer(bytes)).catch(() => {});
		// The opening menu's scene (Classical Main Menu/CIV4MainMenuBG.nif): the picture with the dome, and the sky behind it.
		const [duomo, sky] = await Promise.all(['duomo3', 'sky'].map(async name => this.picture(await read(`art/interface/classical main menu/${name}.dds`))));
		const canvas = this.$('#theirs canvas');
		canvas.width = duomo.width;
		canvas.height = duomo.height;
		canvas.getContext('2d').putImageData(duomo, 0, 0);
		// (the sky and its mirror picture, so that its ends meet as it drifts by)
		const both = new OffscreenCanvas(sky.width * 2, sky.height), pen = both.getContext('2d');
		pen.putImageData(sky, 0, 0);
		pen.translate(sky.width * 2, 0);
		pen.scale(-1, 1);
		pen.drawImage(both, 0, 0, sky.width, sky.height, 0, 0, sky.width, sky.height);
		const url = URL.createObjectURL(await both.convertToBlob());
		await Object.assign(new Image(), { src: url }).decode();
		this.$('#theirs .sky').style.backgroundImage = `url(${url})`;
		this.$('#theirs').hidden = false;
		this.$('#ours').hidden = true;
	},

	// A DDS file's largest picture, DXT1 or DXT5 (Microsoft's documentation of block compression: BC1, BC3).
	picture(bytes) {
		const head = new DataView(bytes), height = head.getUint32(12, true), width = head.getUint32(16, true), kind = head.getUint32(84, true);
		const alpha = kind === 0x35545844;
		if (head.getUint32(0, true) !== 0x20534444 || !alpha && kind !== 0x31545844)
			throw new Error('another kind of picture');
		const out = new ImageData(width, height), pixels = new Uint32Array(out.data.buffer), colours = new Uint32Array(4), alphas = new Uint8Array(8);
		const part = c => [(c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31];
		let at = 128;
		for (let y = 0; y < height; y += 4)
			for (let x = 0; x < width; x += 4) {
				let low = 0, high = 0;
				if (alpha) {
					const [a, b] = [alphas[0], alphas[1]] = [head.getUint8(at), head.getUint8(at + 1)];
					for (let i = 1; i < 7; ++i)
						alphas[i + 1] = a > b ? ((7 - i) * a + i * b) / 7 : i < 5 ? ((5 - i) * a + i * b) / 5 : i === 5 ? 0 : 255;
					low = head.getUint32(at + 2, true) & 0xffffff;
					high = head.getUint32(at + 4, true) >>> 8;
					at += 8;
				}
				const c0 = head.getUint16(at, true), c1 = head.getUint16(at + 2, true), bits = head.getUint32(at + 4, true), a = part(c0), b = part(c1);
				at += 8;
				const four = alpha || c0 > c1, mix = (m, n) => a.reduce((sum, v, i) => sum | Math.round((v * m + b[i] * n) / (m + n)) << 8 * i, 0);
				[colours[0], colours[1], colours[2], colours[3]] = [mix(1, 0), mix(0, 1), four ? mix(2, 1) : mix(1, 1), four ? mix(1, 2) : 0];
				for (let i = 0; i < 16; ++i) {
					const k = bits >>> 2 * i & 3, opaque = alpha ? alphas[(i < 8 ? low : high) >>> 3 * (i & 7) & 7] : !four && k === 3 ? 0 : 255;
					pixels[(y + (i >> 2)) * width + x + (i & 3)] = (colours[k] | opaque << 24) >>> 0;
				}
			}
		return out;
	},

	// A Windows pointer that moves (RIFF, its pictures are "icon" chunks, each a whole .cur file): the first of them.
	pointer(bytes) {
		const text = new TextDecoder('latin1').decode(bytes), at = text.indexOf('icon', text.indexOf('fram')), view = new DataView(bytes);
		if (at < 0)
			return;
		const cursor = bytes.slice(at + 8, at + 8 + view.getUint32(at + 4, true));
		document.documentElement.style.cursor = `url(${URL.createObjectURL(new Blob([cursor], { type: 'image/x-icon' }))}), default`;
	},
};
