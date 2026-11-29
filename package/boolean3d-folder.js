// boolean3d-folder.js: the person's Boolean3d parts as a folder in the slicer's Open box. The package puts this script after
// home-folder-sync.js, which links the tab to the account (the key after the # from the Boolean3d Slicers page).
//
// The browser build's Open box is the browser's own file picker (wxFileDialog, wxwidgets-web/src/wasm/filedlg.cpp: a hidden
// <input type=file>, clicked; the picked files are copied into /home/web_user/Uploads and handed to the program). The
// browser's picker can only show the computer's disk, so when the tab is linked, the click on that input opens this
// box first: "Boolean3d" lists the person's folders and parts (read only), "This computer" opens the browser's picker
// as before. A part picked here is fetched from the account as a 3MF (the slicer-home door's "part": the 3MF the
// part's last save stored, with its picture, as Open in slicer makes it) and given to the input as the picked file,
// so the program opens it exactly as a file from the disk: on the plate, in Recent, kept with the home folder.
// Nothing is uploaded or downloaded by the person, and nothing in the account changes.
//
// A folder is also a project (project-folder.js): opened here, it lists the project's own 3MF files (each at its newest
// version) beside the parts. Either one picked is handed to project-folder.js with the path it lands at (Uploads/<name>),
// so the program's next save of it goes up as a new version (a part's 3MF: as a new project file made from that part).
//
// Projects and parts shared with the person are listed too (the door decides, by the sharing gate), a shared folder
// saying who shared it. A save into a project shared to view is refused by the server, in its words (project-folder.js).
//
// KiCad (its Open Project and Open Demo Project, which take a .kicad_pro): the same box opens a whole KiCad project in
// place, as KiCad on a computer reads it, because a project is a folder (schematic, board, tables beside the .kicad_pro).
// "Boolean3d" lists the person's projects holding a .kicad_pro: picked, project-folder.js puts the project's folder
// under Projects/ and KiCad opens it there, so its saves go up as versions. "Examples" lists KiCad's own demo
// projects (the copies in the home folder, kicad-pre.js). The program's picker writes what is picked under Uploads/ and
// opens it by that name: the name handed back is the path from Uploads/ to the project file (../Projects/..), and the
// bytes are the file's own, so nothing is copied. Shown signed out too (Examples, This computer).
//
// LIBRARY: anybody's published Boolean3d projects, signed in or not (a slicer opened from Boolean3d knows where the
// site's public side is: home-folder-sync.js site()). Searched as the site's Library is (its hub_explore); a project
// picked opens its model as a 3MF from the address the site's own Open in slicer uses (hub-print-file: an uploaded 3MF
// as it is, an STL written as one), under the same download rule. Signed out, the box opens on it.
(function () {
  if (typeof Module === 'undefined' || typeof HTMLInputElement === 'undefined') return;
  var APP = (location.pathname.split('/')[1] || 'slicer').replace(/[^\w-]/g, '');
  var ACCENT = { bambu: '#00ae42', orca: '#009688' }[APP] || '#2f6fde';
  var KICAD = APP === 'kicad';
  var DEMOS = '/home/web_user/Documents/kicad-demos';   // kicad-pre.js copies KiCad's demos here at the first start
  var click = HTMLInputElement.prototype.click;
  var bypass = false;

  function linked() { return !!(Module.b3dHome && Module.b3dHome.linked && Module.b3dHome.linked()); }
  function site() { return !KICAD && Module.b3dHome && Module.b3dHome.site ? Module.b3dHome.site() : null; }
  // The box is only for a picker that takes a 3MF (open project, import), in KiCad a .kicad_pro (open a project): any
  // other (a G-code, a picture, a netlist) goes straight on.
  function takes(input) {
    var a = (input.accept || '').toLowerCase().split(',').map(function (x) { return x.trim(); });
    if (KICAD) return a.indexOf('.kicad_pro') >= 0;
    return !a[0] || a.some(function (x) { return x === '.3mf' || x === '*' || x === '*.*'; });
  }

  HTMLInputElement.prototype.click = function () {
    if (this.type !== 'file' || bypass || (!KICAD && !linked() && !site()) || !takes(this)) return click.apply(this, arguments);
    choose(this);
  };
  var FILE = KICAD ? /\.kicad_pro$/i : /\.3mf$/i;   // a project's files the box lists

  /** KiCad's demo projects in the home folder: [{name, abs, folder}], each .kicad_pro two folders deep at most. */
  function examples() {
    var FS = Module.FS, out = [];
    function walk(dir, depth) {
      var names; try { names = FS.readdir(dir); } catch (e) { return; }
      names.sort().forEach(function (n) {
        if (n === '.' || n === '..') return;
        var at = dir + '/' + n, st; try { st = FS.stat(at); } catch (e) { return; }
        if (FS.isDir(st.mode)) { if (depth < 2) walk(at, depth + 1); }
        else if (/\.kicad_pro$/i.test(n)) out.push({ name: n.replace(/\.kicad_pro$/i, ''), abs: at, folder: dir.slice(DEMOS.length + 1), example: true });
      });
    }
    walk(DEMOS, 0);
    return out;
  }

  function ask(op, body) { return Module.b3dHome.ask(op, body); }
  var UPLOADS = '/home/web_user/Uploads';   // wxWASM_UPLOAD_DIR: where the program's picker puts what was picked
  function projects() { return Module.b3dProjects || null; }
  function el(tag, attrs, kids) {
    var e = document.createElement(tag);
    for (var k in attrs || {}) { if (k === 'style') e.style.cssText = attrs[k]; else if (k.slice(0, 2) === 'on') e.addEventListener(k.slice(2), attrs[k]); else e.setAttribute(k, attrs[k]); }
    (kids || []).forEach(function (c) { if (c != null) e.appendChild(typeof c === 'string' ? document.createTextNode(c) : c); });
    return e;
  }
  var CSS = '.b3dd{position:fixed;inset:0;z-index:2147483000;background:rgba(0,0,0,.35);display:flex;align-items:center;justify-content:center;'
    + 'font:13px/1.35 "Segoe UI",system-ui,-apple-system,sans-serif;color:#262e30}'
    + '.b3dd-box{width:min(900px,92vw);height:min(600px,86vh);background:#fff;border-radius:6px;box-shadow:0 12px 40px rgba(0,0,0,.3);display:flex;flex-direction:column;overflow:hidden}'
    + '.b3dd-head{display:flex;align-items:center;gap:8px;padding:10px 14px;border-bottom:1px solid #e3e5e6;font-size:14px;font-weight:600}'
    + '.b3dd-head span{flex:1}.b3dd-x{border:0;background:none;font-size:20px;line-height:1;cursor:pointer;color:#6b7375;padding:2px 6px}'
    + '.b3dd-body{flex:1;display:flex;min-height:0}'
    + '.b3dd-side{width:190px;border-right:1px solid #e3e5e6;padding:8px 0;overflow:auto;background:#f7f8f8}'
    + '.b3dd-place{display:flex;align-items:center;gap:8px;padding:7px 14px;cursor:pointer;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}'
    + '.b3dd-place:hover{background:#eceeee}.b3dd-place.on{background:#e3f4e9;font-weight:600}'
    + '.b3dd-place.sub{padding-left:30px}.b3dd-sep{height:1px;background:#e3e5e6;margin:8px 0}'
    + '.b3dd-main{flex:1;display:flex;flex-direction:column;min-width:0}'
    + '.b3dd-path{padding:8px 14px;color:#6b7375;border-bottom:1px solid #f0f1f1;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}'
    + '.b3dd-path a{color:inherit;cursor:pointer;text-decoration:none}.b3dd-path a:hover{text-decoration:underline}'
    + '.b3dd-grid{flex:1;overflow:auto;padding:12px;display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px;align-content:start;grid-auto-rows:max-content}'   // rows as tall as their tiles: a tile clips (overflow:hidden), so an auto row in this fixed-height scroller squeezes it once the parts overflow
    + '.b3dd-item{border:1px solid #e3e5e6;border-radius:5px;cursor:pointer;overflow:hidden;background:#fff;user-select:none}'
    + '.b3dd-item:hover{border-color:#b9c0c2}.b3dd-item.on{outline:2px solid var(--b3dd-accent);border-color:transparent}'
    + '.b3dd-pic{height:112px;background:#eef0f0;display:flex;align-items:center;justify-content:center}'
    + '.b3dd-pic img{max-width:100%;max-height:100%;object-fit:contain}'
    + '.b3dd-name{padding:6px 8px 0;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}'
    + '.b3dd-when{padding:0 8px 7px;color:#8a9294;font-size:11px}'
    + '.b3dd-note{grid-column:1/-1;color:#6b7375;padding:30px 4px;text-align:center}'
    + '.b3dd-foot{display:flex;align-items:center;gap:8px;padding:10px 14px;border-top:1px solid #e3e5e6}'
    + '.b3dd-foot span{flex:1;color:#6b7375;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}'
    + '.b3dd-btn{border:1px solid #c9cfd1;background:#fff;border-radius:4px;padding:6px 16px;cursor:pointer;font:inherit}'
    + '.b3dd-btn.go{background:var(--b3dd-accent);border-color:var(--b3dd-accent);color:#fff}.b3dd-btn:disabled{opacity:.5;cursor:default}';
  var FOLDER = '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M1.5 3.5h5l1.5 1.5h6.5v8h-13z" fill="#e8b84a" stroke="#c49a35"/></svg>';
  var DISK = '<svg width="16" height="16" viewBox="0 0 16 16"><rect x="1.5" y="3.5" width="13" height="9" rx="1.5" fill="#dfe3e4" stroke="#8a9294"/><circle cx="12" cy="10" r="1" fill="#3a4244"/></svg>';
  function icon(svg) { var s = el('span', { style: 'display:inline-flex' }); s.innerHTML = svg; return s; }

  var EXAMPLES = 'b3d-examples', LIBRARY = 'b3d-library';
  var GLOBE = '<svg width="16" height="16" viewBox="0 0 16 16"><circle cx="8" cy="8" r="6.5" fill="#e3f0fb" stroke="#4a86c5"/><path d="M1.5 8h13M8 1.5c-2.4 2.4-2.4 10.6 0 13M8 1.5c2.4 2.4 2.4 10.6 0 13" fill="none" stroke="#4a86c5"/></svg>';

  /** The site's public side: a PostgREST call (GET with a query, or an RPC). */
  function rest(s, op, body) {
    return fetch(s.rest + '/' + op, { method: body ? 'POST' : 'GET', cache: 'no-store', body: body ? JSON.stringify(body) : undefined,
      headers: { apikey: s.anon, Authorization: 'Bearer ' + s.anon, 'Content-Type': 'application/json' } })
      .then(function (r) { if (!r.ok) throw new Error('The Library answered ' + r.status + '.'); return r.json(); });
  }
  /** A published project's model as a 3MF: its bytes (the file the site's Open in slicer hands a slicer). */
  function libraryFile(s, p) {
    return rest(s, 'hub_project_files?project_id=eq.' + encodeURIComponent(p.id) + '&role=eq.model&select=id,name,format,print_path,created_at&order=created_at.asc').then(function (files) {
      var f = files.filter(function (x) { return x.format === '3mf'; })[0]
        || files.filter(function (x) { return x.format === 'stl' || x.print_path; })[0];
      if (!f) throw new Error(p.title + ' has no model a slicer can open.');
      return fetch(s.fns + '/hub-print-file', { method: 'POST', cache: 'no-store', body: JSON.stringify({ file: f.id }),
        headers: { apikey: s.anon, Authorization: 'Bearer ' + s.anon, 'Content-Type': 'application/json' } });
    }).then(function (r) { return r.json().then(function (a) {
      if (!a || !a.url) throw new Error(a && a.code === 'NO_ACCESS' ? p.title + ' is not free to download.' : p.title + ' could not be made ready for the slicer.');
      return fetch(a.url, { cache: 'no-store' });
    }); }).then(function (r) { if (!r.ok) throw new Error(p.title + ' could not be fetched.'); return r.arrayBuffer(); });
  }
  function choose(input) {
    if (!document.getElementById('b3dd-css')) document.head.appendChild(el('style', { id: 'b3dd-css' }, [CSS]));
    var folders = {}, parts = [], at = null, picked = null, busy = false, done = false;
    var projectFiles = {};   // folder id -> its project's 3MF files ([] while asked), from project-folder.js
    var TITLE = KICAD ? 'Open project' : 'Open';
    var root = el('div', { class: 'b3dd', style: '--b3dd-accent:' + ACCENT, role: 'dialog', 'aria-label': TITLE });
    var side = el('div', { class: 'b3dd-side' }), path = el('div', { class: 'b3dd-path' }), grid = el('div', { class: 'b3dd-grid' });
    var say = el('span', {}, ['']);
    var open = el('button', { class: 'b3dd-btn go', disabled: '', onclick: function () { if (picked) take(picked); } }, ['Open']);
    root.appendChild(el('div', { class: 'b3dd-box' }, [
      el('div', { class: 'b3dd-head' }, [el('span', {}, [TITLE]), el('button', { class: 'b3dd-x', title: 'Close', onclick: function () { finish(null); } }, ['×'])]),
      el('div', { class: 'b3dd-body' }, [side, el('div', { class: 'b3dd-main' }, [path, grid])]),
      el('div', { class: 'b3dd-foot' }, [say, el('button', { class: 'b3dd-btn', onclick: function () { finish(null); } }, ['Cancel']), open]),
    ]));
    // The program under the box must not see the keys or the mouse meant for it.
    ['keydown', 'keyup', 'keypress', 'wheel', 'mousedown', 'mouseup', 'pointerdown', 'pointerup', 'contextmenu'].forEach(function (t) {
      root.addEventListener(t, function (e) {
        e.stopPropagation();
        if (t === 'keydown' && e.key === 'Escape') finish(null);
        if (t === 'keydown' && e.key === 'Enter' && picked) take(picked);
      });
    });
    root.addEventListener('mousedown', function (e) { if (e.target === root) finish(null); });
    document.body.appendChild(root);
    root.tabIndex = -1; root.focus();

    function finish(file) {
      if (done) return; done = true;
      root.remove();
      if (file && file.abs) {
        // A KiCad project where it is: the picker's list is a name from Uploads/ to the file, and the file's own bytes.
        var rel = '..' + file.abs.slice('/home/web_user'.length), bytes = Module.FS.readFile(file.abs);
        var list = [{ name: rel, size: bytes.length, arrayBuffer: function () { return Promise.resolve(bytes.slice().buffer); } }];
        Object.defineProperty(input, 'files', { configurable: true, value: list });
        console.log('b3d disk: opening ' + file.abs);
        input.dispatchEvent(new Event('change'));
      } else if (file) {
        var dt = new DataTransfer(); dt.items.add(file);
        input.files = dt.files;
        input.dispatchEvent(new Event('change'));
      } else input.dispatchEvent(new Event('cancel'));
    }
    function computer() {
      if (done) return; done = true;
      root.remove();
      bypass = true;
      // A file from the computer is no project file, even under the name of one opened before.
      if (projects()) input.addEventListener('change', function () {
        Array.prototype.forEach.call(input.files || [], function (f) { projects().untrack(UPLOADS + '/' + f.name); });
      }, { once: true });
      try { click.call(input); } finally { bypass = false; }
    }
    function fileName(p) { return (p.name || 'Part').replace(/[\\/:*?"<>|\u0000-\u001f]+/g, '').trim().slice(0, 120) + '.3mf'; }
    function take(p) {
      if (busy) return; busy = true; open.disabled = true;
      say.textContent = 'Opening ' + p.name + '…';
      if (p.example) return finish({ abs: p.abs });
      if (p.library) return libraryFile(site(), p).then(function (b) {
        console.log('b3d disk: Library ' + p.slug + ' ' + b.byteLength + ' bytes');
        finish(new File([b], fileName({ name: p.title }), { type: 'model/3mf', lastModified: Date.now() }));
      }).catch(function (e) {
        busy = false; open.disabled = !picked;
        say.textContent = e.message || 'The project could not be opened.';
      });
      if (KICAD) return projects().open(p.folder).then(function (o) {
        var abs = o.dir + '/' + p.name;
        if (!Module.FS.analyzePath(abs).exists) throw new Error(p.name + ' could not be fetched.');
        finish({ abs: abs });
      }).catch(function (e) {
        busy = false; open.disabled = !picked;
        say.textContent = e.message || 'The project could not be opened.';
      });
      var made = null;   // the part's version this 3MF is of (the door's x-b3d-version)
      (p.projectFile ? projects().file(p.folder, p.id).then(function (got) {
        projects().track(UPLOADS + '/' + got.name, got.entry);
        console.log('b3d disk: ' + got.entry.path + ' version ' + p.number + ' ' + got.bytes.length + ' bytes');
        return new File([got.bytes], got.name, { type: 'model/3mf', lastModified: Date.parse(p.updated) || Date.now() });
      }) : ask('part', { id: p.id }).then(function (r) {
        if ((r.headers.get('content-type') || '').indexOf('json') >= 0) return r.json().then(function (a) { throw new Error(a.error || 'The part could not be opened.'); });
        if (!r.ok) throw new Error('The part could not be opened.');
        made = r.headers.get('x-b3d-version');
        return r.arrayBuffer();
      }).then(function (b) {
        console.log('b3d disk: ' + p.name + ' ' + b.byteLength + ' bytes');
        var f = new File([b], fileName(p), { type: 'model/3mf', lastModified: Date.parse(p.updated) || Date.now() });
        if (!projects()) return f;
        return projects().part(UPLOADS + '/' + f.name, { part: p.id, version: made, project: p.folder,
          projectName: (folders[p.folder] || {}).name }, new Uint8Array(b)).then(function () { return f; });
      })).then(finish, function (e) {
        busy = false; open.disabled = !picked;
        say.textContent = e.message || 'The part could not be opened.';
      });
    }

    function kidsOf(id) { return Object.keys(folders).map(function (k) { return folders[k]; }).filter(function (f) { return f.parent === id; })
      .sort(function (a, b) { return a.name.localeCompare(b.name); }); }
    function trail(id) { var out = []; for (var f = folders[id]; f; f = folders[f.parent]) { out.unshift(f); if (out.length > 20) break; } return out; }
    function drawSide() {
      side.textContent = '';
      if (linked()) side.appendChild(el('div', { class: 'b3dd-place' + (at === null ? ' on' : ''), onclick: function () { go(null); } }, [icon(DISK), 'Boolean3d']));
      if (linked()) kidsOf(null).forEach(function (f) {
        side.appendChild(el('div', { class: 'b3dd-place sub' + (at === f.id || trail(at).some(function (t) { return t.id === f.id; }) ? ' on' : ''),
          title: f.owner ? f.name + ' (shared by ' + f.owner + ')' : f.name,
          onclick: function () { go(f.id); } }, [icon(FOLDER), f.name]));
      });
      if (site()) side.appendChild(el('div', { class: 'b3dd-place' + (at === LIBRARY ? ' on' : ''), 'data-place': 'library',
        title: 'Projects published on Boolean3d', onclick: function () { go(LIBRARY); } }, [icon(GLOBE), 'Library']));
      if (KICAD) side.appendChild(el('div', { class: 'b3dd-place' + (at === EXAMPLES ? ' on' : ''), 'data-place': 'examples',
        onclick: function () { go(EXAMPLES); } }, [icon(FOLDER), 'Examples']));
      side.appendChild(el('div', { class: 'b3dd-sep' }));
      side.appendChild(el('div', { class: 'b3dd-place', onclick: computer }, [icon(DISK), 'This computer…']));
    }
    function pick(card, p) {
      Array.prototype.forEach.call(grid.querySelectorAll('.b3dd-item.on'), function (c) { c.classList.remove('on'); });
      card.classList.add('on'); picked = p; open.disabled = busy; say.textContent = p.library ? p.title : p.projectFile || p.example ? p.name : fileName(p);
    }
    var query = '', asked = 0;
    function library() {
      var s = site(), mine = ++asked;
      var find = el('input', { type: 'search', placeholder: 'Search the Library', value: query, 'aria-label': 'Search the Library',
        style: 'flex:1;min-width:0;border:1px solid #c9cfd1;border-radius:4px;padding:5px 8px;font:inherit' });
      var timer = null;
      find.addEventListener('input', function () { clearTimeout(timer); timer = setTimeout(function () { query = find.value.trim(); library(); }, 300); });
      path.textContent = ''; path.style.display = 'flex'; path.style.gap = '8px'; path.style.alignItems = 'center';
      path.appendChild(el('span', {}, ['Library']));
      path.appendChild(find);
      grid.textContent = '';
      grid.appendChild(el('div', { class: 'b3dd-note' }, ['Looking in the Library…']));
      rest(s, 'rpc/hub_explore', { p_q: query || null, p_sort: query ? 'relevant' : 'trending', p_limit: 48, p_offset: 0 }).then(function (a) {
        if (done || at !== LIBRARY || mine !== asked) return;
        grid.textContent = '';
        var list = (a && a.projects || []).filter(function (p) { return p.isFree !== false && (p.formats || []).some(function (f) { return f === '3mf' || f === 'stl' || f === 'step'; }); });
        list.forEach(function (p) {
          var q = { library: true, id: p.id, slug: p.slug, title: p.title || 'Project', name: p.title || 'Project' };
          var pic = p.cover ? (/^https?:/.test(p.cover) ? p.cover : s.storage + '/object/public/project-pictures/' + p.cover.split('/').map(encodeURIComponent).join('/')) : null;
          var card = el('div', { class: 'b3dd-item', title: p.title, onclick: function () { pick(card, q); }, ondblclick: function () { take(q); } }, [
            el('div', { class: 'b3dd-pic' }, [pic ? el('img', { crossorigin: 'anonymous', alt: '', loading: 'lazy', src: pic }) : null]),
            el('div', { class: 'b3dd-name' }, [p.title || 'Project']), el('div', { class: 'b3dd-when' }, [p.owner ? 'By ' + p.owner : 'Boolean3d'])]);
          grid.appendChild(card);
        });
        if (!list.length) grid.appendChild(el('div', { class: 'b3dd-note' }, [query ? 'Nothing in the Library matches \u201c' + query + '\u201d.' : 'The Library is empty.']));
      }).catch(function (e) {
        if (done || at !== LIBRARY || mine !== asked) return;
        grid.textContent = '';
        grid.appendChild(el('div', { class: 'b3dd-note' }, [e.message || 'The Library could not be reached.']));
      });
      setTimeout(function () { try { find.focus(); find.setSelectionRange(find.value.length, find.value.length); } catch (e) { /* gone */ } }, 0);
    }
    function go(id) {
      at = id; picked = null; open.disabled = true; say.textContent = '';
      drawSide();
      path.textContent = ''; path.style.display = '';
      if (id === LIBRARY) return library();
      if (id === EXAMPLES) {
        path.appendChild(el('a', {}, ['Examples: KiCad\u2019s demo projects']));
        grid.textContent = '';
        var ex = examples();
        ex.forEach(function (p) {
          var card = el('div', { class: 'b3dd-item', title: p.abs, onclick: function () { pick(card, p); }, ondblclick: function () { take(p); } }, [
            el('div', { class: 'b3dd-pic' }, [icon(FOLDER.replace(/16/g, '56'))]),
            el('div', { class: 'b3dd-name' }, [p.name]), el('div', { class: 'b3dd-when' }, [p.folder || 'Example'])]);
          grid.appendChild(card);
        });
        if (!ex.length) grid.appendChild(el('div', { class: 'b3dd-note' }, ['No examples in this copy of KiCad.']));
        return;
      }
      path.appendChild(el('a', { onclick: function () { go(null); } }, ['Boolean3d']));
      trail(id).forEach(function (f) { path.appendChild(document.createTextNode(' › ')); path.appendChild(el('a', { onclick: function () { go(f.id); } }, [f.name])); });
      grid.textContent = '';
      var subs = kidsOf(id), here = parts.filter(function (p) { return (p.folder || null) === id; });
      if (id && projects() && !projectFiles[id]) {
        projectFiles[id] = [];
        Module.b3dHome.ask('project', { project: id }).then(function (r) { return r.json(); }).then(function (a) {
          if (!a || !a.ok) return;
          projectFiles[id] = a.files.filter(function (f) { return f.kind === 'file' && f.version && FILE.test(f.path || ''); })
            .map(function (f) { return { id: f.id, name: f.path, folder: id, updated: f.at, number: f.number, projectFile: true }; });
          if (at === id && !done && projectFiles[id].length) go(id);
        }).catch(function (e) { console.warn('b3d disk: project files: ' + e.message); });
      }
      here = (projectFiles[id] || []).concat(here);
      subs.forEach(function (f) {
        grid.appendChild(el('div', { class: 'b3dd-item', title: f.name, ondblclick: function () { go(f.id); }, onclick: function () { go(f.id); } }, [
          el('div', { class: 'b3dd-pic' }, [(function () { var s = icon(FOLDER.replace(/16/g, '56')); return s; })()]),
          el('div', { class: 'b3dd-name' }, [f.name]), el('div', { class: 'b3dd-when' }, [f.owner ? 'Shared by ' + f.owner : 'Folder'])]));
      });
      here.forEach(function (p) {
        var card = el('div', { class: 'b3dd-item', title: p.name, onclick: function () { pick(card, p); }, ondblclick: function () { take(p); } }, [
          el('div', { class: 'b3dd-pic' }, [p.picture ? el('img', { crossorigin: 'anonymous', alt: '', loading: 'lazy', src: Module.b3dHome.beside(p.picture) }) : null]),
          el('div', { class: 'b3dd-name' }, [p.name]),
          el('div', { class: 'b3dd-when' }, [(p.projectFile ? 'Version ' + p.number + ' · ' : '')
            + (p.updated ? new Date(p.updated).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' }) : '')])]);
        grid.appendChild(card);
      });
      if (!subs.length && !here.length) grid.appendChild(el('div', { class: 'b3dd-note' }, ['Nothing to open in this folder.']));
    }

    drawSide();
    // Signed out, KiCad's box has its examples and the computer only.
    if (KICAD && !linked()) return go(EXAMPLES);
    // Signed out: the Library (anybody's published projects) and the computer.
    if (!linked()) return go(LIBRARY);
    grid.appendChild(el('div', { class: 'b3dd-note' }, [KICAD ? 'Loading your Boolean3d projects…' : 'Loading your Boolean3d parts…']));
    ask('disk', {}).then(function (r) { return r.json(); }).then(function (a) {
      if (done) return;
      if (!a || !a.ok) throw new Error((a && a.error) || 'Your Boolean3d parts could not be listed.');
      a.folders.forEach(function (f) { folders[f.id] = f; });
      // A folder whose parent is not listed (deleted) is shown at the top.
      Object.keys(folders).forEach(function (k) { if (folders[k].parent && !folders[folders[k].parent]) folders[k].parent = null; });
      parts = KICAD ? [] : a.parts;   // CAD parts are no KiCad projects
      // One folder at the top (My files): open in it.
      var tops = kidsOf(null);
      go(tops.length === 1 && !parts.some(function (p) { return !p.folder; }) ? tops[0].id : null);
    }).catch(function (e) {
      if (done) return;
      grid.textContent = '';
      grid.appendChild(el('div', { class: 'b3dd-note' }, [e.message || 'Your Boolean3d parts could not be listed.']));
    });
  }
})();
