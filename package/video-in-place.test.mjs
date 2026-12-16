// node --test package/video-in-place.test.mjs: a YouTube link a program opens (Bambu Studio's tutorial cards, through
// wxLaunchDefaultBrowser -> window.open) plays in a player over the program in this tab, not in a new YouTube tab;
// every other address still goes to the browser's window.open.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const HERE = new URL('.', import.meta.url).pathname;
const SRC = fs.readFileSync(HERE + 'video-in-place.js', 'utf8');
const PAGE_SCRIPTS = JSON.parse(fs.readFileSync(HERE + 'package.mjs', 'utf8').match(/PAGE_SCRIPTS = (\[[^\]]*\])/)[1].replace(/'/g, '"'));

function page({ credentialless = true } = {}) {
  const make = (tag) => ({ tagName: tag.toUpperCase(), children: [], attributes: {}, style: {}, listeners: {}, parentNode: null,
    appendChild(c) { this.children.push(c); c.parentNode = this; return c; },
    removeChild(c) { this.children.splice(this.children.indexOf(c), 1); c.parentNode = null; return c; },
    setAttribute(k, v) { this.attributes[k] = String(v); }, getAttribute(k) { return this.attributes[k] ?? null; },
    addEventListener(t, f) { (this.listeners[t] ??= []).push(f); }, focus() {} });
  const body = make('body'), head = make('head');
  const opened = [], winListeners = {};
  const byId = (id, n = body) => (n.id === id ? n : n.children.map((c) => byId(id, c)).find(Boolean) || (n === body ? (head.children.find((c) => c.id === id) || null) : null));
  const window = {
    open: (...a) => { opened.push(a); return { opener: 'x' }; },
    addEventListener: (t, f) => { (winListeners[t] ??= []).push(f); },
    removeEventListener: (t, f) => { winListeners[t] = (winListeners[t] || []).filter((g) => g !== f); },
    screen: { availWidth: 1920 }, screenX: 0, screenY: 0, outerWidth: 1440, outerHeight: 900,
  };
  function IFrame() {} if (credentialless) IFrame.prototype.credentialless = false;
  const document = { body, head, createElement: make, getElementById: (id) => byId(id) };
  Object.assign(window, { window, document, URL, HTMLIFrameElement: IFrame, screen: window.screen });
  vm.runInNewContext(SRC, window);
  const overlay = () => byId('b3d-video');
  const frame = () => overlay()?.children[0].children.find((c) => c.tagName === 'IFRAME');
  const key = (k) => (winListeners.keydown || []).slice().forEach((f) => f({ key: k, stopPropagation() {}, preventDefault() {} }));
  return { window, opened, overlay, frame, key };
}

test('a page script of every program', () => assert.ok(PAGE_SCRIPTS.includes('video-in-place.js')));

test('the YouTube address forms Bambu Studio and the others send', () => {
  const { videoOf } = page().window.B3D_VIDEO;
  assert.deepEqual({ ...videoOf('https://www.youtube.com/watch?v=8TQCRVS72Us') }, { id: '8TQCRVS72Us', start: 0 });
  assert.deepEqual({ ...videoOf('https://youtu.be/8TQCRVS72Us?t=1m5s') }, { id: '8TQCRVS72Us', start: 65 });
  assert.deepEqual({ ...videoOf('https://www.youtube.com/shorts/abcDEF_123') }, { id: 'abcDEF_123', start: 0 });
  assert.deepEqual({ ...videoOf('https://m.youtube.com/watch?v=8TQCRVS72Us&t=90') }, { id: '8TQCRVS72Us', start: 90 });
  for (const no of ['https://wiki.bambulab.com/en/software', 'https://www.youtube.com/@BambuLab', 'https://www.youtube.com/watch',
    'javascript:alert(1)', 'https://evil.example/watch?v=8TQCRVS72Us', 'not a url', 'https://www.youtube.com/watch?v=a"b<c>d'])
    assert.equal(videoOf(no), null, no);
});

test('play: the video plays over the program in this tab, no new tab', () => {
  const p = page();
  const r = p.window.open('https://www.youtube.com/watch?v=8TQCRVS72Us', '_blank', 'noopener,noreferrer');
  assert.equal(r, null);
  assert.equal(p.opened.length, 0, 'no new tab');
  const f = p.frame();
  assert.ok(f, 'a player over the program');
  assert.equal(f.credentialless, true, 'credentialless: the page is cross-origin isolated and YouTube sends no COEP');
  assert.match(f.src, /^https:\/\/www\.youtube-nocookie\.com\/embed\/8TQCRVS72Us\?autoplay=1/);
  assert.match(f.getAttribute('allow'), /autoplay/);
  assert.equal(p.window.B3D_VIDEO.shown(), '8TQCRVS72Us');
});

test('closing (Esc, the X, outside the player) removes the player, which stops the video', () => {
  const p = page();
  p.window.open('https://www.youtube.com/watch?v=8TQCRVS72Us');
  p.key('a'); assert.ok(p.overlay(), 'another key leaves it');
  p.key('Escape'); assert.equal(p.overlay(), null);
  p.window.open('https://youtu.be/8TQCRVS72Us');
  const x = p.overlay().children[0].children.find((c) => c.tagName === 'BUTTON');
  x.listeners.click[0](); assert.equal(p.overlay(), null);
  p.window.open('https://youtu.be/8TQCRVS72Us');
  const root = p.overlay(); root.listeners.click.forEach((f) => f({ target: root, stopPropagation() {} }));
  assert.equal(p.overlay(), null);
  p.window.open('https://youtu.be/8TQCRVS72Us'); p.window.open('https://youtu.be/abcDEF_123');
  assert.equal(p.window.B3D_VIDEO.shown(), 'abcDEF_123', 'one player at a time');
});

test('the program never gets the player\'s presses or keys', () => {
  const p = page();
  p.window.open('https://www.youtube.com/watch?v=8TQCRVS72Us');
  for (const t of ['pointerdown', 'mousedown', 'wheel', 'keydown', 'touchstart']) assert.ok(p.overlay().listeners[t]?.length, t);
});

test('every other address opens as before', () => {
  const p = page();
  p.window.open('https://wiki.bambulab.com/en/x', '_blank', 'noopener,noreferrer');
  assert.deepEqual(p.opened, [['https://wiki.bambulab.com/en/x', '_blank', 'noopener,noreferrer']]);
  assert.equal(p.overlay(), null);
});

test('a browser without credentialless frames: the player alone in a small window, not YouTube\'s page', () => {
  const p = page({ credentialless: false });
  assert.equal(p.window.open('https://www.youtube.com/watch?v=8TQCRVS72Us'), null);
  assert.equal(p.opened.length, 1);
  assert.match(p.opened[0][0], /youtube-nocookie\.com\/embed\/8TQCRVS72Us\?autoplay=1/);
  assert.match(p.opened[0][2], /popup,width=960,height=540/);
  assert.equal(p.overlay(), null);
});
