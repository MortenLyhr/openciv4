// A service worker for hosts without headers of one's own (GitHub Pages): it adds those SharedArrayBuffer needs.
// Every file is asked for anew (or found unchanged), so that a new version's files are never mixed with an old one's.
oninstall = () => skipWaiting();

onfetch = event => event.respondWith((async () => {
	const answer = await fetch(event.request, { cache: 'no-cache' });
	if (!answer.status)
		return answer;
	const headers = new Headers(answer.headers);
	headers.set('Cross-Origin-Opener-Policy', 'same-origin');
	headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
	return new Response(answer.body, { status: answer.status, statusText: answer.statusText, headers });
})());
