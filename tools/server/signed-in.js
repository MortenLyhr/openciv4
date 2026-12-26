// The window beside the game in which the player signed in: the server sends it back here with a code. That is exchanged for the player's key,
// which the page keeps for that server; the game hears of it (tools/wasm/servers.js), and the window closes.
const problems = {
	steam: 'Steam did not confirm who you are. Try again.',
	discord: 'Discord did not confirm who you are. Try again. If it stays like this, whoever runs this server has to look at its Discord settings.',
	cancelled: 'You did not sign in.', again: 'Signing in took too long. Try again.', blocked: 'You are blocked on this server.',
	taken: 'That account already belongs to another player here.', setup: 'This server is still being set up. Only its setup link lets you in now.',
};
(async () => {
	const hash = new URLSearchParams(location.hash.slice(1)), journey = JSON.parse(localStorage.getItem('oc4-journey') ?? 'null');
	history.replaceState(null, '', location.pathname);
	localStorage.removeItem('oc4-journey');
	let problem = '';
	try {
		if (!journey)
			throw new Error('Signing in did not begin in this browser. Choose the server in the game, in Multiplayer.');
		if (hash.get('server') !== journey.at) // (a server must not get the code of another)
			throw new Error(`You went to ${new URL(journey.at).host} to sign in, but another server answered. Nothing was sent to it.`);
		if (!hash.has('code'))
			throw new Error(problems[hash.get('problem')] ?? 'You did not sign in.');
		const key = localStorage.getItem('oc4-key ' + journey.at);
		const answer = await fetch(`${journey.at}/api/v1/key`, { method: 'POST', headers: { 'Content-Type': 'application/json', ...(key && { Authorization: 'Bearer ' + key }) },
			body: JSON.stringify({ Code: hash.get('code'), Verifier: journey.verifier }) }).catch(() => { throw new Error('The server cannot be reached.'); });
		const what = await answer.json();
		if (!answer.ok)
			throw new Error(what.error ?? 'The server did not answer.');
		localStorage.setItem('oc4-key ' + journey.at, what);
		localStorage.setItem('oc4-server', journey.at);
	} catch (e) {
		problem = e.message;
	}
	document.getElementById('said').textContent = (problem || 'You are signed in.') + ' You can close this window: the game goes on where it was.';
	new BroadcastChannel('oc4-signed-in').postMessage({ at: journey?.at, problem });
	if (!problem)
		setTimeout(close, 300);
})();
