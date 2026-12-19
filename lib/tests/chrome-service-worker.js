// Served as /sw.js by the in-memory peer inside the Windows guest.
const cacheName = "memo-v1";
self.addEventListener("install",event=>{
  event.waitUntil((async()=>{
    const cache=await caches.open(cacheName);
    await cache.add("/shell");
    await self.skipWaiting();
  })());
});
self.addEventListener("activate",event=>event.waitUntil(self.clients.claim()));
self.addEventListener("fetch",event=>{
  const url=new URL(event.request.url);
  if (url.origin!==self.location.origin || event.request.method!=="GET") return;
  if (event.request.mode==="navigate" && url.pathname==="/")
    event.respondWith(caches.open(cacheName).then(cache=>cache.match("/shell")));
  if (url.pathname==="/control")
    event.respondWith(new Response("memo-v1"));
});
