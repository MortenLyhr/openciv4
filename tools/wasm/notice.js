// The notice that a new version is out (start.js finds it, look()). In the main menu a band at the top, and after "Later" the menu's own line at
// the foot (oc4menu.py); in a game a small tab at the right, which opens a card. It is part of the page, over the game's frame: only the notice
// itself takes clicks, and the keys stay the game's. The program says where the player is: standing(), from main.cpp and oc4menu.py.
const oc4Notice = {
	where: '',      // 'menu', 'alone' (a game this player can save and leave as they like), 'shared' (multiplayer)
	covered: false, // a window or another page of the game's is up: nothing is shown
	aside: false,   // "Later", until the menu comes up anew
	told: '',       // the version the player knows of: not told of again in a game
	shape: 'tab',   // in a game: 'tab', 'card', 'ask' (save first?)
	all: false,     // the band with all that is new
	busy: '',       // what is being done, over everything
	said: '',       // why it was not
	wanted: '',     // the save the program is to make (its name)
	drawn: '',
	saving: null,
	box: document.querySelector('#notice'),

	begin() {
		for (const what of ['mousedown', 'pointerdown'])
			this.box.addEventListener(what, e => e.preventDefault()); // (the keys stay with the game)
		this.box.addEventListener('keydown', e => {
			if (e.key === 'Escape' && !this.busy)
				this.shape === 'ask' && this.where === 'alone' ? this.to('card') : this.to('tab');
			if (e.key === 'Tab') { // (from one button to the next, and not away)
				const buttons = [...this.box.querySelectorAll('button')], at = buttons.indexOf(document.activeElement) + (e.shiftKey ? -1 : 1);
				e.preventDefault();
				buttons.at(at % buttons.length)?.focus();
			}
		});
	},

	// ---------------------------------------------------------------- what the program says

	standing(where, covered) {
		if (where === this.where && covered === this.covered)
			return;
		if (where !== this.where) {
			this.shape = 'tab';
			this.aside = this.all = false;
			this.said = '';
			if (where === 'menu' && this.where)
				oc4Page.look();
		}
		[this.where, this.covered] = [where, covered];
		this.draw();
	},
	// (the program is taken away, or another comes)
	gone() {
		this.saving?.('');
		this.wanted = this.busy = '';
		this.standing('', false);
	},
	line() { return this.where === 'menu' && this.aside ? oc4Page.newer : ''; }, // (Updates.cpp)
	back() { // (a click on that line)
		this.aside = false;
		this.draw();
	},
	saved(path, size) { this.saving?.(path && { path, size }); }, // (main.cpp; '' it could not)

	// ---------------------------------------------------------------- what the player chooses

	to(shape) {
		this.shape = shape;
		this.said = '';
		this.draw();
		if (shape === 'ask')
			this.box.querySelector('button').focus();
		else
			this.leave();
	},
	leave() { oc4Page.frame?.contentWindow?.focus(); },
	later() { // (in a game: until the menu)
		this.told = oc4Page.newer;
		this.aside = this.where === 'menu';
		this.all = false;
		this.draw();
		this.leave();
	},
	doing(what) {
		this.busy = what;
		this.draw();
	},
	not(why) {
		this.busy = '';
		this.said = why;
		if (this.shape === 'ask')
			this.shape = 'card';
		this.draw();
		this.leave();
	},

	// The new version, if the site has it whole: asked before anything is left, so that no page is lost to a connection that is gone.
	async update(save) {
		const frame = oc4Page.frame, version = oc4Page.newer, here = () => oc4Page.frame === frame;
		this.said = '';
		this.doing(oc4Words.say(`Asking for OpenCiv4 ${version}…`));
		const is = await oc4Page.ready(version);
		if (!here())
			return;
		if (is !== 'yes')
			return this.not(oc4Words.say(is === 'no' ? `OpenCiv4 ${version} is not quite there yet. Play on, and try again in a few minutes.` : 'openciv4.org cannot be reached right now. Play on, and try later.'));
		let args = ['--menu'];
		if (save) {
			this.doing(oc4Words.say('Your game is being saved…'));
			const kept = await this.keep(frame, version).catch(e => console.warn('the save before the update:', e));
			if (!here())
				return;
			if (!kept)
				return this.not(oc4Words.say('The game could not be saved, so nothing was updated.'));
			args = ['--play', '--load', kept];
		} else if (!await this.stored(frame))
			return this.not(oc4Words.say('The game could not be saved, so nothing was updated.'));
		this.doing(oc4Words.say(`Loading OpenCiv4 ${version}…`));
		const last = oc4Page.arguments, mod = last.indexOf('--mod');
		oc4Page.renew(mod < 0 ? args : [...args, '--mod', last[mod + 1]]);
	},
	stored: frame => Promise.race([frame.contentWindow.Module['oc4Stored']().then(() => true), new Promise(resolve => setTimeout(resolve, 20000, false))]),

	// The game in a save of its own; its path, once the browser has really put it away.
	async keep(frame, version) {
		const save = await new Promise(resolve => {
			this.saving = resolve;
			this.wanted = `Before ${version}`; // (main.cpp takes it, at the player's turn)
			setTimeout(resolve, 90000, '');
		}).finally(() => { this.saving = null; this.wanted = ''; });
		if (!save || !await this.stored(frame))
			return '';
		const base = await new Promise((resolve, reject) => {
			const ask = indexedDB.open('/documents');
			ask.onupgradeneeded = () => ask.transaction.abort(); // (it is the program's to make)
			ask.onsuccess = () => resolve(ask.result);
			ask.onerror = () => reject(ask.error);
		});
		try {
			const file = await new Promise((resolve, reject) => {
				const ask = base.transaction('FILE_DATA').objectStore('FILE_DATA').get(save.path);
				ask.onsuccess = () => resolve(ask.result);
				ask.onerror = () => reject(ask.error);
			});
			return file?.contents?.length === save.size && save.size ? save.path : '';
		} finally {
			base.close();
		}
	},

	// ---------------------------------------------------------------- the picture

	// The lines of the versions since this one, the newest first, in the player's language (page.mjs sends them with the number: this page is older than its words).
	news() {
		const { releases = [], says = [] } = oc4Page.site ?? {};
		return releases.filter(r => oc4Page.above(r.version, oc4Page.version)).flatMap(r => r.new).map(text => says.find(line => line[0] === text)?.[oc4Words.now] ?? oc4Words.say(text));
	},

	draw() {
		const version = oc4Page.newer, { where } = this, say = text => oc4Words.say(text);
		const kind = this.busy ? 'busy' : !version || !where || this.covered || oc4Page.starting() ? '' : where === 'menu' ? this.aside ? '' : 'band' : this.told === version ? '' :
			where === 'shared' && this.shape === 'ask' ? 'card' : this.shape;
		const now = JSON.stringify([kind, version, where, this.all, this.busy, this.said, oc4Words.now]);
		if (now === this.drawn)
			return;
		this.drawn = now;
		const make = (name, style, ...inner) => { const e = document.createElement(name); e.className = style; e.append(...inner.filter(Boolean)); return e; };
		const button = (text, act, style = 'stone') => { const b = make('button', style, text); b.type = 'button'; b.onclick = act; return b; };
		const title = make('b', '', say(`OpenCiv4 ${version} is out`)), news = this.news(), said = this.said && make('p', 'trouble', this.said);
		const list = lines => lines.length > 0 && make('ul', '', ...lines.map(l => make('li', '', l))), other = oc4Page.otherRules();
		const row = (...buttons) => make('div', 'row', ...buttons);
		this.box.className = kind;
		this.box.hidden = !kind;
		this.box.setAttribute('role', kind === 'ask' ? 'dialog' : 'status');
		this.box.setAttribute('aria-label', say(`OpenCiv4 ${version} is out`));
		if (kind === 'band')
			this.told = version;
		this.box.replaceChildren(...{
			'': () => [],
			busy: () => [make('div', 'plate', this.busy)],
			band: () => [make('div', 'text', title, make('span', 'quiet', ' ' + say(`You have ${oc4Page.version}.`)), this.all ? list(news) : make('p', '', news[0] ?? '', ' ',
				news.length > 1 && button(say('What is new'), () => { this.all = true; this.draw(); }, 'plain')), other && make('p', 'quiet', say('Everybody in a multiplayer game needs the same version.')), said),
			row(button(say('Update now'), () => this.update(false)), button(say('Later'), () => this.later(), 'plain'))],
			tab: () => [button(say(`${version} is out`) + ' ▾', () => this.to('card'), 'pill')],
			card: () => [this.fold(button), title, list(news.slice(0, 2)), where === 'shared' && make('p', 'quiet',
				say(other ? `This game goes on with ${oc4Page.version}. Do not load the page again before it is over.` : 'This game goes on as it is. Update when you are back in the menu.')), said,
			where === 'shared' ? row(button(say('Remind me in the menu'), () => this.later())) :
				row(button(say('Update now'), () => this.to('ask')), button(say('Remind me in the menu'), () => this.later(), 'plain'))],
			ask: () => [make('b', '', say('Save your game first?')), row(button(say('Save and update'), () => this.update(true)), button(say('Update without saving'), () => this.update(false), 'plain'),
				button(say('Cancel'), () => this.to('card'), 'plain')), make('p', 'quiet', say('Without saving, what you played since the last save is lost.'))],
		}[kind]().filter(Boolean));
	},
	fold(button) {
		const b = button('▴', () => this.to('tab'), 'fold');
		b.setAttribute('aria-label', oc4Words.say('Fold'));
		return b;
	},
};
oc4Notice.begin();
