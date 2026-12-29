// The loading screen of a slicer served in a browser tab: a plain dark screen (the site's own ground), how far the
// download (the install, install-and-lazy-load.js) has got, and at the foot, in small plain text, one line saying whose
// program it is and that it runs in the browser, the line saying this browser copy is unofficial, and the links to its
// source and licence. No panel, no picture, no logo (neither the slicer maker's nor the host's). The package puts this
// script after the page's Module set-up and before the program's script; it stays until the slicer's main window fills
// the page, then fades into it.
(function () {
  var TEXT = {
    bambu: { name: 'Bambu Studio', by: 'Bambu Studio by Bambu Lab, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by Bambu Lab.' },
    orca: { name: 'OrcaSlicer', by: 'OrcaSlicer by SoftFever and the OrcaSlicer contributors, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by the OrcaSlicer team.' },
    snapmaker: { name: 'Snapmaker Orca', by: 'Snapmaker Orca by Snapmaker, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by Snapmaker.' },
    prusa: { name: 'PrusaSlicer', by: 'PrusaSlicer by Prusa Research, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by Prusa Research.' },
    elegoo: { name: 'ElegooSlicer', by: 'ElegooSlicer by Elegoo, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by Elegoo.' },
    anycubic: { name: 'Anycubic Slicer Next', by: 'Anycubic Slicer Next by Anycubic, running in your browser.',
      unofficial: 'Unofficial: not made or endorsed by Anycubic.' },
    creality: { name: 'Creality Print', by: "Creality Print by Creality, running in your browser, without Creality's closed add-ons.",
      unofficial: 'Unofficial: not made or endorsed by Creality.' },
  };
  var cfg = window.SLICER_PAGE || {};
  var t = TEXT[cfg.app];
  if (!t) return;
  document.title = t.name;

  // The site's dark ground and words (Boolean3d's Gallery theme: --gl-page, --gl-ink, --gl-ink-2, --gl-line).
  // Small print stays in INK2 (8:1 on the ground): the unofficial line and the licence links must be readable.
  var GROUND = '#0f1114', INK = '#eef1f5', INK2 = '#a3aab4', LINE = '#252a31';
  document.documentElement.style.background = GROUND;   // before the screen is on the page, the page is already that colour
  var css = '#credit{position:fixed;inset:0;z-index:1000;display:flex;align-items:center;justify-content:center;'
    + 'background:' + GROUND + ';color:' + INK + ';font:14px/1.5 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;transition:opacity .4s}'
    + '#credit.gone{opacity:0;pointer-events:none}'
    + '#credit .load{width:360px;max-width:calc(100% - 32px);margin-bottom:64px}'
    + '#credit .bar{height:2px;background:' + LINE + ';border-radius:1px;margin:0 0 12px;overflow:hidden}'
    + '#credit .fill{height:100%;width:0;background:' + INK2 + ';transition:width .2s}'
    + '#credit .state{color:' + INK + ';min-height:21px}'
    + '#credit .first,#credit .part{font-size:13px;color:' + INK2 + '}'
    + '#credit .about{position:absolute;left:16px;right:16px;bottom:20px;text-align:center;font-size:12px;color:' + INK2 + '}'
    + '#credit .about p{margin:0 0 2px}'
    + '#credit .links{margin-top:6px}'
    + '#credit a{color:' + INK2 + ';margin:0 8px}'
    + '#progress-container{display:none}';
  var style = document.createElement('style');
  style.textContent = css;
  document.head.appendChild(style);

  var el = function (cls, tag) { var e = document.createElement(tag || 'div'); if (cls) e.className = cls; return e; };
  var root = el('', 'div');
  root.id = 'credit';
  var load = el('load');
  var bar = el('bar'), fill = el('fill');
  bar.appendChild(fill);
  var state = el('state'); state.textContent = 'Downloading…';
  // The first visit's own line (install-and-lazy-load.js, while the program downloads): this wait is the only one.
  var firstLine = el('first');
  // The part being opened (project-folder.js, ?part=): fetched while the program downloads and starts, said here.
  var partLine = el('part');
  load.appendChild(bar); load.appendChild(state); load.appendChild(firstLine); load.appendChild(partLine);
  // Whose program it is and that this copy is unofficial, plain words at the foot; its source and licence (AGPL-3.0 section 6).
  var about = el('about');
  [['by', t.by], ['unofficial', t.unofficial]].forEach(function (l) { var p = el(l[0], 'p'); p.textContent = l[1]; about.appendChild(p); });
  var links = el('links');
  [['Source code of this browser copy', cfg.source], ['Licence', 'LICENSE.txt']].forEach(function (l) {
    if (!l[1]) return;
    var a = el('', 'a'); a.href = l[1]; a.textContent = l[0]; a.target = '_blank'; a.rel = 'noopener';
    links.appendChild(a);
  });
  about.appendChild(links);
  root.appendChild(load); root.appendChild(about);
  (document.body || document.documentElement).appendChild(root);

  // Emscripten reports the data download as "Downloading data... (got/total)": got counts unpacked bytes, total is
  // the packed size the browser was sent. The package gives both sizes of the program's data file, so the share done is
  // got / unpacked, shown against the size actually downloaded.
  var mb = function (n) { return Math.round(n / 1e6); };
  // Said while the program downloads for the first time; a later visit starts from the browser's own copy.
  var FIRST = 'First time only. ' + t.name + ' is kept in this browser: next time it opens in seconds.';
  window.SLICER_FIRST_WORDS = FIRST;
  // The install (install-and-lazy-load.js): share done (0..1, or null to keep the bar) and what it is doing, in its words.
  window.SLICER_CREDIT = { show: function (share, text) {
    if (share !== null && share !== undefined) fill.style.width = (100 * Math.min(1, share)) + '%';
    state.textContent = text;
  }, part: function (text) { partLine.textContent = text || ''; },
    first: function (text) { firstLine.textContent = text || ''; } };
  var setStatus = Module.setStatus;
  Module.setStatus = function (s) {
    var m = /\((\d+(?:\.\d+)?)\/(\d+)\)/.exec(s || '');
    // Installed: the program's data file comes from the browser's copy, no download to show.
    if (window.SLICER_INSTALLED && m) return setStatus && setStatus.apply(this, arguments);
    if (m && /download/i.test(s)) {
      var done = Math.min(1, m[1] / (cfg.dataRaw || m[2]));
      var sent = cfg.dataSent || m[2];
      fill.style.width = (100 * done) + '%';
      state.textContent = 'Downloading ' + mb(done * sent) + ' of ' + mb(sent) + ' MB';
      firstLine.textContent = FIRST;
    } else if (s === '' || /complete|preparing|running/i.test(s || '')) {
      fill.style.width = '100%';
      // a later part of the start (the words below) is never put back to the first
      if (!/^Starting /.test(state.textContent)) state.textContent = 'Starting ' + t.name + '…';
    }
    if (setStatus) return setStatus.apply(this, arguments);
  };
  var onAbort = Module.onAbort;
  Module.onAbort = function (what) {
    state.textContent = t.name + ' stopped while starting. Reload the page to try again.';
    if (onAbort) return onAbort.apply(this, arguments);
  };

  // The main window is up when a window element covers most of the page.
  // While it starts, the words say which part of the start it is in (most of a slow start is the last one, the program
  // reading its printers and settings and building its window), instead of one "Starting" for up to 15 s.
  var STEPS = ['Starting ' + t.name + '…', 'Starting ' + t.name + ': loading the program…',
    'Starting ' + t.name + ': reading its printers and settings…'];
  var timer = setInterval(function () {
    var w = document.querySelectorAll('#window-container .window');
    var c = document.getElementById('canvas');
    if (STEPS.indexOf(state.textContent) >= 0 || /^Starting /.test(state.textContent)) {
      // the page shows the canvas once the program's runtime is up (index.html onRuntimeInitialized)
      var step = w.length || (c && c.style.display === 'block') ? 2
        : document.querySelector('script[src$="' + (cfg.program || 'index') + '.js"]') ? 1 : 0;
      if (state.textContent !== STEPS[step] && STEPS.indexOf(state.textContent) <= step) state.textContent = STEPS[step];
    }
    for (var i = 0; i < w.length; i++) {
      var r = w[i].getBoundingClientRect();
      if (r.width >= 0.8 * innerWidth && r.height >= 0.8 * innerHeight) {
        clearInterval(timer);
        // install-and-lazy-load.js waits for this before its background work (the files put in place ahead, a first
        // visit's install), so that work never competes with the program's own start
        window.SLICER_WINDOW_UP = true;
        window.dispatchEvent(new Event('slicer-window-up'));
        root.className = 'gone';
        setTimeout(function () { root.remove(); }, 400);
        return;
      }
    }
  }, 250);
})();
