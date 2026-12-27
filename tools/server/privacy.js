// One language at a time: the one in the address (#de), else the game's own choice (words.js), else the browser's. Without scripts all five are there.
const codes = ['en', 'fr', 'de', 'it', 'es'];
function show() {
	const kept = codes[localStorage.getItem('oc4Language') ?? -1], asked = location.hash.slice(1);
	const now = codes.includes(asked) ? asked : kept ?? navigator.languages.map(l => l.slice(0, 2).toLowerCase()).find(l => codes.includes(l)) ?? 'en';
	for (const article of document.querySelectorAll('article'))
		article.hidden = article.id !== now;
	for (const link of document.querySelectorAll('nav a[lang]'))
		link.lang === now ? link.setAttribute('aria-current', 'true') : link.removeAttribute('aria-current');
	document.documentElement.lang = now;
	scrollTo(0, 0);
}
addEventListener('hashchange', show);
show();
