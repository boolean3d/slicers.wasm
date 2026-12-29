/* The page half of the slicer's keep-it-in-the-browser layer: run on the slicer's start page before the program's files
 * are asked for. Registers the app folder's service worker (wxwebview-sw.js + slicer-cache-service-worker.js) and waits
 * (at most `wait` ms) until it answers this page, so the first visit's downloads of the program already go through it
 * and are kept in the browser's copy; a later visit then reads them from there, whether or not the background install
 * finished. Never stops the slicer: no service worker (a private window, an old browser) or a slow one = the network.
 * The worker takes open pages at once (self.skipWaiting() on install, self.clients.claim() on activate).
 *   B3DSlicerCacheReady('../wxwebview-sw.js').then(...)   // install-and-lazy-load.js, before the program's script
 */
(function (root) {
  'use strict';
  root.B3DSlicerCacheReady = function (swUrl, opts) {
    var wait = (opts && opts.wait) || 4000;
    var sw = root.navigator && root.navigator.serviceWorker;
    if (!sw) return Promise.resolve(false);
    if (sw.controller) return Promise.resolve(true);
    return new Promise(function (done) {
      var registered = false;
      var t = setTimeout(function () { done(false); }, wait);
      // a browser that keeps service workers off can leave the registration unanswered: no answer in 1 s, no wait
      var t1 = setTimeout(function () { if (!registered) { clearTimeout(t); done(false); } }, Math.min(1000, wait));
      sw.addEventListener('controllerchange', function () { clearTimeout(t); clearTimeout(t1); done(true); }, { once: true });
      sw.register(swUrl).then(function (reg) {
        registered = true;
        // already active and nothing new installing (a hard reload, which leaves the page without its worker on purpose):
        // the worker will not take this page: a moment for a worker that is just activating to claim it, no more
        if (reg && reg.active && !reg.installing && !reg.waiting) { clearTimeout(t); setTimeout(function () { done(false); }, 300); }
      }, function () { clearTimeout(t); clearTimeout(t1); done(false); });
    });
  };
})(typeof self !== 'undefined' ? self : globalThis);
