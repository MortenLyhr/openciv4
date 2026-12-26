// A server's game has its link to the lobby on standard input and output (Door.h): what it says goes to the error output.
if (process.env.OC4_DOOR)
	Module['print'] = Module['printErr'] = text => process.getBuiltinModule('fs').writeSync(2, text + '\n');

// Emscripten's NODEFS asks for the file constants by a way Node refuses when it runs with --permission.
if (process.permission) {
	process.binding = () => ({ fs: process.getBuiltinModule('fs').constants });
	delete process.kill; // (the one thing --permission lets through: signals to the user's other programs)
	delete process._kill;
}

// Under Node: OC4_MOUNTS="/guest=host folder;..." mounts host folders, then the program runs in /work (the working folder).
Module['preRun'] = [].concat(Module['preRun'] || [], () => {
	const mounts = (process.env.OC4_MOUNTS || '').split(';').filter(Boolean).map(m => m.split(/=(.*)/s));
	// (Node's own refusals, when it runs with --permission, have a code the C library does not know)
	const code = NODEFS.convertNodeCode;
	NODEFS.convertNodeCode = e => e.code === 'ERR_ACCESS_DENIED' ? 2 : code(e); // EACCES
	for (const [guest, host] of mounts.concat([['/work', process.cwd()]])) {
		FS.mkdirTree(guest);
		FS.mount(NODEFS, { root: host }, guest);
	}
	FS.chdir('/work');
	for (const name of ['OC4_TRIAL_THREAD', 'OC4_DOOR', 'OC4_DOCUMENTS', 'OC4_MP_LOG', 'OC4_REFEREE_KEY'])
		if (process.env[name])
			ENV[name] = process.env[name];
});
