// The loading screen of a slicer served in a browser tab: who made the program, its licence, that this browser
// copy is not theirs, where its source is, and how far the download (the install, install-and-lazy-load.js) has got. A card
// over a blurred, darkened picture of the program's own window (backdrop.webp beside this script, ~2 KB, preloaded by the
// page, so it is on screen at once while the program's hundreds of MB come down), no logo (neither the slicer maker's nor
// the host's). The package puts this script after the page's Module set-up and before the program's script; it stays until
// the slicer's main window fills the page, then fades into it.
(function () {
  var TEXT = {
    bambu: {
      name: 'Bambu Studio',
      lines: ['Made by Bambu Lab. Based on PrusaSlicer by Prusa Research.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'This browser copy is not made or endorsed by Bambu Lab.'],
    },
    orca: {
      name: 'OrcaSlicer',
      lines: ['Made by SoftFever and the OrcaSlicer contributors. Based on Bambu Studio by Bambu Lab and PrusaSlicer by Prusa Research.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'This browser copy is not made or endorsed by the OrcaSlicer team.'],
    },
    snapmaker: {
      name: 'Snapmaker Orca',
      lines: ['Made by Snapmaker. Based on OrcaSlicer by SoftFever and the OrcaSlicer contributors.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'Unofficial build, not endorsed by Snapmaker.'],
    },
    prusa: {
      name: 'PrusaSlicer',
      lines: ['Made by Prusa Research. Based on Slic3r by Alessandro Ranellucci and the RepRap community.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'This browser copy is not made or endorsed by Prusa Research.'],
    },
    elegoo: {
      name: 'ElegooSlicer',
      lines: ['Made by Elegoo. Based on OrcaSlicer by SoftFever and the OrcaSlicer contributors.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'Unofficial build, not endorsed by Elegoo.'],
    },
    anycubic: {
      name: 'Anycubic Slicer Next',
      lines: ['Made by Anycubic. Based on OrcaSlicer by SoftFever and the OrcaSlicer contributors.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        'Unofficial build, not endorsed by Anycubic.'],
    },
    creality: {
      name: 'Creality Print',
      lines: ['Made by Creality. Based on OrcaSlicer by SoftFever, Bambu Studio by Bambu Lab and PrusaSlicer by Prusa Research.',
        'Open source under the GNU AGPL-3.0. Running in your browser.',
        "Creality's closed add-ons are not included.",
        'Unofficial build, not endorsed by Creality.'],
    },
  };
  var cfg = window.SLICER_PAGE || {};
  var t = TEXT[cfg.app];
  if (!t) return;
  document.title = t.name;

  // The picture is packaged only when there is one for this program (package.mjs, backdrops/<app>.webp).
  var back = cfg.backdrop ? 'url(' + cfg.backdrop + ') center/cover no-repeat,' : '';
  var css = '#credit{position:fixed;inset:0;z-index:1000;display:flex;align-items:center;justify-content:center;'
    + 'background:' + back + '#1d1f22;color:#e8e8e8;font:15px/1.5 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;transition:opacity .4s}'
    + '#credit.gone{opacity:0;pointer-events:none}'
    + '#credit .box{max-width:560px;margin:16px;padding:32px;background:rgba(30,32,36,.95);border:1px solid #464a50;'
    + 'border-radius:16px;box-shadow:0 16px 48px rgba(0,0,0,.5)}'
    + '#credit h1{font-size:28px;font-weight:600;margin:0 0 16px}'
    + '#credit p{margin:0 0 6px;color:#c4c4c4}'
    + '#credit .bar{height:4px;background:#3a3d41;border-radius:2px;margin:24px 0 8px;overflow:hidden}'
    + '#credit .fill{height:100%;width:0;background:' + (t.accent || '#9aa0a6') + ';transition:width .2s}'
    + '#credit .state{font-size:13px;color:#9aa0a6;min-height:20px}'
    + '#credit .part{font-size:13px;color:#e8e8e8;min-height:20px}'
    + '#credit .first{font-size:13px;color:#e8e8e8}'
    + '#credit .links{margin-top:20px;font-size:13px}'
    + '#credit a{color:#c4c4c4;margin-right:18px}'
    + '#progress-container{display:none}';
  var style = document.createElement('style');
  style.textContent = css;
  document.head.appendChild(style);

  var root = document.createElement('div');
  root.id = 'credit';
  var box = document.createElement('div');
  box.className = 'box';
  var h = document.createElement('h1');
  h.textContent = t.name;
  box.appendChild(h);
  t.lines.forEach(function (s) { var p = document.createElement('p'); p.textContent = s; box.appendChild(p); });
  var bar = document.createElement('div'); bar.className = 'bar';
  var fill = document.createElement('div'); fill.className = 'fill'; bar.appendChild(fill);
  var state = document.createElement('div'); state.className = 'state'; state.textContent = 'Downloading…';
  // The part being opened (project-folder.js, ?part=): fetched while the program downloads and starts, said here.
  var partLine = document.createElement('div'); partLine.className = 'part';
  // The first visit's own line (install-and-lazy-load.js, while the program downloads): this wait is the only one.
  var firstLine = document.createElement('div'); firstLine.className = 'first';
  box.appendChild(bar); box.appendChild(state); box.appendChild(firstLine); box.appendChild(partLine);
  var links = document.createElement('div'); links.className = 'links';
  [['Source code of this browser copy', cfg.source], ['Licence', 'LICENSE.txt']].forEach(function (l) {
    if (!l[1]) return;
    var a = document.createElement('a'); a.href = l[1]; a.textContent = l[0]; a.target = '_blank'; a.rel = 'noopener';
    links.appendChild(a);
  });
  box.appendChild(links);
  root.appendChild(box);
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
