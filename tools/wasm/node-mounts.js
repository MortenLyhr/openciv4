// Under Node: OC4_MOUNTS="/guest=host folder;..." mounts host folders, then the program runs in /work (the working folder).
Module['preRun'] = [].concat(Module['preRun'] || [], () => {
	const mounts = (process.env.OC4_MOUNTS || '').split(';').filter(Boolean).map(m => m.split(/=(.*)/s));
	for (const [guest, host] of mounts.concat([['/work', process.cwd()]])) {
		FS.mkdirTree(guest);
		FS.mount(NODEFS, { root: host }, guest);
	}
	FS.chdir('/work');
	if (process.env.OC4_TRIAL_THREAD)
		ENV.OC4_TRIAL_THREAD = '1';
});
