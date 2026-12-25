// The rules of the player's own copy of the game (XML, Python, map scripts), sent to the server: gzip over file after file, each the
// length of its path, the path, its size, its bytes (rules.go).
async function sendRules(files, told) {
	const marker = 'Beyond the Sword/Assets/XML/', one = files.find(f => f.webkitRelativePath.includes('/' + marker));
	if (!one)
		throw new Error('This is not the folder of Civilization IV: Beyond the Sword. It has the folders Assets, Warlords and Beyond the Sword in it.');
	const above = one.webkitRelativePath.slice(0, one.webkitRelativePath.indexOf('/' + marker) + 1);
	const wanted = files.filter(f => f.webkitRelativePath.startsWith(above))
		.map(f => [f.webkitRelativePath.slice(above.length), f]).filter(([path]) => /^((Warlords|Beyond the Sword)\/)?(Assets|PublicMaps|Resource)\/.+\.(xml|py)$/i.test(path));
	const parts = [], number = n => new Uint32Array([n]); // (little endian, as every computer a browser runs on)
	for (const [i, [path, file]] of wanted.entries()) {
		const name = new TextEncoder().encode(path), bytes = await file.arrayBuffer();
		parts.push(number(name.length), name, number(bytes.byteLength), bytes);
		if (i % 50 === 0)
			told.textContent = `Reading the rules: ${i} of ${wanted.length} files`;
	}
	told.textContent = 'Sending the rules. The server then tries them…';
	const packed = await new Response(new Blob(parts).stream().pipeThrough(new CompressionStream('gzip'))).blob();
	const answer = await fetch('api/rules', { method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: packed });
	if (!answer.ok)
		throw new Error((await answer.json().catch(() => ({}))).error ?? 'The server did not take the files.');
}
