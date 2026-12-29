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
//   lay { presets, items, orient?, filamentOf? }   a fresh plate set for one printer, each part turned to its best side
//                             down (the program's own Auto orient; orient: false keeps them as they came), its copies,
//                             arranged. filamentOf (per item, per object: { filament, parts? }): each object's and
//                             body's filament, one per AMS slot the plate prints from (presets.filaments, in order)
//   fit { presets, items, most }   how many (whole sets) fit one plate of that printer
//   show { lay?, keep?, key, supports? } slice, then the plate's numbers and its picture in one answer; `keep`: its
//                             printer file is kept in this tab under that name (needs the door's `export`).
//                             supports "auto" (left out): the program's own check says when a part needs support
//                             ("It seems object X has large overhangs ... enable support generation"); then support is
//                             turned on (tree, auto) and the plate sliced again. true: on from the start; false: never.
//   THE SLICER'S OWN BOXES (slicer-1228): every box the program puts up while Claude works (a notice like "Connect H2S
//   failed", "unsaved changes" on a preset switch, "save the project?", an update notice, a plate warning) is answered
//   here with the button that changes and saves nothing (`BUTTONS`: Discard, Don't save, Later, Close, No, Cancel, OK,
//   in that order; a box of one button, that button), and each comes back in `dialogs` in the box's own words with the
//   button pressed, for the chat to say. A box none of those buttons answers stays the person's (said, never guessed).
//   send { printer, print, name, slots, file, bytes, hold, facts }   a kept printer file to the person's account, with
//                             hold (the only way the connector asks, print_ask in server/claude-connector/jobs.js) as a
//                             plate waiting on their Printers page for THEIR Start, with its picture and numbers (facts);
//                             the file is the plate that was shown.
//   look { key }   the plate sliced as it is (its settings untouched), its printer file kept, with the door's own
//                             objects and status: the connector reads where everything sits and what the slicer decided
//   file_bytes { file, from, size }   a part of a kept printer file, as base64 (the chat's plate view reads its
//                             toolpaths from it; only files this line kept)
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
  // The browser of the Boolean3d tab that opened this one (b3d-browser in the opening address, then it goes): a chat's
  // first plate takes a slicer tab of its own tab's browser (server/claude-connector/jobs.js slicerFor, tab-rule-1229).
  var opener = null;
  try {
    var hb = new URLSearchParams(location.hash.slice(1));
    if (hb.get('b3d-browser')) {
      sessionStorage.setItem('b3d-claude-browser', hb.get('b3d-browser').slice(0, 40));
      hb.delete('b3d-browser');
      history.replaceState(null, '', location.pathname + location.search + (String(hb) ? '#' + hb : ''));
    }
    opener = sessionStorage.getItem('b3d-claude-browser');
  } catch (e) { /* no storage: no browser said */ }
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

  // This tab's own name, kept through a reload of it; a tab duplicated by the browser (which copies sessionStorage too)
  // is another tab and takes a name of its own.
  var tabName = null;
  try {
    var nav = typeof performance !== 'undefined' && performance.getEntriesByType ? performance.getEntriesByType('navigation')[0] : null;
    tabName = nav && nav.type === 'reload' ? sessionStorage.getItem('b3d-slicer-tab') : null;
    if (!tabName) { tabName = 'slicer-' + Math.random().toString(36).slice(2, 10); sessionStorage.setItem('b3d-slicer-tab', tabName); }
  } catch (e) { tabName = null; }

  var hasDoor = function () { return typeof B3DDoor !== 'undefined' && !!B3DDoor.act; };
  var running = function () { return typeof Module !== 'undefined' && !!Module.wxRunning && !!Module.wxRunning(); };
  function info() {
    var old = staleNames();
    var o = { title: document.title, address: location.origin + location.pathname, showing: document.visibilityState === 'visible',
      program: PROGRAM, door: hasDoor(), ready: hasDoor() && running(), holds: true,   // holds: send keeps a plate for the person's Start (12-15)
      gcode: true };   // gcode: send hands a Klipper or Prusa printer the plate's G-code (`as`), not its .gcode.3mf (12-29)
    // This tab's own name, kept through a reload (its line's id is new each time): a chat keeps slicing in it.
    if (tabName) o.tab = tabName;
    if (opener) o.browser = opener;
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

  // The slicer's boxes answered during the work under way: { title, says, pressed }, said with its answer. Each call
  // collects its own (withDialogs): one call never says another's boxes.
  var collecting = [], backCollecting = [];
  /** Is the plate on the program Claude's own (laid by lay since this tab opened), not the person's work by hand? */
  var claudesPlate = false;
  var leftAs = null;   // the plate's objects as Claude's last work left them: changed since, the plate is the person's again
  /**
   * The buttons that answer a box without changing or saving anything, best first (the slicer runs exactly
   * as for a person, no hidden setting change): unsaved preset changes are discarded (never transferred into the next
   * preset, never saved into the person's own presets), a project is not saved, an update notice waits for later, a
   * question is answered no, a notice is taken (OK: the step Claude asked for goes on), else the box is closed or
   * cancelled. "Skip this version" and "remember my choice" are never pressed: they would keep a choice for the person.
   * A box that would throw work away (Discard, Don't save) is Claude's only on a plate Claude laid: on the person's own
   * work by hand it is theirs.
   */
  var BUTTONS = ['discard', 'discard changes', "don't save", 'do not save', 'dont save', 'not save', 'later', 'remind me later', 'not now',
    'no', 'ok', 'got it', 'close', 'cancel'];
  var THROWS = /^(discard|discard changes|don't save|do not save|dont save|not save|save|transfer|keep)$/;
  var plainButton = function (b) { return String(b || '').replace(/&/g, '').replace(/[.\u2026]+$/, '').trim().toLowerCase(); };
  /** The button a box is answered with, or null when none of BUTTONS fits (the box stays the person's). */
  function buttonFor(x) {
    var buttons = x.buttons || [];
    if (!claudesPlate && buttons.some(function (b) { return THROWS.test(plainButton(b)); })) return null;
    if (buttons.length === 1) return buttons[0];
    for (var i = 0; i < BUTTONS.length; i++) {
      for (var j = 0; j < buttons.length; j++) if (plainButton(buttons[j]) === BUTTONS[i]) return buttons[j];
    }
    return null;
  }
  /** The plate's objects as one word, to see a change by hand. */
  function plateOf(st) { return JSON.stringify(((st && st.result && st.result.objects) || []).map(function (o) { return [o.name, o.copies]; })); }
  /** A box as the chat says it: its title, its own words, and the button pressed. */
  function boxWords(d) {
    var says = (d.says || []).join(' ').trim();
    return '"' + (d.title || 'Slicer') + '"' + (says ? ': ' + says : '') + ' (Claude pressed "' + d.pressed + '")';
  }
  /** Every open box answered (BUTTONS), its words kept; null, or the answer naming a box none of them answers. */
  function clearNotices(round) {
    if (!hasDoor()) return Promise.resolve(null);
    return door('boxes').then(function (b) {
      var open = b && b.ok ? b.result || [] : [];
      if (!open.length) return null;
      var asks = open.filter(function (x) { return !buttonFor(x); });
      if (asks.length) return { ok: false, error: 'A box in the slicer asks the person: ' + asks.map(function (x) { return '"' + x.title + '" (' + (x.says || []).join(' ') + ': ' + (x.buttons || []).join(', ') + ')'; }).join('; ') + '. It is theirs to answer in the slicer tab; then ask again.', boxes: asks };
      return open.reduce(function (p, x) {
        return p.then(function () {
          var pressed = buttonFor(x);
          var d = { title: x.title || '', says: (x.says || []).slice(), buttons: (x.buttons || []).slice(), pressed: pressed };
          collecting.forEach(function (list) { list.push(d); });
          return door('press', { button: pressed }).then(function () { return pause(300); });
        });
      }, Promise.resolve()).then(function () {
        // Pressing one box can put up the next ("Discard" then "Save the project?"): looked at again, a few times.
        return (round || 0) < 4 ? clearNotices((round || 0) + 1) : null;
      });
    });
  }
  /** One door step; a notice that held it is pressed away and the step asked once more. */
  // Steps that add to the plate: asked twice they add twice.
  var ADDS = { add_part: 1, clone: 1, fill_bed: 1, add_modifier: 1, cut: 1, open_files: 1 };
  function step(what, args) {
    return door(what, args).then(function (a) {
      if (a.ok || !(a.boxes || /a box is open/.test(a.error || ''))) return a;
      // The real door keeps a step held by a box (`pending`): it goes on once the box is answered. One that adds to the
      // plate is then not asked again (it would add twice); the plate as it is then is its answer.
      if (a.pending && ADDS[what]) return clearNotices().then(function (bad) { return bad || pause(1500).then(function () { return door('status'); }); });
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
      return step('add_part', { path: path }).then(function (a) {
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

  // The settings Claude set on this tab's plates, each with what it was before (a setting only for the plate
  // it was said for): a later plate puts each back first, unless it is said again, and says so.
  var setByClaude = {};   // 'tab key' -> { tab, key, was, now }
  /** A setting set, its value before kept the first time (to be put back). */
  function setting(tab, set) {
    var keys = Object.keys(set || {});
    return door('settings', { tab: tab, get: keys }).then(function (g) {
      var before = g && g.ok && g.result && g.result.values ? g.result.values : {};
      keys.forEach(function (k) { if (!setByClaude[tab + ' ' + k] && k in before) setByClaude[tab + ' ' + k] = { tab: tab, key: k, was: before[k] }; });
      return step('settings', { tab: tab, set: set });
    }).then(function (a) {
      if (a.ok) keys.forEach(function (k) { if (setByClaude[tab + ' ' + k]) setByClaude[tab + ' ' + k].now = set[k]; });
      return a;
    });
  }
  /** The settings an earlier plate set, put back where they still hold that plate's value; what was put back. */
  function putBack(putBackSaid, ownSettings) {
    // A key this plate sets itself is not put back (it is set again just after, and was never back)
    var own = {};
    (ownSettings || []).forEach(function (o) { Object.keys(o.set || {}).forEach(function (k) { own[o.tab + ' ' + k] = 1; }); });
    var list = Object.keys(setByClaude).filter(function (k) { return !own[k]; }).map(function (k) { return setByClaude[k]; });
    var keep = {};
    Object.keys(setByClaude).forEach(function (k) { if (own[k]) keep[k] = setByClaude[k]; });
    setByClaude = keep;
    return list.reduce(function (p, s) {
      return p.then(function (bad) {
        if (bad) return bad;
        return door('settings', { tab: s.tab, get: [s.key] }).then(function (g) {
          var now = g && g.ok && g.result && g.result.values ? g.result.values[s.key] : undefined;
          if (now === undefined || String(now) !== String(s.now) || String(now) === String(s.was)) return null;
          var set = {}; set[s.key] = s.was;
          return step('settings', { tab: s.tab, set: set }).then(function (a) {
            if (!a.ok) return a;
            var words = s.key + ' back to ' + s.was + ' (' + s.now + ' was for the plate before)';
            putBackSaid.push(words);
            backCollecting.forEach(function (list) { list.push(words); });
            return null;
          });
        });
      });
    }, Promise.resolve(null)).then(function (bad) { return bad || { ok: true }; });
  }

  /** Support off, when it is on (read first: a setting set to what it is already marks the preset changed for nothing). */
  function supportOff() {
    return door('settings', { tab: 'process', get: ['enable_support'] }).then(function (g) {
      var now = g.ok && g.result && g.result.values ? g.result.values.enable_support : null;
      return now === '1' || now === 1 || now === true ? step('settings', { tab: 'process', set: { enable_support: '0' } }) : { ok: true };
    });
  }

  /** A fresh plate set for one printer: its presets, then the parts with their copies, arranged. */
  function lay(args) {
    var sets = args.presets || {}, items = args.items || [];
    lastLay = args;
    onPlate = {};
    // A box the program put up before (an update notice as it loaded, a notice of the plate before) is answered first;
    // each step after that a box holds is answered and the step asked again (step): a new project asks to save the old
    // one, a preset switch asks about unsaved changes.
    var steps = [function () {
        // Changed by hand since Claude laid it (a part added or taken off, its copies changed): the person's work, theirs
        // to throw away. The door's status says no positions or hand-set settings: a part only moved is not seen.
        return door('status').then(function (st) {
          if (claudesPlate && leftAs !== null && st && st.ok && plateOf(st) !== leftAs) claudesPlate = false;
          return clearNotices().then(function (bad) { return bad || { ok: true }; });
        });
      },
      function () { return step('tab', { to: 'prepare' }); },
      // From here the plate is Claude's: a box about throwing it away is Claude's to answer on later plates.
      function () { return step('new_project').then(function (a) { if (a.ok) claudesPlate = true; return a; }); }];
    var backSaid = [];
    var notSet = [];   // a filament, or an object's or body's filament, the program refused: said, never a stopped plate
    var noFilament = {};   // a filament the program would not add: what was to print from it goes on filament 1
    // The parts' files' own settings (it.own): put on (each {object, part?, set, words}), refused, height ranges kept in the file.
    var ownAsked = [], ownNotKept = [], ownRanges = [], ownOver = [];
    if (sets.printer) steps.push(function () {
      return step('pick_preset', { type: 'printer', name: sets.printer }).then(function (a) {
        // Newer Bambu Studio lists the printer by model with the nozzle in a list of its own, which starts on 0.4.
        var model = /^(.*) 0\.4 nozzle$/.exec(sets.printer);
        return a.ok || !model ? a : step('pick_preset', { type: 'printer', name: model[1] });
      });
    });
    // One filament per AMS slot the plate prints from (jobs.js, amsMatch.js), each its own preset; a plate of one
    // plastic, one.
    (sets.filaments || []).slice(0, args.filamentOf ? 16 : 1).forEach(function (f, k) {
      var slot = k + 1;
      steps.push(function () {
        return step('pick_preset', { type: 'filament', filament: slot, name: f }).then(function (a) {
          if (a.ok) return a;
          // Bambu Studio 2.09 lists a filament without its printer ("Bambu ABS", not "Bambu ABS @BBL H2S"), once per
          // slot loaded with it, those first; a plate may also name only the plastic ("ABS"). The name the list itself
          // holds is picked by its own words: its first row is the loaded slot's.
          return door('presets', { type: 'filament', filament: slot }).then(function (p) {
            var rows = ((p.ok && p.result && p.result.filament) || []).map(function (r) { return r.name; });
            var base = f.replace(/ @.*$/, ''), plastic = base.replace(/^(Bambu|Generic) /, '');
            var want = [base, 'Bambu ' + plastic, 'Bambu ' + plastic + ' Basic', 'Generic ' + plastic, plastic];
            var name = want.filter(function (w) { return rows.indexOf(w) >= 0; })[0];
            if (!name) {
              var near = rows.filter(function (r) { return r.toLowerCase().indexOf(plastic.toLowerCase()) >= 0; });
              if (near.length && near.every(function (r) { return r === near[0]; })) name = near[0];
            }
            return name ? step('pick_preset', { type: 'filament', filament: slot, name: name }) : a;
          });
        }).then(function (a) {
          if (a.ok || k === 0) return a;
          noFilament[slot] = true;
          notSet.push('filament ' + slot + ' (' + f + ') could not be added: ' + (a.error || 'the slicer refused') + '; what was to print from it prints from filament 1');
          return { ok: true };
        });
      });
    });
    if (sets.process) steps.push(function () { return step('pick_preset', { type: 'process', name: sets.process }); });
    // Every plate starts with support off: a plate before it may have turned it on, and the program carries a changed
    // setting across a printer switch (seen 12-16: an X1C plate's support made Fill bed spill the H2S's onto a second
    // plate, "does not fit"). show() turns it on where the slicer says a part needs it.
    // A setting said for an earlier plate is put back (and said) before this plate's own are set: only what is said for
    // a plate is on it.
    // The process settings the parts' files carry, changed by their maker from the system preset (each item's `own`,
    // js/slicer/settingsOf3mf.js): on the plate before Claude's own (which are asked for this plate and stand over them).
    var fileProcess = {};
    items.forEach(function (it) { var p = it.own && it.own.process; if (p) Object.keys(p).forEach(function (k) { fileProcess[k] = p[k]; }); });
    var ownSet = (args.settings || []).concat(Object.keys(fileProcess).length ? [{ tab: 'process', set: fileProcess }] : []);
    steps.push(function () { return putBack(backSaid, ownSet); });
    steps.push(supportOff);
    if (Object.keys(fileProcess).length) steps.push(function () { return setting('process', fileProcess).then(function (a) { if (!a.ok) ownNotKept.push('the file\'s own process settings (' + settingWords(fileProcess) + ') could not be set: ' + (a.error || 'the slicer refused')); return { ok: true }; }); });
    (args.settings || []).forEach(function (s) { steps.push(function () { return setting(s.tab, s.set); }); });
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
    // Each part's file's own settings, put back on its objects and their parts (a modifier's too): the program's import
    // of a part keeps only each object's and part's filament (Bambu Studio Plater.cpp load_files, `!load_config`:
    // config.reset(), the extruder kept). His bracket's 4 walls and 40% infill sliced as the preset's 2 and 15% (12-29).
    // Height ranges stay in the file (its 3MF reader keeps them through the import). What could not be set is said.
    items.forEach(function (it, i) {
      var list = it.own && it.own.objects;
      if (!list || !list.length) return;
      steps.push(function () {
        var r = bodies[i] || [i, i + 1], many = r[1] - r[0], asks = [], name = String(it.name || 'Part');
        if (many !== list.length) ownNotKept.push('"' + name + '" came onto the plate as ' + many + ' objects, its file names ' + list.length + ': its settings went on the first ' + Math.min(many, list.length));
        // A setting Claude asks for this plate, and support (the plate's: show() turns it on where the slicer says a
        // part needs it), stand over an object's or part's own value: an object's own value would beat the plate's, so
        // those keys are left off it, and said (overridden).
        var plateKeys = { enable_support: 'the plate\'s support', support_type: 'the plate\'s support' };
        (args.settings || []).forEach(function (s) { Object.keys(s.set || {}).forEach(function (key) { plateKeys[key] = key + ' ' + s.set[key] + ', asked for this plate'; }); });
        var without = function (set, who) {
          if (!set) return null;
          var out = {}, n = 0;
          Object.keys(set).forEach(function (key) {
            if (plateKeys[key]) ownOver.push(who + ': ' + plateKeys[key] + ' (the file says ' + key + ' ' + set[key] + ')');
            else { out[key] = set[key]; n++; }
          });
          return n ? out : null;
        };
        for (var k = 0; k < Math.min(many, list.length); k++) {
          (function (o, x) {
            var who = '"' + (x.name || name) + '"';
            var own = without(x.settings, who);
            if (own) asks.push({ args: { object: o, set: own }, object: o, set: own, words: who });
            (x.parts || []).forEach(function (p, pi) {
              var words = (p.subtype === 'modifier_part' ? 'the modifier ' : 'the part ') + '"' + (p.name || pi + 1) + '" of ' + who;
              var set = without(p.settings, words);
              if (set) asks.push({ args: { object: o, part: pi, set: set }, object: o, part: pi, set: set, words: words });
            });
            (x.ranges || []).forEach(function (g) { ownRanges.push({ object: o, words: who + ' from ' + g.from + ' to ' + g.to + ' mm', set: g.settings }); });
          })(r[0] + k, list[k]);
        }
        return asks.reduce(function (p, x) {
          return p.then(function () {
            return step('settings', x.args).then(function (a) {
              if (a.ok) ownAsked.push(x);
              else ownNotKept.push('your file asked for ' + settingWords(x.set) + ' on ' + x.words + ': the slicer refused it (' + (a.error || 'no reason given') + ')');
            });
          });
        }, Promise.resolve()).then(function () { return { ok: true }; });
      });
    });
    // Each object its filament, and each of its bodies (a body's own setting is the one the program prints with), as
    // the person sets it in the object list: the object's and part's own `extruder` setting. Before copies are made, so each copy keeps it. A setting the
    // program refuses leaves that object on filament 1, and is said (filamentsNotSet), never a stopped plate.
    if (args.filamentOf) items.forEach(function (it, i) {
      var given = args.filamentOf[i];
      if (!given) return;
      steps.push(function () {
        var r = bodies[i] || [i, i + 1], many = r[1] - r[0], want = given;
        // A part whose file said nothing: each of its objects (and its first body) on the plate plastic's filament.
        if (given.whole) {
          want = [];
          for (var o = 0; o < many; o++) want.push({ filament: given.whole, parts: [given.whole] });
        }
        if (many !== want.length) notSet.push('"' + (it.name || 'Part') + '" came onto the plate as ' + many + ' objects, its file names ' + want.length + ': its filaments are the slicer\'s own');
        var asks = [];
        for (var k = 0; k < Math.min(many, want.length); k++) {
          (function (o, w) {
            var on = function (n) { return noFilament[n] ? 1 : n; };
            asks.push({ args: { object: o, set: { extruder: String(on(w.filament)) } }, words: 'object ' + (o + 1) + ' of "' + (it.name || 'Part') + '"', n: on(w.filament) });
            (w.parts || []).forEach(function (f, pi) { asks.push({ args: { object: o, part: pi, set: { extruder: String(on(f)) } }, words: 'body ' + (pi + 1) + ' of "' + (it.name || 'Part') + '"', n: on(f) }); });
          })(r[0] + k, want[k]);
        }
        return asks.reduce(function (p, x) {
          return p.then(function () {
            return step('settings', x.args).then(function (a) { if (!a.ok) notSet.push(x.words + ' is not on filament ' + x.n + ': ' + (a.error || 'the slicer refused')); });
          });
        }, Promise.resolve()).then(function () { return { ok: true }; });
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
        return bad || door('status').then(function (a) {
          if (a.ok && a.result) a.result.bodies = bodies.slice();
          if (a.ok && a.result && notSet.length) a.result.filamentsNotSet = notSet.slice();
          if (a.ok && a.result && (ownAsked.length || ownNotKept.length || ownRanges.length || ownOver.length || Object.keys(fileProcess).length)) {
            // A process setting Claude asked for this plate stands over the file's: said as such, never as lost.
            var asked = {};
            (args.settings || []).forEach(function (s) { if (s.tab === 'process' && s.set) Object.keys(s.set).forEach(function (k) { asked[k] = s.set[k]; }); });
            var proc = {}, over = [];
            Object.keys(fileProcess).forEach(function (k) { if (k in asked) over.push(k + ' ' + asked[k] + ' (the file says ' + fileProcess[k] + ')'); else proc[k] = fileProcess[k]; });
            a.result.own = { asked: ownAsked.slice(), notKept: ownNotKept.slice(), ranges: ownRanges.slice(), process: proc, overridden: over.concat(ownOver) };
          }
          // The plate as Claude laid it (its parts and copies): changed after this, it is the person's work again.
          if (a.ok) leftAs = plateOf(a);
          return a;
        });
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
    var supports = args.supports == null ? 'auto' : args.supports, said = null;
    var before = args.lay ? lay(args.lay) : Promise.resolve({ ok: true, result: { plates: 1 } });
    var support = function (on) { return step('settings', { tab: 'process', set: on ? { enable_support: '1', support_type: 'tree(auto)' } : { enable_support: '0' } }); };
    // With support off the program arranges parts by what touches the bed, with it on by their whole outline: a laid
    // plate whose support is turned on is arranged again before it is sliced (seen 12-16: the Pico Case, on a small
    // foot, hung over the fidget's base; and the support setting alone did not make the program slice again).
    var arrangeAgain = function () {
      return step('arrange').then(function (a) {
        if (!a.ok) return a;
        return a.result && a.result.plates > 1 ? { ok: false, code: 'no_fit', error: 'With the support it needs, these parts do not fit one plate of this printer (' + a.result.plates + ' plates after Arrange).' } : a;
      });
    };
    var notSet = null, own = null;
    return before.then(function (l) {
      if (!l.ok) return l;
      notSet = l.result && l.result.filamentsNotSet || null;
      own = l.result && l.result.own || null;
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
        // A box the slice itself put up (a plate warning with OK) is answered before the picture is taken.
        return r.ok ? clearNotices().then(function (bad) { return bad || r; }) : r;
      }).then(function (r) {
        if (!r.ok) return r;
        r.result.supports = said ? 'on' : supports === true ? 'on' : 'off';
        if (notSet) r.result.filamentsNotSet = notSet;
        if (said) r.result.supportsSaid = said;
        return checkOwn(own).then(function (c) { if (c) r.result.fileSettings = c; return step('picture'); }).then(function (p) {
          if (p.ok && p.result) r.result.png = p.result.png;
          if (args.keep && r.result.png) keptPictures[String(args.keep)] = r.result.png;
          if (!args.keep) return r;
          return keepFile(args.keep).then(function (k) {
            r.result.file = k.file; r.result.bytes = k.bytes;
            if (k.fileSay) r.result.fileSay = k.fileSay;
            return r;
          });
        });
      });
    });
  }

  /** "wall_loops 4, sparse_infill_density 40%". */
  function settingWords(set) { return Object.keys(set || {}).map(function (k) { return k + ' ' + set[k]; }).join(', '); }
  /** One setting's value as the file and the program write it ("40%" and "40", "4" and 4, " 0.2 " and "0.2"). */
  function sameValue(a, b) {
    var x = String(a).trim().toLowerCase().replace(/\s+/g, ''), y = String(b).trim().toLowerCase().replace(/\s+/g, '');
    if (x === y) return true;
    var nx = parseFloat(x.replace(/%$/, '')), ny = parseFloat(y.replace(/%$/, ''));
    return isFinite(nx) && isFinite(ny) && /^-?[\d.]+%?$/.test(x) && /^-?[\d.]+%?$/.test(y) && Math.abs(nx - ny) < 1e-6;
  }

  /**
   * After the slice: each setting the parts' files carry, read back off the plate as the program sliced it (the door's
   * settings get, on that object or part; the process's). No silent drops (12-29): -> {kept, notKept, unread, ranges,
   * overridden} in words, or null when no file carried any. `unread`: the program gave no value back for it (neither
   * kept nor lost is claimed).
   */
  function checkOwn(own) {
    if (!own) return Promise.resolve(null);
    var kept = [], notKept = own.notKept.slice(), unread = [];
    function check(args, want, words) {
      var keys = Object.keys(want);
      return door('settings', Object.assign({}, args, { get: keys })).then(function (g) {
        var got = (g && g.ok && g.result && g.result.values) || {};
        var same = [], used = [], none = [];
        keys.forEach(function (k) {
          if (got[k] === undefined || got[k] === null) none.push(k);
          else if (sameValue(got[k], want[k])) same.push(k + ' ' + want[k]);
          else used.push(k);
        });
        if (same.length) kept.push(words + ': ' + same.join(', '));
        if (used.length) notKept.push('your file asked for ' + used.map(function (k) { return k + ' ' + want[k]; }).join(', ') + ' on ' + words + '; slicing used '
          + used.map(function (k) { return k + ' ' + got[k]; }).join(', '));
        if (none.length) unread.push(words + ': ' + none.join(', '));
      }, function () { unread.push(words + ': ' + keys.join(', ')); });
    }
    var all = own.asked.map(function (x) {
      var args = { object: x.object }; if (x.part != null) args.part = x.part;
      return function () { return check(args, x.set, x.words); };
    });
    if (Object.keys(own.process || {}).length) all.push(function () { return check({ tab: 'process' }, own.process, 'the plate (its process)'); });
    return all.reduce(function (p, f) { return p.then(f); }, Promise.resolve()).then(function () {
      var out = { kept: kept, notKept: notKept };
      if (unread.length) out.unread = unread;
      // Height ranges travel in the file (the program's 3MF reader keeps them through its import); its door reads none back.
      if (own.ranges.length) out.ranges = own.ranges.map(function (g) { return g.words + ': ' + settingWords(g.set); });
      if (own.overridden && own.overridden.length) out.overridden = own.overridden;
      return out;
    });
  }

  /** The sliced plate's printer file (the door's export), kept in this tab under a name: { file, bytes } or { file: null, fileSay }. */
  function keepFile(name) {
    return step('export').then(function (x) {
      if (!x.ok) return { file: null, fileSay: /has no "export"/.test(x.error || '') ? 'no_export' : x.error };
      var kept = '/tmp/door/' + String(name).replace(/[^\w.-]/g, '_') + '.gcode.3mf';
      try {
        if (x.result.path !== kept) { FS.writeFile(kept, FS.readFile(x.result.path)); FS.unlink(x.result.path); }
        return { file: kept, bytes: FS.stat(kept).size };
      } catch (e) { return { file: null, fileSay: String(e && e.message || e) }; }
    });
  }

  /**
   * The plate as it is, sliced by the program's own Slice with its settings as they are (nothing set or turned on
   * here), its printer file kept for the connector to read (where everything sits, what the slicer decided:
   * server/claude-connector/plateLook.js), with the door's own objects (each one's box as the program gives it) and
   * status.
   */
  function look(args) {
    return step('slice').then(function (r) {
      if (!r.ok) return r;
      return clearNotices().then(function (bad) {
        if (bad) return bad;
        return keepFile('look-' + String(args.key || 'plate')).then(function (k) {
          if (!k.file) return { ok: false, code: k.fileSay === 'no_export' ? 'no_export' : 'no_file', error: k.fileSay === 'no_export' ? 'This slicer tab cannot hand over its sliced file (its door has no "export"): reload it for the newest.' : 'The sliced file could not be kept: ' + k.fileSay };
          return door('status').then(function (st) {
            return door('objects').then(function (ob) {
              return { ok: true, result: { slice: r.result, file: k.file, bytes: k.bytes, status: st && st.ok ? st.result : null,
                objects: ob && ob.ok ? ob.result : null, objectsSay: ob && ob.ok ? null : (ob && ob.error) || null } };
            });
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
   * The G-code of a kept printer file: plate 1's (Metadata/plate_1.gcode, as the program packs a sliced plate into its
   * .gcode.3mf), or the file itself when it is G-code already. A Klipper or Prusa printer reads G-code; a .gcode.3mf is
   * a Bambu Lab printer's. -> Promise<Uint8Array>, rejected with why.
   */
  function gcodeOf(bytes) {
    if (!(bytes.length > 4 && bytes[0] === 0x50 && bytes[1] === 0x4b && bytes[2] === 3 && bytes[3] === 4)) return Promise.resolve(bytes);
    var dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), end = -1;
    for (var i = bytes.length - 22; i >= Math.max(0, bytes.length - 22 - 65535); i--) if (dv.getUint32(i, true) === 0x06054b50) { end = i; break; }
    if (end < 0) return Promise.reject(new Error('The sliced file is not one the slicer packs.'));
    var n = dv.getUint16(end + 10, true), at = dv.getUint32(end + 16, true), entry = null;
    for (var k = 0; k < n && dv.getUint32(at, true) === 0x02014b50; k++) {
      var nameLen = dv.getUint16(at + 28, true), extra = dv.getUint16(at + 30, true), note = dv.getUint16(at + 32, true);
      var name = new TextDecoder().decode(bytes.subarray(at + 46, at + 46 + nameLen));
      if (/^Metadata\/plate_1\.gcode$/.test(name)) entry = { method: dv.getUint16(at + 10, true), size: dv.getUint32(at + 20, true), local: dv.getUint32(at + 42, true) };
      at += 46 + nameLen + extra + note;
    }
    if (!entry) return Promise.reject(new Error('The sliced file holds no G-code.'));
    var from = entry.local + 30 + dv.getUint16(entry.local + 26, true) + dv.getUint16(entry.local + 28, true);
    var packed = bytes.slice(from, from + entry.size);
    if (entry.method === 0) return Promise.resolve(packed);
    if (entry.method !== 8 || typeof DecompressionStream === 'undefined') return Promise.reject(new Error('This browser cannot unpack the sliced file.'));
    return new Response(new Blob([packed]).stream().pipeThrough(new DecompressionStream('deflate-raw'))).arrayBuffer().then(function (b) { return new Uint8Array(b); });
  }

  /**
   * The kept printer file of a shown plate, through the account: to the printer, or with hold (Claude's print_ask) to
   * the person's Printers page, with its picture and numbers, waiting for THEIR Start (and their phone is told).
   * `as: 'gcode'`: the plate's G-code goes (a Klipper or Prusa printer's), not the .gcode.3mf it is kept in.
   */
  function send(args) {
    var kept;
    try { kept = FS.readFile(String(args.file || '')); } catch (e) { return Promise.resolve({ ok: false, code: 'changed', error: 'The sliced file of that plate is no longer in the slicer tab (it was reloaded or closed). Slice and show the plate again.' }); }
    if (args.bytes && kept.length !== args.bytes) return Promise.resolve({ ok: false, code: 'changed', error: 'The sliced file is not the one that was shown. Slice and show the plate again.' });
    var made = args.as === 'gcode' ? gcodeOf(kept) : Promise.resolve(kept), bytes;
    return made.then(function (b) { bytes = b; return printers('POST', 'print-upload', { printer: args.printer, print: args.print, bytes: bytes.length }); },
      function (e) { return { ok: false, code: 'changed', error: (e && e.message || String(e)) + ' Slice and show the plate again.' }; }).then(function (a) {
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
          return { ok: true, result: { print: s.print, bytes: bytes.length, told: s.told } };   // told: phones and browsers that heard of a held plate
        });
      }, function () { return { ok: false, error: 'The file did not reach the Boolean3d account. Is this computer online?' }; });
    });
  }

  /**
   * A part of a kept printer file, for the chat's plate view (server/claude-connector/jobs.js reads the plate's
   * toolpaths from it): `size` bytes from `from`, as base64, and the file's whole length. Only the printer files this
   * line kept (show's `keep`), never another file of the tab.
   */
  function fileBytes(args) {
    var name = String(args.file || '');
    if (!/^\/tmp\/door\/[\w.-]+\.gcode\.3mf$/.test(name)) return Promise.resolve({ ok: false, error: 'Only a plate file this tab kept can be read.' });
    var all;
    try { all = FS.readFile(name); } catch (e) { return Promise.resolve({ ok: false, code: 'changed', error: 'The sliced file of that plate is no longer in the slicer tab.' }); }
    var from = Math.max(0, args.from | 0), size = Math.max(1, Math.min(600000, args.size | 0 || 600000));
    var part = all.subarray(from, Math.min(all.length, from + size)), bin = '';
    for (var i = 0; i < part.length; i += 0x8000) bin += String.fromCharCode.apply(null, part.subarray(i, i + 0x8000));
    return Promise.resolve({ ok: true, result: { from: from, bytes: btoa(bin), length: all.length } });
  }

  /** A kept file no plate needs any more. */
  function forget(args) { try { FS.unlink(String(args.file || '')); } catch (e) { /* gone */ } return Promise.resolve({ ok: true, result: {} }); }

  /** Long work with the slicer's boxes it answered on the way, said with its answer (also when it failed). */
  function withDialogs(fn) {
    return function () {
      var dialogs = [], back = [];
      collecting.push(dialogs); backCollecting.push(back);
      var done = function () {
        collecting = collecting.filter(function (l) { return l !== dialogs; });
        backCollecting = backCollecting.filter(function (l) { return l !== back; });
      };
      return Promise.resolve().then(fn).then(function (a) {
        done();
        // A setting of an earlier plate put back on the way (lay): said with the answer, whatever the work was.
        if (a && back.length) { if (a.ok && a.result) a.result.putBack = back; else a.putBack = back; }
        if (a && dialogs.length) {
          var said = dialogs.map(function (d) { return { title: d.title, says: d.says, buttons: d.buttons, pressed: d.pressed, words: boxWords(d) }; });
          if (a.ok && a.result) a.result.dialogs = said; else a.dialogs = said;
        }
        return a;
      }, function (e) { done(); throw e; });
    };
  }

  function run(m) {
    var what = String(m.do || ''), args = m.args || {};
    var p;
    try {
      p = what === 'add_part' ? withDialogs(function () { return addPart(args); })()
        : what === 'show' ? long(args.key, withDialogs(function () { return show(args); }))
        : what === 'fit' ? long(args.key, withDialogs(function () { return fit(args); }))
        : what === 'lay' ? long(args.key, withDialogs(function () { return lay(args); }))
        : what === 'look' ? long(args.key, withDialogs(function () { return look(args); }))
        : what === 'send' ? send(args)
        : what === 'forget' ? forget(args)
        : what === 'file_bytes' ? fileBytes(args)
        : what === 'export' ? Promise.resolve({ ok: false, error: 'the door has no "export" for Claude' })
        : door(what, args).then(function (a) {
          // Claude's own change to its plate through the slicer tool (clone, cut, a modifier...) is Claude's, not the
          // person's: the plate is noted again as Claude left it.
          if (!a || !a.ok || !claudesPlate || /^(help|status|options|presets|objects|results|picture|boxes|layers)$/.test(what)) return a;
          return door('status').then(function (st) { if (st && st.ok) leftAs = plateOf(st); return a; }, function () { return a; });
        });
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
