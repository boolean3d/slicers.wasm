// claude-line.js: this slicer tab's standing line to the Claude connector (server/claude-connector), for a person who
// added Boolean3d to their Claude. Claude's tool calls arrive here and run in THIS tab through the slicer door
// (script-door.js, B3DDoor.act), the way the person's own hands would, while they watch and can step in.
//
// A page script of the slicer package (slicers-in-browser/package/package.mjs PAGE_SCRIPTS, FIRST in the list: it
// reads the address before home-folder-sync.js tidies it). This file is kept in cadterminal beside the connector it
// speaks to (server/claude-connector/slicer/) and copied into the package.
//
// Only in a tab opened from Boolean3d by a person who linked Claude: the opening address carries the connector's
// address after the # (b3d-claude, js/share/SlicerHome.js); it is kept for this browser. Nobody else makes a request.
// The line is one WebSocket with the tab's slicer key (the key Boolean3d handed this browser, b3d-slicer-home).
//
//   connector -> { op: 'act', id, do, args }      tab -> { op: 'answer', id, answer: { ok, error, result } }
// What it does:
//   every action of the slicer's own door as it is (script_door.cpp's table: help lists them, options every setting;
//   settings, add_modifier, transform, cut, layers, paint, slice, results ...); this file keeps no list of them
//   add_part { part, name }   one of the person's Boolean3d parts by its id (asked of their account), onto the plate
//   lay { presets, items, orient? }   a fresh plate set for one printer, each part turned to its best side down (the
//                             program's own Auto orient; orient: false keeps them as they came), its copies, arranged
//   fit { presets, items, most }   how many (whole sets) fit one plate of that printer
//   show { lay?, keep?, key, supports? } slice, then the plate's numbers and its picture in one answer; `keep`: its
//                             printer file is kept in this tab under that name (needs the door's `export`).
//                             supports "auto" (left out): the program's own check says when a part needs support
//                             ("It seems object X has large overhangs ... enable support generation"); then support is
//                             turned on (tree, auto) and the plate sliced again. true: on from the start; false: never.
//   A notice in the way (a box whose one button is OK, like "Connect H2S failed"): nobody needs to decide anything, so it
//   is pressed away and its words come back in `notices`; any other box is the person's to answer.
//   send { printer, print, name, slots, file, bytes, hold, facts }   a kept printer file to the person's account, with
//                             hold (the only way the connector asks, print_ask in server/claude-connector/jobs.js) as a
//                             plate waiting on their Printers page for THEIR Start, with its picture and numbers (facts);
//                             the file is the plate that was shown.
//   lay, fit and show take a `key`: asked again under it, the ask joins the work under way or gets its answer.
//   connector -> { op: 'file', id, name, rev }   a part got a newer save in Boolean3d (by anybody, in any tab)
// THE NEWEST SAVE: a part goes onto the plate as its newest save, never a copy this tab fetched
// before; and a plate holding a part from an older save says so, with Refresh (`stale`, the bar): Refresh lays the
// plate again with each part's newest save. The address may say so from the start (b3d-old: the plate was opened
// from a slicer file made from an older save of that part, js/share/SliceFor.js).
(function () {
  if (typeof document === 'undefined' || typeof WebSocket === 'undefined') return;
  var KEEP = 'b3d-claude-line';
  var PROGRAM = { bambu: 'Bambu Studio', orca: 'OrcaSlicer', prusa: 'PrusaSlicer', snapmaker: 'Snapmaker Orca', elegoo: 'ElegooSlicer',
    anycubic: 'Anycubic Slicer Next', creality: 'Creality Print' }[(location.pathname.split('/').filter(Boolean)[0] || '')] || 'Slicer';

  var base = null;
  try {
    var h = new URLSearchParams(location.hash.slice(1)), given = h.get('b3d-claude');
    if (given && /^https?:\/\//.test(given)) {
      localStorage.setItem(KEEP, given);
      h.delete('b3d-claude');
      // The key and the door stay for home-folder-sync.js, which reads them next.
      history.replaceState(null, '', location.pathname + location.search + (String(h) ? '#' + h : ''));
    }
    base = localStorage.getItem(KEEP);
  } catch (e) { /* no storage: no line */ }
  // A plate opened from a file made from an older save of a part (the opening address says which, then it goes).
  var openedOld = null;
  try {
    var ho = new URLSearchParams(location.hash.slice(1));
    if (ho.get('b3d-old')) {
      openedOld = { part: ho.get('b3d-old'), name: ho.get('b3d-old-name') || 'The part' };
      ho.delete('b3d-old'); ho.delete('b3d-old-name');
      history.replaceState(null, '', location.pathname + location.search + (String(ho) ? '#' + ho : ''));
    }
  } catch (e) { /* no address to read */ }
  if (!base) return;
  base = base.replace(/\/+$/, '');

  function link() {
    try {
      // The key in the address is not kept yet when this runs first (home-folder-sync.js keeps it): read both.
      var hh = new URLSearchParams(location.hash.slice(1));
      if (hh.get('b3d-key')) return { key: hh.get('b3d-key'), door: hh.get('b3d-door'), anon: hh.get('b3d-anon') || '' };
      if (hh.get('b3d-out')) return null;   // signed out of Boolean3d (home-folder-sync.js lets the account go)
      var l = JSON.parse(localStorage.getItem('b3d-slicer-home') || 'null');
      return l && l.key && /^https?:\/\//.test(l.door || '') ? l : null;
    } catch (e) { return null; }
  }
  var first = link();

  var hasDoor = function () { return typeof B3DDoor !== 'undefined' && !!B3DDoor.act; };
  var running = function () { return typeof Module !== 'undefined' && !!Module.wxRunning && !!Module.wxRunning(); };
  function info() {
    var old = staleNames();
    var o = { title: document.title, address: location.origin + location.pathname, showing: document.visibilityState === 'visible',
      program: PROGRAM, door: hasDoor(), ready: hasDoor() && running(), holds: true };   // holds: send keeps a plate for the person's Start (12-15)
    if (old) o.stale = old + ': a newer save is in Boolean3d (the slicer tab offers Refresh)';
    return o;
  }

  // The printers door sits beside the slicer-home door (functions/v1/slicer-home -> functions/v1/printers).
  function printers(method, op, body) {
    var l = link() || first;
    if (!l) return Promise.resolve({ ok: false, error: 'This slicer tab is not linked to the Boolean3d account. Open it from Boolean3d.' });
    var headers = { 'x-slicer-key': l.key };
    if (l.anon) { headers.apikey = l.anon; headers.Authorization = 'Bearer ' + l.anon; }
    if (body) headers['Content-Type'] = 'application/json';
    return fetch(l.door.replace(/\/+$/, '').replace(/[^\/]+$/, 'printers') + '/' + op, { method: method, headers: headers, body: body ? JSON.stringify(body) : undefined, cache: 'no-store' })
      .then(function (r) { return r.json(); })
      .catch(function () { return { ok: false, error: 'Boolean3d cannot be reached from the slicer tab. Is this computer online?' }; });
  }

  var NO_DOOR = PROGRAM + ' in the browser has no door for Claude yet: Bambu Studio and OrcaSlicer have. The person can slice here by hand.';
  function door(what, args) {
    if (!hasDoor()) return Promise.resolve({ ok: false, error: NO_DOOR });
    return B3DDoor.act(what, args || {});
  }

  var pause = function (ms) { return new Promise(function (go) { setTimeout(go, ms); }); };

  // Notices pressed away during the work under way (their words go back with its answer).
  var notices = [];
  var lone = function (b) { return (b.buttons || []).length === 1 && /^(ok|close)$/i.test(String(b.buttons[0])); };
  /** Every open box that is only a notice is pressed away (its words kept); null, or the answer naming a box that asks. */
  function clearNotices() {
    if (!hasDoor()) return Promise.resolve(null);
    return door('boxes').then(function (b) {
      var open = b && b.ok ? b.result || [] : [];
      var asks = open.filter(function (x) { return !lone(x); });
      if (asks.length) return { ok: false, error: 'A box in the slicer asks the person: ' + asks.map(function (x) { return '"' + x.title + '" (' + (x.says || []).join(' ') + ': ' + x.buttons.join(', ') + ')'; }).join('; ') + '. It is theirs to answer in the slicer tab; then ask again.', boxes: asks };
      return open.reduce(function (p, x) {
        return p.then(function () { notices.push((x.says || []).join(' ') || x.title); return door('press', { button: x.buttons[0] }).then(function () { return pause(300); }); });
      }, Promise.resolve()).then(function () { return null; });
    });
  }
  /** One door step; a notice that held it is pressed away and the step asked once more. */
  function step(what, args) {
    return door(what, args).then(function (a) {
      if (a.ok || !(a.boxes || /a box is open/.test(a.error || ''))) return a;
      return clearNotices().then(function (bad) { return bad || door(what, args); });
    });
  }
  var partBytes = {};   // part id -> its 3MF as last fetched: dropped as soon as the part has a newer save
  var onPlate = {};     // part id -> { name, item }: the parts put on the plate here, the way each was put
  var stale = {};       // part id -> name: on the plate from an older save than the newest
  var staleSeq = {}, seq = 0;   // part id -> when it was heard stale (a newer save heard during a Refresh stays stale)
  var lastLay = null;   // the last plate laid (lay), to lay again on Refresh
  function staleNames() { var n = Object.keys(stale).map(function (k) { return '"' + stale[k] + '"'; }); return n.length ? n.join(', ') : ''; }

  /** One of the person's parts (its 3MF, made by Boolean3d from its last save), onto the plate. */
  function addPart(args) {
    if (!args.part) return door('add_part', args);
    onPlate[args.part] = { name: String(args.name || 'Part'), item: { part: args.part, name: args.name, file: args.file, fileKey: args.fileKey } };
    var heard = seq;
    if (typeof Module === 'undefined' || !Module.b3dHome) return Promise.resolve({ ok: false, error: 'This slicer tab is not linked to the Boolean3d account. Open it from Boolean3d.' });
    var name = String(args.name || 'Part').replace(/\.3mf$/i, '').replace(/[\/\\]/g, '_');
    var t0 = Date.now();
    function put(bytes) {
      try { FS.mkdir('/tmp/door'); } catch (e) { /* there */ }
      var path = '/tmp/door/' + name + '.3mf';
      FS.writeFile(path, bytes);
      return door('add_part', { path: path }).then(function (a) {
        // On the plate as its newest save (unless a newer one was heard meanwhile); a Refresh says so at its own end.
        if (a && a.ok && !refreshing && (staleSeq[args.part] || 0) <= heard) { delete stale[args.part]; drawBar(); }
        return a;
      });
    }
    // Its file as Open in slicer makes it for this printer (the Boolean3d tab parked it: jobs.js filed).
    if (args.file) {
      if (partBytes[args.fileKey]) return put(partBytes[args.fileKey]);
      return fetch(args.file, { cache: 'no-store' }).then(function (r) {
        if (!r.ok) return { ok: false, error: 'The part could not be fetched from Boolean3d (' + r.status + ').' };
        return r.arrayBuffer().then(function (b) { partBytes[args.fileKey] = new Uint8Array(b); return put(partBytes[args.fileKey]); });
      }).catch(function (e) { return { ok: false, error: 'The part could not be fetched: ' + (e && e.message || e) }; });
    }
    function once() {
      return Module.b3dHome.ask('part', { id: args.part }).then(function (r) {
        if ((r.headers.get('content-type') || '').indexOf('json') >= 0) {
          return r.json().then(function (a) {
            // Under the connector's wait for one ask (55 s), so the answer is a word, not a silence.
            if (a.code === 'not_ready' && Date.now() - t0 < 40000) return pause(2000).then(once);
            // Nobody has it open: its file is made when it is opened in Boolean3d (open_file), a few seconds in.
            if (a.code === 'not_ready') return { ok: false, error: name + '\'s file is not made from its last save yet. Open it in Boolean3d (open_file), wait some seconds, then ask again.' };
            return { ok: false, error: a.error || 'The part could not be opened.' };
          });
        }
        if (!r.ok) return { ok: false, error: 'The part could not be fetched from Boolean3d (' + r.status + ').' };
        return r.arrayBuffer().then(function (b) { partBytes[args.part] = new Uint8Array(b); return put(partBytes[args.part]); });
      });
    }
    if (partBytes[args.part]) return put(partBytes[args.part]);
    return once().catch(function (e) { return { ok: false, error: 'The part could not be fetched: ' + (e && e.message || e) }; });
  }

  // Work that outlasts one ask (a slice, a fit): asked again under the same key, the ask joins the work under way, or
  // gets the answer it ended with. One piece of work at a time: the plate is one.
  var work = { key: null, going: null, answer: null };
  function long(key, start) {
    if (key && work.key === key) return work.going || Promise.resolve(work.answer);
    if (work.going) return Promise.resolve({ ok: false, code: 'busy', error: 'The slicer tab is still busy with the work asked before. Ask again in a moment.' });
    var mine = work = { key: key, going: null, answer: null };
    mine.going = Promise.resolve().then(start).then(null, function (e) { return { ok: false, error: 'The slicer tab could not do that: ' + (e && e.message || e) }; })
      .then(function (a) { mine.going = null; mine.answer = a; return a; });
    return mine.going;
  }

  /** Support off, when it is on (read first: a setting set to what it is already marks the preset changed for nothing). */
  function supportOff() {
    return door('settings', { tab: 'process', get: ['enable_support'] }).then(function (g) {
      var now = g.ok && g.result && g.result.values ? g.result.values.enable_support : null;
      return now === '1' || now === 1 || now === true ? door('settings', { tab: 'process', set: { enable_support: '0' } }) : { ok: true };
    });
  }

  /** A fresh plate set for one printer: its presets, then the parts with their copies, arranged. */
  function lay(args) {
    var sets = args.presets || {}, items = args.items || [];
    lastLay = args;
    onPlate = {};
    var steps = [function () { return door('tab', { to: 'prepare' }); }, function () { return door('new_project'); }];
    if (sets.printer) steps.push(function () {
      return door('pick_preset', { type: 'printer', name: sets.printer }).then(function (a) {
        // Newer Bambu Studio lists the printer by model with the nozzle in a list of its own, which starts on 0.4.
        var model = /^(.*) 0\.4 nozzle$/.exec(sets.printer);
        return a.ok || !model ? a : door('pick_preset', { type: 'printer', name: model[1] });
      });
    });
    (sets.filaments || []).slice(0, 1).forEach(function (f) {
      steps.push(function () {
        return door('pick_preset', { type: 'filament', filament: 1, name: f }).then(function (a) {
          if (a.ok) return a;
          // Bambu Studio 2.09 lists a filament without its printer ("Bambu ABS", not "Bambu ABS @BBL H2S"), once per
          // slot loaded with it, those first; a plate may also name only the plastic ("ABS"). The name the list itself
          // holds is picked by its own words: its first row is the loaded slot's.
          return door('presets', { type: 'filament', filament: 1 }).then(function (p) {
            var rows = ((p.ok && p.result && p.result.filament) || []).map(function (r) { return r.name; });
            var base = f.replace(/ @.*$/, ''), plastic = base.replace(/^(Bambu|Generic) /, '');
            var want = [base, 'Bambu ' + plastic, 'Bambu ' + plastic + ' Basic', 'Generic ' + plastic, plastic];
            var name = want.filter(function (w) { return rows.indexOf(w) >= 0; })[0];
            if (!name) {
              var near = rows.filter(function (r) { return r.toLowerCase().indexOf(plastic.toLowerCase()) >= 0; });
              if (near.length && near.every(function (r) { return r === near[0]; })) name = near[0];
            }
            return name ? door('pick_preset', { type: 'filament', filament: 1, name: name }) : a;
          });
        });
      });
    });
    if (sets.process) steps.push(function () { return door('pick_preset', { type: 'process', name: sets.process }); });
    // Every plate starts with support off: a plate before it may have turned it on, and the program carries a changed
    // setting across a printer switch (seen 12-16: an X1C plate's support made Fill bed spill the H2S's onto a second
    // plate, "does not fit"). show() turns it on where the slicer says a part needs it.
    steps.push(supportOff);
    (args.settings || []).forEach(function (s) { steps.push(function () { return door('settings', { tab: s.tab, set: s.set }); }); });
    // Each body of a part comes onto the plate as an object of its own (a case's base and lid, a fidget's two gears):
    // which objects each part brought is counted, so its copies are of all of them (seen 12-16: by the part's place in
    // the list, a lid was never turned and the next part's copies went to the wrong object).
    var bodies = [];
    var objectCount = function () { return door('status').then(function (a) { return a.ok ? { ok: true, n: (a.result.objects || []).length } : a; }); };
    items.forEach(function (it, i) {
      steps.push(function () {
        return objectCount().then(function (before) {
          if (!before.ok) return before;
          return addPart({ part: it.part, name: it.name, file: it.file, fileKey: it.fileKey }).then(function (a) {
            if (!a.ok) return a;
            return objectCount().then(function (after) { if (after.ok) bodies[i] = [before.n, Math.max(before.n + 1, after.n)]; return after.ok ? a : after; });
          });
        });
      });
    });
    // Every body its best side down, as the program's Auto orient turns them all (a lid printed flat, not where it sits
    // on its case); a build of the slicer before the door had orient: as they came.
    if (args.orient !== false) steps.push(function () { return step('orient', {}).then(function (a) { return a.ok || /has no "orient"/.test(a.error || '') ? { ok: true } : a; }); });
    items.forEach(function (it, i) {
      steps.push(function () {
        var r = bodies[i] || [i, i + 1], many = r[1] - r[0];
        if (it.fill && many === 1) return step('fill_bed', { object: r[0] });
        var n = it.fill ? 1 : it.copies;
        if (!(n > 1)) return Promise.resolve({ ok: true });
        var each = [];
        for (var o = r[0]; o < r[1]; o++) each.push(o);
        return each.reduce(function (p, o) {
          return p.then(function (a) { return a.ok ? step('clone', { object: o, copies: n - 1 }) : a; });
        }, Promise.resolve({ ok: true }));
      });
    });
    steps.push(function () { return step('arrange'); });
    steps.push(function () {
      return clearNotices().then(function (bad) {
        return bad || door('status').then(function (a) { if (a.ok && a.result) a.result.bodies = bodies.slice(); return a; });
      });
    });
    var last = null;
    return steps.reduce(function (p, step) {
      return p.then(function (bad) {
        if (bad) return bad;
        return step().then(function (a) {
          // A box in the way (a part that wants a question answered) is the person's to answer.
          if (!a.ok) return { ok: false, error: a.boxes ? a.error + '. It is theirs to answer or close in the slicer tab; then ask again.' : a.error, boxes: a.boxes };
          last = a; return null;
        });
      });
    }, Promise.resolve(null)).then(function (bad) { return bad || last; });
  }

  /**
   * How many fit one plate of this printer: one part alone, as many as the plate takes (the program's own Fill bed);
   * several parts, the most whole sets that arrange onto one plate.
   */
  function fit(args) {
    var items = args.items || [], most = Math.max(1, Math.min(200, args.most | 0 || 1));
    if (items.length === 1) {
      return lay({ presets: args.presets, items: [{ part: items[0].part, name: items[0].name, file: items[0].file, fileKey: items[0].fileKey, fill: true }] }).then(function (a) {
        if (!a.ok) return a;
        // A part of several bodies is not one object Fill bed can repeat: its whole sets are found by arranging.
        var b = a.result.bodies && a.result.bodies[0];
        if (b && b[1] - b[0] > 1) return several();
        var n = (a.result.objects || []).reduce(function (sum, o) { return sum + (o.copies || 0); }, 0);
        // Fill bed keeps to one plate; a part too big for the bed lands on a plate of its own making.
        return { ok: true, result: { sets: a.result.plates > 1 ? 0 : Math.floor(n / (items[0].per || 1)) } };
      });
    }
    function tryK(k) {
      return lay({ presets: args.presets, items: items.map(function (it) { return { part: it.part, name: it.name, file: it.file, fileKey: it.fileKey, copies: k * (it.per || 1) }; }) })
        .then(function (a) { return a.ok ? a.result.plates === 1 : Promise.reject(new Error(a.error)); });
    }
    function several() {
      var lo = 0, hi = most;
      function step() {
        if (lo >= hi) return Promise.resolve({ ok: true, result: { sets: lo } });
        var mid = Math.ceil((lo + hi) / 2);
        return tryK(mid).then(function (ok) { if (ok) lo = mid; else hi = mid - 1; return step(); });
      }
      return tryK(most).then(function (all) { if (all) return { ok: true, result: { sets: most } }; hi = most - 1; return step(); })
        .then(null, function (e) { return { ok: false, error: e && e.message || String(e) }; });
    }
    return several();
  }

  /**
   * The plate, sliced, with its numbers and picture; and its printer file kept in this tab under `keep`, so what is
   * printed later is the plate that was shown, whatever the tab does in between.
   */
  function show(args) {
    notices = [];
    var supports = args.supports == null ? 'auto' : args.supports, said = null;
    var before = args.lay ? lay(args.lay) : Promise.resolve({ ok: true, result: { plates: 1 } });
    var support = function (on) { return door('settings', { tab: 'process', set: on ? { enable_support: '1', support_type: 'tree(auto)' } : { enable_support: '0' } }); };
    // With support off the program arranges parts by what touches the bed, with it on by their whole outline: a laid
    // plate whose support is turned on is arranged again before it is sliced (seen 12-16: the Pico Case, on a small
    // foot, hung over the fidget's base; and the support setting alone did not make the program slice again).
    var arrangeAgain = function () {
      return step('arrange').then(function (a) {
        if (!a.ok) return a;
        return a.result && a.result.plates > 1 ? { ok: false, code: 'no_fit', error: 'With the support it needs, these parts do not fit one plate of this printer (' + a.result.plates + ' plates after Arrange).' } : a;
      });
    };
    return before.then(function (l) {
      if (!l.ok) return l;
      if (args.lay && l.result.plates !== 1) return { ok: false, code: 'no_fit', error: 'These parts do not fit one plate of this printer (' + l.result.plates + ' plates after Arrange).' };
      // auto: the plate starts with support off (lay turns it off), then the slicer's check.
      var set = supports === true || supports === false ? support(supports === true) : args.lay ? Promise.resolve({ ok: true }) : supportOff();
      return set.then(function (s) {
        if (!s.ok) return s;
        return supports === true && args.lay ? arrangeAgain() : s;
      }).then(function (s) {
        if (!s.ok) return s;
        return step('slice');
      }).then(function (r) {
        if (!r.ok || supports !== 'auto') return r;
        // The program's own check: a part it says needs support gets it (tree, auto), and the plate is sliced again.
        var need = (r.result.warnings || []).filter(function (w) { return w.support; });
        if (!need.length) return r;
        said = 'Support is on: the slicer said ' + need.map(function (w) { return w.says; }).join(' ');
        return support(true).then(function (s) { return s.ok ? arrangeAgain() : s; }).then(function (s) { return s.ok ? step('slice') : s; });
      }).then(function (r) {
        if (!r.ok) return r;
        r.result.supports = said ? 'on' : supports === true ? 'on' : 'off';
        if (said) r.result.supportsSaid = said;
        if (notices.length) r.result.notices = notices.slice();
        return door('picture').then(function (p) {
          if (p.ok && p.result) r.result.png = p.result.png;
          if (args.keep && r.result.png) keptPictures[String(args.keep)] = r.result.png;
          if (!args.keep) return r;
          return door('export').then(function (x) {
            if (!x.ok) { r.result.file = null; r.result.fileSay = /has no "export"/.test(x.error || '') ? 'no_export' : x.error; return r; }
            var kept = '/tmp/door/' + String(args.keep).replace(/[^\w.-]/g, '_') + '.gcode.3mf';
            try {
              if (x.result.path !== kept) { FS.writeFile(kept, FS.readFile(x.result.path)); FS.unlink(x.result.path); }
              r.result.file = kept; r.result.bytes = FS.stat(kept).size;
            } catch (e) { r.result.file = null; r.result.fileSay = String(e && e.message || e); }
            return r;
          });
        });
      });
    });
  }

  var keptPictures = {};   // keep name -> the plate's picture as it was shown
  /** A plate picture small enough for the account to keep with the print (it takes 390 000 characters at most). */
  function smaller(png) {
    if (!png || png.length < 380000) return Promise.resolve(png || null);
    return new Promise(function (done) {
      var img = new Image();
      img.onload = function () {
        var c = document.createElement('canvas'), k = Math.min(1, 384 / Math.max(img.width, img.height));
        c.width = Math.round(img.width * k); c.height = Math.round(img.height * k);
        var g = c.getContext('2d'); g.fillStyle = '#ffffff'; g.fillRect(0, 0, c.width, c.height); g.drawImage(img, 0, 0, c.width, c.height);
        var out = c.toDataURL('image/jpeg', 0.85);
        done(out.length < 380000 ? out : null);
      };
      img.onerror = function () { done(null); };
      img.src = png;
    });
  }

  /**
   * The kept printer file of a shown plate, through the account: to the printer, or with hold (Claude's print_ask) to
   * the person's Printers page, with its picture and numbers, waiting for THEIR Start (and their phone is told).
   */
  function send(args) {
    var bytes;
    try { bytes = FS.readFile(String(args.file || '')); } catch (e) { return Promise.resolve({ ok: false, code: 'changed', error: 'The sliced file of that plate is no longer in the slicer tab (it was reloaded or closed). Slice and show the plate again.' }); }
    if (args.bytes && bytes.length !== args.bytes) return Promise.resolve({ ok: false, code: 'changed', error: 'The sliced file is not the one that was shown. Slice and show the plate again.' });
    return printers('POST', 'print-upload', { printer: args.printer, print: args.print, bytes: bytes.length }).then(function (a) {
      if (!a || !a.ok) return { ok: false, code: a && a.code, error: (a && a.error) || 'Boolean3d did not take the file.' };
      var to = typeof Module !== 'undefined' && Module.b3dHome && Module.b3dHome.beside ? Module.b3dHome.beside(a.upload) : a.upload;
      return fetch(to, { method: 'PUT', headers: { 'Content-Type': 'application/octet-stream' }, body: bytes }).then(function (put) {
        if (!put.ok) return { ok: false, error: 'The file did not reach the Boolean3d account (' + put.status + ').' };
        var kept = keptPictures[String(args.file).replace(/^.*\//, '').replace(/\.gcode\.3mf$/, '')];
        return smaller(kept).then(function (picture) {
          var body = { printer: args.printer, print: args.print, name: args.name, bytes: bytes.length, slots: args.slots };
          if (args.hold) { body.hold = true; body.facts = args.facts || null; }
          if (picture) body.picture = picture;
          return printers('POST', 'print-start', body);
        }).then(function (s) {
          if (!s || !s.ok) return { ok: false, code: s && s.code, error: (s && s.error) || 'Boolean3d did not take the plate.' };
          try { FS.unlink(String(args.file)); } catch (e) { /* kept */ }
          return { ok: true, result: { print: s.print, bytes: bytes.length } };
        });
      }, function () { return { ok: false, error: 'The file did not reach the Boolean3d account. Is this computer online?' }; });
    });
  }

  /** A kept file no plate needs any more. */
  function forget(args) { try { FS.unlink(String(args.file || '')); } catch (e) { /* gone */ } return Promise.resolve({ ok: true, result: {} }); }

  function run(m) {
    var what = String(m.do || ''), args = m.args || {};
    var p;
    try {
      p = what === 'add_part' ? addPart(args)
        : what === 'show' ? long(args.key, function () { return show(args); })
        : what === 'fit' ? long(args.key, function () { return fit(args); })
        : what === 'lay' ? long(args.key, function () { return lay(args); })
        : what === 'send' ? send(args)
        : what === 'forget' ? forget(args)
        : what === 'export' ? Promise.resolve({ ok: false, error: 'the door has no "export" for Claude' })
        : door(what, args);
    } catch (e) { p = Promise.reject(e); }
    Promise.resolve(p).then(null, function (e) { return { ok: false, error: 'The slicer tab could not do that: ' + (e && e.message || e) }; })
      .then(function (answer) { say({ op: 'answer', id: m.id, answer: answer }); });
  }

  // ── the refresh offer: a part on this plate has a newer save in Boolean3d ──
  var bar = null, barWords = null, barBtn = null, refreshing = false, refreshSaid = '';
  function drawBar() {
    if (!document.body) return;
    var old = staleNames();
    if (!bar) {
      bar = document.createElement('div');
      bar.setAttribute('data-testid', 'slicer-newer-save');
      bar.setAttribute('role', 'status');
      bar.style.cssText = 'position:fixed;left:50%;top:10px;transform:translateX(-50%);z-index:2147483000;display:flex;gap:10px;align-items:center;'
        + 'max-width:calc(100vw - 32px);box-sizing:border-box;padding:8px 10px 8px 14px;border-radius:10px;background:#1d2026;color:#e8eaed;'
        + 'border:1px solid #3a404b;box-shadow:0 6px 24px rgba(0,0,0,.35);font:14px/1.35 system-ui,sans-serif';
      barWords = document.createElement('span');
      barBtn = document.createElement('button');
      barBtn.type = 'button';
      barBtn.textContent = 'Refresh';
      barBtn.setAttribute('data-testid', 'slicer-refresh');
      barBtn.style.cssText = 'font:inherit;font-weight:600;padding:6px 12px;border-radius:8px;border:1px solid #3b82f6;background:#3b82f6;color:#fff;cursor:pointer';
      barBtn.onclick = function () { refresh(); };
      bar.appendChild(barWords); bar.appendChild(barBtn);
      document.body.appendChild(bar);
    }
    bar.hidden = !old && !refreshSaid;
    bar.style.display = bar.hidden ? 'none' : 'flex';
    barBtn.hidden = !old || refreshing;
    barBtn.style.display = barBtn.hidden ? 'none' : '';
    barWords.textContent = refreshing ? 'Putting the newest save of ' + old + ' on the plate…'
      : old ? old + (Object.keys(stale).length > 1 ? ' were' : ' was') + ' changed in Boolean3d after ' + (Object.keys(stale).length > 1 ? 'they were' : 'it was') + ' put on this plate. Refresh lays the plate again with the newest save.'
        : refreshSaid;
  }
  /** Refresh: the plate laid again with each part's newest save (the parts it had, the way they were put on it). */
  function refresh() {
    if (refreshing || !staleNames()) return;
    refreshing = true; refreshSaid = ''; drawBar();
    var from = seq;
    Object.keys(stale).forEach(function (k) { delete partBytes[k]; });
    // A part's file parked for this printer is the save it was made from: an older part is fetched as its newest.
    var fresh = function (it) { return stale[it.part] ? Object.assign({}, it, { file: undefined, fileKey: undefined }) : it; };
    var again = lastLay ? lay(Object.assign({}, lastLay, { items: (lastLay.items || []).map(fresh) })) : (function () {
      var items = Object.keys(onPlate).map(function (k) { return fresh(onPlate[k].item); });
      return door('new_project').then(function (a) {
        if (!a.ok) return a;
        return items.reduce(function (p, it) { return p.then(function (bad) { return bad || addPart(it).then(function (x) { return x.ok ? null : x; }); }); }, Promise.resolve(null))
          .then(function (bad) { return bad || door('arrange'); });
      });
    })();
    return Promise.resolve(again).then(null, function (e) { return { ok: false, error: String(e && e.message || e) }; }).then(function (a) {
      refreshing = false;
      if (a && a.ok) { Object.keys(stale).forEach(function (k) { if ((staleSeq[k] || 0) <= from) delete stale[k]; }); refreshSaid = ''; } else refreshSaid = 'The plate could not be laid again: ' + ((a && a.error) || 'the slicer did not say why') + '.';
      drawBar();
      return a;
    });
  }
  /** The connector says a part has a newer save: its old copy goes, and the plate holding it says so. */
  function newerSave(m) {
    if (!m || !m.id) return;
    delete partBytes[m.id];
    if (onPlate[m.id]) { stale[m.id] = onPlate[m.id].name || m.name || 'The part'; staleSeq[m.id] = ++seq; refreshSaid = ''; drawBar(); }
  }
  if (openedOld) {
    onPlate[openedOld.part] = { name: openedOld.name, item: { part: openedOld.part, name: openedOld.name } };
    stale[openedOld.part] = openedOld.name;
    if (document.body) drawBar(); else document.addEventListener('DOMContentLoaded', drawBar);
  }

  var ws = null, retry = 2000, told = '', off = false, opened = false;
  function say(m) { try { if (ws && ws.readyState === 1) ws.send(JSON.stringify(m)); } catch (e) { /* the line dropped: it comes back */ } }
  function connect() {
    if (ws || off) return;
    var l = link() || first;
    if (!l) { setTimeout(connect, 15000); return; }
    var line;
    try { line = new WebSocket(base.replace(/^http/, 'ws') + '/tab?kind=slicer', ['b3d', l.key]); } catch (e) { setTimeout(connect, retry); return; }
    ws = line;
    line.onopen = function () { opened = true; retry = 2000; told = JSON.stringify(info()); say({ op: 'hello', info: info() }); };
    line.onmessage = function (e) {
      if (e.data === 'pong') return;
      var m; try { m = JSON.parse(e.data); } catch (x) { return; }
      if (m.op === 'act') run(m);
      else if (m.op === 'file') newerSave(m);
    };
    line.onclose = function (e) {
      if (ws === line) ws = null;
      // Claude taken off the account, or a key the account no longer has: this browser stops asking.
      if (e.code === 4403 || e.code === 4401) { off = true; try { localStorage.removeItem(KEEP); } catch (x) { /* */ } return; }
      // A line refused before it opened (not linked any more, a key gone) is asked for rarely.
      setTimeout(connect, retry); retry = Math.min(opened ? 60000 : 600000, retry * 2);
    };
    line.onerror = function () { /* onclose follows */ };
  }
  setInterval(function () { try { if (ws && ws.readyState === 1) ws.send('ping'); } catch (e) { /* */ } }, 25000);
  setInterval(function () {
    if (!ws || ws.readyState !== 1) return;
    var now = JSON.stringify(info());
    if (now !== told) { told = now; say({ op: 'info', info: info() }); }
  }, 1500);
  connect();
})();
