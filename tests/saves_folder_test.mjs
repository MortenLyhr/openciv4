// The page's copy of the saves to the player's disk (tools/wasm/saves-folder.js): which files it takes.
import { readFileSync } from 'node:fs';

const files = {
	'/documents/My Games/openciv4/Saves/single/a.CivBeyondSwordSave': 1,
	'/documents/My Games/openciv4/Saves/multi/joined-42.CivBeyondSwordSave': 1,
	'/documents/My Games/openciv4/Saves/Multi/from-server-42.CivBeyondSwordSave': 1,
	'/documents/My Games/openciv4/Saves/multiplayer/b.CivBeyondSwordSave': 1,
	'/documents/My Games/Beyond the Sword/Saves/multi/c.CivBeyondSwordSave': 1,
};
const under = path => Object.keys(files).filter(f => f.startsWith(path + '/')).map(f => f.slice(path.length + 1).split('/')[0]);
const FS = {
	analyzePath: path => ({ exists: under(path).length > 0 || path in files }),
	readdir: path => ['.', '..', ...new Set(under(path))],
	stat: path => ({ mode: path in files ? 'file' : 'dir', mtime: new Date(5) }),
	isDir: mode => mode === 'dir',
};
const oc4Folder = new Function('FS', 'Module', readFileSync(new URL('../tools/wasm/saves-folder.js', import.meta.url), 'utf8') + '\nreturn oc4Folder;')(FS, {});
const found = [...oc4Folder.inPage().keys()].sort();
const want = ['Beyond the Sword/Saves/multi/c.CivBeyondSwordSave', 'openciv4/Saves/multiplayer/b.CivBeyondSwordSave', 'openciv4/Saves/single/a.CivBeyondSwordSave'];
if (JSON.stringify(found) !== JSON.stringify(want)) {
	console.log('FAILED: to the disk would go', found);
	process.exit(1);
}
console.log('the page keeps its own start files');
