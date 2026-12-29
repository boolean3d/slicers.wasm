// The slicer door as Claude drives it (slicer-api-1216), in a real Chrome against a package's own address:
//   SLICER=<https://host/<app>/<version>/>  [TAG=api]  (the program, bambu or orca, is read from the address)
// Every call goes through B3DDoor.act, the very call the Claude connector's slicer tool reaches (claude-line.js passes
// each action on as it is). The finish line: a part's infill set to gyroid 15%; a cylinder modifier around its hole
// with 6 walls and 100% infill; sliced; grams and seconds read back part by part and region by region. Then the rest
// of what the door gained, each checked: help, options, objects, transform, cut, layers, paint, results by layer.
// Each check prints "WALK <name> PASS|FAIL <facts>"; the last line is "WALKS PASS" or "WALKS FAIL <names>".
import { launch } from '../cad-browser.mjs';
import fs from 'node:fs';
for (const a of process.argv.slice(2)) { const m = /^([A-Z_]+)=(.*)$/.exec(a); if (m) process.env[m[1]] = m[2]; }
const BASE = process.env.SLICER, APP = /\/orca\//.test(BASE || '') ? 'orca' : 'bambu', TAG = process.env.TAG || 'api-' + APP;
if (!BASE) { console.log('SLICER=<address> is needed'); process.exit(2); }
const W = 1440, H = 900;
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const failed = [];
const walk = (name, ok, facts) => { console.log('WALK', name, ok ? 'PASS' : 'FAIL', typeof facts === 'string' ? facts : JSON.stringify(facts ?? '').slice(0, 900)); if (!ok) failed.push(name); return ok; };
let shotN = 0;

// ---- a 40 x 40 x 10 mm plate with an 8 mm hole through its middle, as a binary STL --------------------------------
function plateWithHole(side = 40, height = 10, hole = 8, n = 64) {
  const tris = [];
  const ring = (z) => Array.from({ length: n }, (_, i) => { const a = (2 * Math.PI * i) / n; return [Math.cos(a) * hole / 2, Math.sin(a) * hole / 2, z]; });
  const square = (z) => Array.from({ length: n }, (_, i) => { const a = (2 * Math.PI * i) / n, c = Math.cos(a), s = Math.sin(a), k = (side / 2) / Math.max(Math.abs(c), Math.abs(s)); return [c * k, s * k, z]; });
  const cb = ring(0), ct = ring(height), sb = square(0), st = square(height);
  const quad = (a, b, c, d) => { tris.push([a, b, c], [a, c, d]); };   // a b c d counter-clockwise seen from outside
  for (let i = 0; i < n; i++) {
    const j = (i + 1) % n;
    quad(sb[i], sb[j], st[j], st[i]);          // outer wall, facing out
    quad(cb[j], cb[i], ct[i], ct[j]);          // the hole's wall, facing into the hole
    quad(ct[i], st[i], st[j], ct[j]);          // top, facing up
    quad(cb[j], sb[j], sb[i], cb[i]);          // bottom, facing down
  }
  const buf = Buffer.alloc(84 + tris.length * 50);
  buf.writeUInt32LE(tris.length, 80);
  tris.forEach((t, k) => {
    const o = 84 + k * 50;
    const [a, b, c] = t, u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
    const nn = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]], l = Math.hypot(...nn) || 1;
    [nn[0] / l, nn[1] / l, nn[2] / l, ...a, ...b, ...c].forEach((x, q) => buf.writeFloatLE(x, o + q * 4));
  });
  return buf.toString('base64');
}

// OrcaSlicer opens for a printer as the site opens it (home-folder-sync.js HOSTED): the program starts on that printer
// and skips its setup wizard. Bambu Studio takes the plate's presets by name.
const start = APP === 'orca'
  ? BASE + '?b3d-vendor=BBL&b3d-model=' + encodeURIComponent('Bambu Lab X1 Carbon') + '&b3d-nozzle=0.4&b3d-machine=' + encodeURIComponent('Bambu Lab X1 Carbon 0.4 nozzle') + '&b3d-printer-name=Walk%20X1C'
  : BASE + '?b3d-start=prepare&b3d-model=' + encodeURIComponent('Bambu Lab X1 Carbon') + '&b3d-nozzle=0.4'
  + '&b3d-machine=' + encodeURIComponent('Bambu Lab X1 Carbon 0.4 nozzle') + '&b3d-process=' + encodeURIComponent('0.20mm Standard @BBL X1C')
  + '&b3d-filament=' + encodeURIComponent('Bambu PLA Basic @BBL X1C') + '&b3d-colours=%23FF8000';

const browser = await launch();
const context = await browser.newContext({ viewport: { width: W, height: H } });
const page = await context.newPage();
const errors = [];
page.on('pageerror', (e) => errors.push(e.message.slice(0, 160)));
const shot = (name) => page.screenshot({ path: `${TAG}-${String(++shotN).padStart(2, '0')}-${name}.png` });
const door = (what, args) => page.evaluate(([w, a]) => B3DDoor.act(w, a), [what, args || {}]).catch((e) => ({ ok: false, error: e.message }));
/** A door step; a box in the way that is only a notice is pressed away (as claude-line.js does), once. */
async function step(what, args) {
  let a = await door(what, args);
  if (!a.ok && (a.boxes || /a box is open/.test(a.error || ''))) {
    const b = await door('boxes');
    for (const x of (b.ok ? b.result : [])) if ((x.buttons || []).length === 1) { console.log('notice pressed away:', x.title, (x.says || []).join(' ').slice(0, 120)); await door('press', { button: x.buttons[0] }); await wait(500); }
    a = await door(what, args);
  }
  return a;
}

const t0 = Date.now();
await page.goto(start, { waitUntil: 'domcontentloaded' });
let up = false;
while (Date.now() - t0 < 500000) { await wait(1000); if (await page.evaluate(() => typeof Module !== 'undefined' && !!Module.wxRunning && !!Module.wxRunning() && typeof B3DDoor !== 'undefined').catch(() => false)) { up = true; break; } }
walk('starts', up, { secs: ((Date.now() - t0) / 1000).toFixed(0), errors: errors.slice(0, 3) });
if (!up) { console.log('WALKS FAIL starts'); await browser.close(); process.exit(1); }
await wait(15000);

// OrcaSlicer's first start opens its setup guide (a web page in a frame): its pages are gone through as a person would
// accept them (the printer and filaments the address asked for are already picked).
for (let k = 0; k < 30; k++) {
  const guide = page.frames().find((f) => /\/web\/guide\//.test(f.url()));
  if (!guide) break;
  if (k === 0) await shot('setup-guide');
  const pressed = await guide.evaluate(() => {
    const want = /^(next|finish|confirm|yes|agree|accept|skip|ok)$/i;
    const el = [...document.querySelectorAll('button, a, div, span')].find((e) => e.offsetParent && want.test((e.innerText || '').trim()) && e.children.length === 0)
      || document.querySelector('#AcceptBtn');
    if (!el) return '';
    el.click(); return (el.innerText || el.id || '').trim();
  }).catch(() => '');
  console.log('setup guide:', guide.url().replace(/^.*\/guide\//, ''), pressed ? 'pressed ' + pressed : 'nothing to press');
  await wait(3000);
  if (!pressed) { const b = await door('boxes'); console.log('boxes', JSON.stringify(b.result || b.error).slice(0, 300)); if (b.ok && b.result?.length) { await door('close', {}); await wait(2000); } }
}
await shot('start');

// ---- the door says what it can do, and finds settings -------------------------------------------------------------
const help = await door('help');
const names = help.ok ? help.result?.actions?.map((a) => a.do) ?? [] : [];
walk('help', help.ok && ['options', 'settings', 'add_modifier', 'transform', 'cut', 'layers', 'paint', 'results'].every((n) => names.includes(n)), help.ok ? { program: help.result?.program, actions: names.length, names } : help.error);
const found = await door('options', { query: 'infill pattern' });
walk('options-find', found.ok && !!found.result?.settings?.some((s) => s.key === 'sparse_infill_pattern' && (s.values || []).includes('gyroid') && s.where.includes('object') && s.where.includes('modifier')),
  found.ok ? found.result?.settings?.slice(0, 3) : found.error);
const card = await door('options', { key: 'wall_loops' });
walk('options-card', card.ok && card.result?.kind === 'whole number' && card.result?.where?.includes('modifier') && !!card.result?.about, card.ok ? card.result : card.error);
const all = await door('options');
walk('options-count', all.ok && all.result?.settings > 300, all.ok ? all.result : all.error);

// ---- the finish line ----------------------------------------------------------------------------------------------
await step('new_project');
const add = await door('add_part', { name: 'plate-with-hole.stl', base64: plateWithHole() });
walk('add-part', add.ok && add.result?.objects?.length === 1, add.ok ? add.result?.objects : add.error);
await wait(2000);
const o0 = await door('objects', { object: 0 });
walk('objects', o0.ok && Math.abs(o0.result?.box?.size?.[0] - 40) < 0.1 && Math.abs(o0.result?.box?.size?.[2] - 10) < 0.1, o0.ok ? o0.result : o0.error);
const box = o0.ok && o0.result?.box ? o0.result.box : { min: [0, 0, 0], max: [40, 40, 10] };
const cx = (box.min[0] + box.max[0]) / 2, cy = (box.min[1] + box.max[1]) / 2;

const infill = await step('settings', { object: 0, set: { sparse_infill_pattern: 'gyroid', sparse_infill_density: '15%' }, get: ['sparse_infill_pattern', 'sparse_infill_density', 'wall_loops'] });
walk('part-infill-gyroid-15', infill.ok && infill.result?.own?.sparse_infill_pattern === 'gyroid' && infill.result?.own?.sparse_infill_density === '15%', infill.ok ? infill.result : infill.error);

const mod = await step('add_modifier', { object: 0, shape: 'cylinder', diameter: 16, height: 11, at: [cx, cy, 5], name: 'Around the hole', settings: { wall_loops: 6, sparse_infill_density: '100%' } });
walk('modifier-around-hole', mod.ok && mod.result?.added?.kind === 'modifier' && mod.result?.settings?.length === 2, mod.ok ? mod.result : mod.error);
await wait(2000);
const o1 = await door('objects', { object: 0 });
const m = o1.ok ? o1.result?.parts?.find((p) => p.kind === 'modifier') : null;
walk('modifier-read-back', !!m && m.settings?.wall_loops === '6' && m.settings?.sparse_infill_density === '100%' && Math.abs(m.box.size[0] - 16) < 0.2 && Math.abs((m.box.min[0] + m.box.max[0]) / 2 - cx) < 0.2,
  o1.ok ? { object_settings: o1.result?.settings, modifier: m } : o1.error);
await shot('prepare-with-modifier');

const sl = await step('slice', { by: 'part' });
const res = sl.ok ? sl.result : null;
walk('slice', !!res && res.grams > 0 && res.layers > 0, res ? { time: res.time, grams: res.grams, layers: res.layers, warnings: res.warnings } : sl.error);
const by = res?.by_part;
const part = by?.parts?.[0];
const regions = part?.regions || [];
const main = regions.find((r) => r.region === 'main'), ring = regions.find((r) => /wall_loops 6/.test(r.region) && /sparse_infill_density 100%/.test(r.region));
walk('per-region-read-back', !!main && !!ring && main.grams > 0 && ring.grams > 0 && ring.time_s > 0, by ? { part: part?.object, regions, support: by.support, brim: by.brim_skirt, printer_start_end: by.printer_start_end, unplaced: by.unplaced, roles: by.roles, moves_total: by.moves_total, slowest: by.layers?.slowest } : sl.error);
const sumG = regions.reduce((s, r) => s + r.grams, 0) + (by?.support?.grams || 0) + (by?.brim_skirt?.grams || 0) + (by?.prime_tower?.grams || 0) + (by?.printer_start_end?.grams || 0) + (by?.unplaced?.grams || 0);
walk('regions-add-up', !!res && Math.abs(sumG - res.grams) <= Math.max(0.15, res.grams * 0.03) && (by?.unplaced?.grams || 0) <= res.grams * 0.03,
  { regions_and_rest: +sumG.toFixed(2), slicer_total: res?.grams, moves_total: by?.moves_total, time_slicer: res?.time_s });
await door('tab', { to: 'preview' }); await wait(4000); await shot('preview-sliced');
const pic = await door('picture');
if (pic.ok && pic.result?.png) fs.writeFileSync(`${TAG}-${String(++shotN).padStart(2, '0')}-plate-picture.png`, Buffer.from(pic.result?.png.split(',')[1], 'base64'));
walk('picture', pic.ok && pic.result?.width > 0, pic.ok ? { w: pic.result?.width, h: pic.result?.height } : pic.error);
const perLayer = await door('results', { by: 'layer' });
walk('per-layer-times', perLayer.ok && perLayer.result?.by_part?.layers?.every?.length > 20,
  perLayer.ok ? { layers: perLayer.result?.layers, timed: perLayer.result?.by_part?.layers?.every?.length, first: perLayer.result?.by_part?.layers?.every?.slice(0, 3), slowest: perLayer.result?.by_part?.layers?.slowest } : perLayer.error);
// Without the modifier the ring is part of the main region: the modifier's own settings really made the region.
const cmp = { with: res?.grams };

// ---- the rest the door gained: transform, layers, paint, cut, remove ------------------------------------------------
await door('tab', { to: 'prepare' }); await wait(2000);
const rm = await step('remove_part', { object: 0, modifier: 'Around the hole' });
walk('remove-modifier', rm.ok, rm.ok ? rm.result : rm.error);
const again = await step('slice', { by: 'part' });
cmp.without = again.ok ? again.result?.grams : again.error;
walk('modifier-changes-the-print', again.ok && again.result?.grams < res?.grams && again.result?.by_part?.parts?.[0]?.regions?.length === 1, cmp);
await door('tab', { to: 'prepare' }); await wait(1500);
const tr = await step('transform', { object: 0, rotate: [0, 0, 45], scale: '120%' });
walk('transform', tr.ok && Math.abs(tr.result?.rotation?.[2] - 45) < 0.5 && Math.abs(tr.result?.scale?.[0] - 1.2) < 0.01, tr.ok ? { rotation: tr.result?.rotation, scale: tr.result?.scale, box: tr.result?.box } : tr.error);
const sz = await step('transform', { object: 0, size: [null, null, 6] });
walk('transform-size', sz.ok && Math.abs(sz.result?.box?.size?.[2] - 6) < 0.05, sz.ok ? sz.result?.box : sz.error);
const lay = await step('layers', { object: 0, heights: [{ from: 0, to: 2, layer_height: 0.08 }] });
walk('layer-heights', lay.ok && lay.result?.layer_heights === 'variable' && Math.abs(lay.result?.thinnest - 0.08) < 1e-6, lay.ok ? lay.result : lay.error);
const ad = await step('layers', { object: 0, adaptive: 0.5 });
walk('layer-heights-adaptive', ad.ok && ad.result?.layer_heights === 'variable', ad.ok ? ad.result : ad.error);
const pt = await step('paint', { object: 0, what: 'supports', where: { facing: 'down', within: 10 } });
walk('paint-supports', pt.ok && pt.result?.faces > 0, pt.ok ? pt.result : pt.error);
const ps = await step('paint', { object: 0, what: 'seam', where: { box: { min: [-1000, -1000, 0], max: [1000, 1000, 1000] }, facing: 'side', within: 20 } });
walk('paint-seam', ps.ok && ps.result?.faces > 0, ps.ok ? ps.result : ps.error);
const o2 = await door('objects', { object: 0 });
walk('painted-read-back', o2.ok && o2.result?.parts?.[0]?.painted?.includes('supports') && o2.result?.parts?.[0]?.painted?.includes('seam') && o2.result?.layer_heights === 'variable', o2.ok ? o2.result?.parts?.[0] : o2.error);
const sl2 = await step('slice', {});
walk('slice-after-all', sl2.ok && sl2.result?.grams > 0, sl2.ok ? { time: sl2.result?.time, grams: sl2.result?.grams, layers: sl2.result?.layers } : sl2.error);
await door('tab', { to: 'prepare' }); await wait(1500);
const ct = await step('cut', { object: 0, z: 3 });
walk('cut', ct.ok && ct.result?.objects?.length === 2, ct.ok ? ct.result?.objects : ct.error);
await wait(2000); await shot('after-cut');
const own = await door('settings', { object: 0, set: { sparse_infill_density: null } });
walk('setting-back-to-plate', own.ok, own.ok ? own.result : own.error);
const never = await door('print', {});
walk('no-print-in-door', !never.ok && /has no "print"/.test(never.error || ''), never);

console.log('page errors (for the record):', JSON.stringify(errors.slice(0, 5)));
console.log(failed.length ? 'WALKS FAIL ' + failed.join(' ') : 'WALKS PASS');
await browser.close();
process.exit(failed.length ? 1 : 0);
