// Service worker "réseau d'abord" : toujours la dernière version en ligne,
// copie de secours seulement si pas d'Internet.
const CACHE = 'myvoice-secours';
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => {
  const req = e.request;
  if (req.method !== 'GET' || new URL(req.url).origin !== location.origin) return;
  e.respondWith(
    fetch(req, { cache: 'no-store' })
      .then(res => {
        if (res.ok) { const copy = res.clone(); caches.open(CACHE).then(c => c.put(req.url.split('?')[0], copy)); }
        return res;
      })
      .catch(() => caches.match(req.url.split('?')[0]).then(r => r || caches.match('./')))
  );
});
