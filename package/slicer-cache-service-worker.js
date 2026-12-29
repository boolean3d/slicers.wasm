
// Appended by package.mjs to the web view's service worker (SLICER_VERSION_DIR = the version folder, relative to this
// worker's folder, the app folder). The program is installed in the browser (install-and-lazy-load.js puts every file of the version
// into the origin's private file system, b3d-slicer/<app>/); this worker answers every request of the app folder from
// that copy first, so a visit after the install reads nothing from the network, offline included:
//   - the pages (the app address and the version's index.html): the network first, the last copy when it fails
//     (kept beside the install, b3d-slicer/<app>/pages/, and in Cache Storage 'b3d-slicer-pages-<app>');
//   - every other file of the app folder: the installed copy first, else the network.
// The web view's own handler (above) fetches the slicer's web pages itself: the worker's fetch is wrapped, so those
// come from the copy too. Earlier versions are left to install-and-lazy-load.js (an update downloads only what changed).
// Before the install is whole (a first visit, or a visit that ended before the background install did), every file of
// the version this worker fetches for a page (the program's script, .wasm and start data: the start page lets the worker
// take the page before it asks for them, slicer-cache-page.js) is written into the same copy, under the name the install
// gives it (files.js: its content hash), as it arrives. The install then finds it there and does not download it again,
// and the next visit reads it from there even without a whole install.
(function () {
  var scope = new URL(self.SLICER_VERSION_DIR || './', self.location.href);
  var app = new URL('./', self.location.href);
  var parts = scope.pathname.split('/').filter(Boolean);   // [<app>, <version>]
  var NAME = 'b3d-slicer-files-' + parts.join('-');
  var PAGES = 'b3d-slicer-pages-' + parts[0];
  var PAGE = /\/(index\.html)?$/, NEVER = /\/wxwebview-sw\.js$|\/(relay|fetch)$/;
  var net = self.fetch.bind(self);
  function mine(r) {
    // x-b3d-install: the install's own download (install-and-lazy-load.js), which must reach the network, never the copy it replaces
    if (r.method !== 'GET' || r.headers.has('range') || r.headers.has('x-b3d-install')) return null;
    var url = new URL(r.url);
    if (url.origin !== app.origin || url.pathname.indexOf(app.pathname) !== 0 || NEVER.test(url.pathname)) return null;
    url.search = ''; url.hash = '';
    return url;
  }
  // The install (install-and-lazy-load.js): b3d-slicer/<app>/objects/<object> in the origin's private file system, and the version's
  // record <NAME>.json { complete, files: { address: object }, types: { object: content type }, headers: the host's
  // cross-origin-* headers }.
  var record = null;
  function dir(names) {
    return names.reduce(function (p, n) { return p.then(function (d) { return d.getDirectoryHandle(n); }); }, navigator.storage.getDirectory());
  }
  function installed() {
    if (record) return Promise.resolve(record);
    if (!navigator.storage || !navigator.storage.getDirectory) return Promise.resolve(null);
    return dir(['b3d-slicer', parts[0]]).then(function (d) { return d.getFileHandle(NAME + '.json'); })
      .then(function (h) { return h.getFile(); }).then(function (f) { return f.text(); }).then(function (t) {
        var j = JSON.parse(t);
        if (j && j.complete) record = j;   // until then asked again: the install is still running
        return j;
      }).catch(function () { return null; });
  }
  var TYPE = { js: 'text/javascript', mjs: 'text/javascript', wasm: 'application/wasm', html: 'text/html', css: 'text/css',
    json: 'application/json', svg: 'image/svg+xml', png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', gif: 'image/gif',
    webp: 'image/webp', ttf: 'font/ttf', otf: 'font/otf', woff: 'font/woff', woff2: 'font/woff2', txt: 'text/plain' };
  // The isolation headers the host sends this browser now, learnt from every answer of the app folder that comes from
  // the network (the program's page always does) and kept in Cache Storage for a worker started again. The copy answers
  // with these, not the install record's: the host decides per browser and may change its mind (COOP+COEP, or
  // Document-Isolation-Policy in Chromium 137+), and a web-view page whose isolation differs from the program page's is
  // walled off from it: the page cannot give it window.wx, so Home's buttons (Create new project, Open project) did nothing.
  var ISO = /^(cross-origin-|document-isolation-policy$)/, ISO_KEY = 'b3d-slicer-iso-' + parts[0], live = null;
  function learn(res) {
    if (!res || res.status !== 200 || res.type !== 'basic') return;
    var h = {}, any = false;
    res.headers.forEach(function (v, k) { if (ISO.test(k)) { h[k] = v; any = true; } });
    if (!any || JSON.stringify(h) === JSON.stringify(live)) return;
    live = h;
    caches.open(ISO_KEY).then(function (c) { return c.put('iso', new Response(JSON.stringify(h))); }).catch(function () {});
  }
  function liveIso() {
    if (live) return Promise.resolve(live);
    return caches.open(ISO_KEY).then(function (c) { return c.match('iso'); }).then(function (r) { return r ? r.json() : null; })
      .then(function (h) { if (h && !live) live = h; return live; }).catch(function () { return null; });
  }
  function fromInstall(url) {
    return Promise.all([installed(), liveIso()]).then(function (both) {
      var j = both[0], iso = both[1] || (j && j.headers) || {};
      var n = j && j.files && j.files[url.href];
      if (!n) return null;
      return dir(['b3d-slicer', parts[0], 'objects']).then(function (d) { return d.getFileHandle(n); })
        .then(function (h) { return h.getFile(); }).then(function (file) {
          var ext = (/\.([a-z0-9]+)$/i.exec(url.pathname) || [])[1];
          var type = (j.types && j.types[n]) || TYPE[(ext || '').toLowerCase()] || 'application/octet-stream';
          var h = { 'content-type': type, 'content-length': String(file.size) };
          Object.keys(iso).forEach(function (k) { h[k] = iso[k]; });   // isolation headers, as the host sends them now
          return new Response(file, { headers: h });
        }, function () { return null; });   // not there (an install from before): from the network
    });
  }
  // The pages: the last copy, in the same folder (pages/<name> + pages/<name>.json = status and headers: the page's
  // isolation headers must come back with it), and in Cache Storage as before.
  function djb(s) { var a = 5381, b = 52711; for (var i = 0; i < s.length; i++) { var c = s.charCodeAt(i); a = (a * 33) ^ c; b = (b * 31) ^ c; } return (a >>> 0).toString(16) + (b >>> 0).toString(16); }
  function keepPage(href, res) {
    var n = 'p' + djb(href), head = { status: res.status, headers: [] };
    res.headers.forEach(function (v, k) { head.headers.push([k, v]); });
    return res.arrayBuffer().then(function (body) {
      return navigator.storage.getDirectory().then(function (root) { return root.getDirectoryHandle('b3d-slicer', { create: true }); })
        .then(function (d) { return d.getDirectoryHandle(parts[0], { create: true }); })
        .then(function (d) { return d.getDirectoryHandle('pages', { create: true }); })
        .then(function (d) {
          function put(name, data) {
            return d.getFileHandle(name, { create: true }).then(function (h) { return h.createWritable(); })
              .then(function (w) { return w.write(data).then(function () { return w.close(); }); });
          }
          return put(n, body).then(function () { return put(n + '.json', JSON.stringify(head)); });
        });
    });
  }
  function lastPage(href) {
    var n = 'p' + djb(href), d;
    return dir(['b3d-slicer', parts[0], 'pages']).then(function (pd) { d = pd; return d.getFileHandle(n + '.json'); })
      .then(function (h) { return h.getFile(); }).then(function (f) { return f.text(); }).then(function (t) {
        var head = JSON.parse(t);
        return d.getFileHandle(n).then(function (h) { return h.getFile(); })
          .then(function (file) { return new Response(file, { status: head.status, headers: head.headers }); });
      }).catch(function () {
        return caches.open(PAGES).then(function (c) { return c.match(href); });
      });
  }
  // The version's files as the install names them (files.js, made by package.mjs: SLICER_FILES): address -> [object, bytes].
  var listP = null;
  function list() {
    if (listP) return listP;
    listP = net(new URL('files.js', scope).href).then(function (res) {
      if (!res.ok) throw new Error(res.status);
      return res.text();
    }).then(function (t) {
      var L = JSON.parse(t.replace(/^\s*window\.SLICER_FILES\s*=\s*/, '').replace(/;\s*$/, ''));
      var at = function (rel) { return new URL(rel, scope).href; };
      var enc = function (p) { return p.split('/').map(encodeURIComponent).join('/'); };
      var m = {};
      (L.startFiles || []).forEach(function (f) { if (f[2]) m[at(f[0])] = [f[2], f[1]]; });
      (L.files || []).forEach(function (f) { if (f[3]) m[at(L.base + enc(f[0]))] = [f[3], f[1] + (f[2] || 0)]; });
      (L.fonts || []).forEach(function (f) { if (f.hash) m[at(L.base + enc(f.path))] = [f.hash, f.bytes || 0]; });
      return m;
    }).catch(function () { listP = null; return null; });
    return listP;
  }
  function objects(create) {
    if (!navigator.storage || !navigator.storage.getDirectory) return Promise.reject(new Error('no storage'));
    return navigator.storage.getDirectory().then(function (d) { return d.getDirectoryHandle('b3d-slicer', { create: create }); })
      .then(function (d) { return d.getDirectoryHandle(parts[0], { create: create }); })
      .then(function (d) { return d.getDirectoryHandle('objects', { create: create }); });
  }
  // A file the copy already holds whole (by the install, or kept here), though the install is not whole yet.
  function fromKept(url) {
    if (record) return Promise.resolve(null);   // a whole install answers everything it has: nothing to look up
    return Promise.all([list(), liveIso()]).then(function (both) {
      var e = both[0] && both[0][url.href];
      if (!e) return null;
      return objects(false).then(function (d) { return d.getFileHandle(e[0]); }).then(function (h) { return h.getFile(); })
        .then(function (file) {
          if (file.size !== e[1]) return null;   // half written (a visit that stopped): from the network
          var ext = (/\.([a-z0-9]+)$/i.exec(url.pathname) || [])[1];
          var h = { 'content-type': TYPE[(ext || '').toLowerCase()] || 'application/octet-stream', 'content-length': String(file.size) };
          var iso = both[1] || {};
          Object.keys(iso).forEach(function (k) { h[k] = iso[k]; });
          return new Response(file, { headers: h });
        });
    }).catch(function () { return null; });
  }
  // Writes a whole answer from the network into the copy: <object>.sw.part, its size checked, then renamed to <object>
  // (an object appears under its name only whole, as the install's own; a .part left behind is removed with the objects
  // no version uses once an install is whole).
  function keep(url, res, wait) {
    if (record || res.status !== 200 || res.type !== 'basic' || !res.body) return;
    var copy = res.clone();
    var p = list().then(function (m) {
      var e = m && m[url.href];
      if (!e) return null;
      var d, h, counted = 0;
      return objects(true).then(function (dd) { d = dd; return d.getFileHandle(e[0]).then(function (x) { return x.getFile(); })
        .then(function (f) { return f.size === e[1]; }, function () { return false; }); })
        .then(function (have) {
          if (have) return null;
          return d.getFileHandle(e[0] + '.sw.part', { create: true }).then(function (x) { h = x; return h.createWritable(); })
            .then(function (w) {
              var count = new TransformStream({ transform: function (c, ctl) { counted += c.length; ctl.enqueue(c); } });
              return copy.body.pipeThrough(count).pipeTo(w);
            }).then(function () {
              if (counted !== e[1]) throw new Error(e[0] + ': ' + counted + ' bytes, listed ' + e[1]);
              return d.removeEntry(e[0]).catch(function () {}).then(function () {
                if (typeof h.move === 'function') return h.move(e[0]);
                return h.getFile().then(function (f) { return d.getFileHandle(e[0], { create: true }).then(function (x) { return x.createWritable(); })
                  .then(function (w) { return w.write(f).then(function () { return w.close(); }); }); })
                  .then(function () { return d.removeEntry(e[0] + '.sw.part'); });
              });
            });
        });
    }).catch(function () { /* not kept: the install downloads it, as before */ });
    if (wait) { try { wait(p); } catch (x) { /* the event is over: the write still runs while the worker does */ } }
  }
  function answer(r, url, wait) {
    if (PAGE.test(url.pathname)) {
      return net(r).then(function (res) {
        learn(res);
        if (res.status === 200) {
          var copy = res.clone(), copy2 = res.clone();
          keepPage(url.href, copy).catch(function () {});
          caches.open(PAGES).then(function (c) { return c.put(url.href, copy2); }).catch(function () {});
        }
        return res;
      }, function (e) {
        return lastPage(url.href).then(function (hit) { if (hit) return hit; throw e; });
      });
    }
    return fromInstall(url).then(function (hit) { return hit || fromKept(url); }).then(function (hit) {
      return hit || net(r).then(function (res) { learn(res); keep(url, res, wait); return res; });
    });
  }
  self.fetch = function (input, init) {
    var r = input instanceof Request && !init ? input : new Request(input, init);
    var url = mine(r);
    return url ? answer(r, url) : net(input, init);
  };
  self.addEventListener('fetch', function (e) {
    var r = e.request;
    if (r.destination === 'iframe') return;   // the web view's handler (above) answers those, through self.fetch
    var url = mine(r);
    if (url) e.respondWith(answer(r, url, function (p) { e.waitUntil(p); }));
  });
})();
