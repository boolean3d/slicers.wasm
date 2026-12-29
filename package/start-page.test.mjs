// node --test package/start-page.test.mjs: the slicer's start page. Its loading screen is the plain dark ground with one
// small credit line and the unofficial line (no panel, no picture); it asks for the program's script only once the app
// folder's service worker is in charge of the page (or 4 s have passed), so the first visit's downloads are kept.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const HERE = new URL('.', import.meta.url).pathname;
const read = (f) => fs.readFileSync(HERE + f, 'utf8');
const PAGE_SCRIPTS = JSON.parse(read('package.mjs').match(/PAGE_SCRIPTS = (\[[^\]]*\])/)[1].replace(/'/g, '"'));

// A small DOM: enough for credit.js and install-and-lazy-load.js.
function dom() {
  const make = (tag) => ({ tagName: tag.toUpperCase(), children: [], style: {}, className: '', textContent: '', listeners: {},
    appendChild(c) { this.children.push(c); c.parentNode = this; return c; }, remove() {},
    addEventListener(t, f) { (this.listeners[t] ??= []).push(f); } });
  const html = make('html'), head = make('head'), body = make('body');
  const all = (n = html, out = []) => { out.push(n); n.children.forEach((c) => all(c, out)); return out; };
  html.appendChild(head); html.appendChild(body);
  const document = { documentElement: html, head, body, title: '', createElement: make,
    getElementById: (id) => all().find((n) => n.id === id) || null, querySelectorAll: () => [], querySelector: () => null };
  return { document, all };
}

const APPS = {
  bambu: ['Bambu Studio by Bambu Lab, running in your browser.', 'Unofficial: not made or endorsed by Bambu Lab.'],
  orca: ['OrcaSlicer by SoftFever and the OrcaSlicer contributors, running in your browser.', 'Unofficial: not made or endorsed by the OrcaSlicer team.'],
  prusa: ['PrusaSlicer by Prusa Research, running in your browser.', 'Unofficial: not made or endorsed by Prusa Research.'],
};
for (const [app, [by, unofficial]] of Object.entries(APPS)) test(`${app}: the loading screen is the plain ground with its credit and unofficial lines`, () => {
  const { document, all } = dom();
  const intervals = [];
  const window = { SLICER_PAGE: { app, source: 'SOURCE.txt', backdrop: 'backdrop.webp' }, Module: {}, innerWidth: 1440, innerHeight: 900,
    addEventListener() {}, dispatchEvent() {} };
  Object.assign(window, { window, document, Event: class {}, setInterval: (f) => intervals.push(f), clearInterval() {}, setTimeout() {} });
  vm.runInNewContext(read('credit.js'), window);
  const screen = document.getElementById('credit');
  assert.ok(screen, 'the loading screen is on the page');
  const css = all().filter((n) => n.tagName === 'STYLE').map((n) => n.textContent).join('');
  // the Gallery theme's ground (--gl-page), on the page itself too before the screen is there; no picture behind it
  assert.match(css, /#credit\{[^}]*background:#0f1114[;}]/);
  assert.equal(document.documentElement.style.background, '#0f1114');
  assert.doesNotMatch(css, /url\(/, 'no backdrop picture, even when the page names one');
  assert.doesNotMatch(css, /\.box|box-shadow|border:1px/, 'no boxed panel');
  const words = all(screen).filter((n) => n.tagName === 'P').map((n) => n.textContent);
  assert.deepEqual(words, [by, unofficial], 'one credit line, then the unofficial line, nothing else as lines');
  assert.ok(!all(screen).some((n) => n.tagName === 'H1' || n.tagName === 'IMG'), 'no title block, no logo');
  // the copy's source and licence stay linked (AGPL-3.0 section 6)
  const links = all(screen).filter((n) => n.tagName === 'A').map((n) => [n.textContent, n.href]);
  assert.deepEqual(links, [['Source code of this browser copy', 'SOURCE.txt'], ['Licence', 'LICENSE.txt']]);
  assert.equal(document.title, { bambu: 'Bambu Studio', orca: 'OrcaSlicer', prusa: 'PrusaSlicer' }[app]);
});

test('every program: the wait for the service worker is a page script, before the loader', () => {
  assert.equal(PAGE_SCRIPTS[0], 'slicer-cache-page.js');
  assert.ok(!fs.existsSync(HERE + 'backdrops'), 'no backdrop pictures are packaged any more');
});

// install-and-lazy-load.js on a page with no browser storage (the copy answers null at once): the program's script is put
// on the page only when B3DSlicerCacheReady has answered.
test("the start page asks for the program's script only after the service worker answers", async () => {
  const { document, all } = dom();
  let answer, asked = null;
  const window = { SLICER_FILES: { cache: 'b3d-slicer-files-bambu-9.9', start: [], base: 'files', files: [], fonts: [], startFiles: [] },
    SLICER_PAGE: { app: 'bambu', program: 'bambustudio', version: '9.9' }, Module: { preRun: [] },
    B3DSlicerCacheReady: (url) => { asked = url; return new Promise((r) => { answer = r; }); },
    addEventListener() {} };
  Object.assign(window, { window, document, location: { href: 'https://host/bambu/9.9/' }, navigator: {}, performance,
    URL, Promise, setTimeout, console });
  vm.runInNewContext(read('install-and-lazy-load.js'), window);
  const programScript = () => all().find((n) => n.tagName === 'SCRIPT' && n.src === 'bambustudio.js');
  assert.equal(asked, '../wxwebview-sw.js', 'the app folder\'s worker, the one the program registers');
  for (let i = 0; i < 20; i++) await new Promise((r) => setImmediate(r));
  assert.equal(programScript(), undefined, 'not before the worker answered');
  answer(true);
  for (let i = 0; i < 20; i++) await new Promise((r) => setImmediate(r));
  assert.ok(programScript(), 'then the program starts');
  assert.equal(window.SLICER_LAZY.worker.on, true);
});

// slicer-cache-page.js: in charge already -> at once; registered -> when the worker takes the page; never more than `wait`.
function pageHalf(sw) {
  const ctx = { navigator: { serviceWorker: sw }, setTimeout, clearTimeout, Promise };
  ctx.self = ctx;
  vm.runInNewContext(read('slicer-cache-page.js'), ctx);
  return ctx.B3DSlicerCacheReady;
}
test('B3DSlicerCacheReady: at once when the worker already has the page', async () => {
  assert.equal(await pageHalf({ controller: {} })('../wxwebview-sw.js'), true);
});
test('B3DSlicerCacheReady: registers the worker and answers when it takes the page', async () => {
  let registered = null, change = null;
  const ready = pageHalf({ controller: null, register: (u) => { registered = u; setTimeout(change, 10); return Promise.resolve({}); },
    addEventListener: (t, f) => { if (t === 'controllerchange') change = f; } })('../wxwebview-sw.js');
  assert.equal(await ready, true);
  assert.equal(registered, '../wxwebview-sw.js');
});
test('B3DSlicerCacheReady: a worker that never takes the page, a refused one, or none: the network after at most the wait', async () => {
  const t0 = Date.now();
  assert.equal(await pageHalf({ controller: null, register: () => Promise.resolve({}), addEventListener() {} })('x', { wait: 50 }), false);
  assert.ok(Date.now() - t0 < 1000);
  assert.equal(await pageHalf({ controller: null, register: () => Promise.reject(new Error('no')), addEventListener() {} })('x'), false);
  assert.equal(await pageHalf(undefined)('x'), false);
});
