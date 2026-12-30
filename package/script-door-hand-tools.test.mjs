// Bambu Studio's hand tools through the door (script_door.cpp rows paint, layers, cut, transform; their geometry in
// script_door_cores.hpp, run natively by bambu-studio/browser-build/script-door/test/run-cores-test.sh). The Claude
// connector replays a plate's setup with exactly these inputs (cadterminal server/claude-connector/plateRecipe.js:
// paint { kind, rule | at, ... }, cut { z, connectors }, layers { add | remove, layer | z }, transform { lay, rotate,
// scale }); the door must read each of them, and say each in help.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const CPP = fs.readFileSync(path.join(ROOT, 'bambu-studio/browser-build/script-door/script_door.cpp'), 'utf8');
const CORES = fs.readFileSync(path.join(ROOT, 'bambu-studio/browser-build/script-door/script_door_cores.hpp'), 'utf8');
const fn = (head) => { const at = CPP.indexOf(head); assert.ok(at >= 0, head); return CPP.slice(at, CPP.indexOf('\n}\n', at)); };
/** The Bambu Studio row of an action: its help words (what it is for, its inputs). */
const row = (name) => {
  const bambu = CPP.slice(CPP.indexOf('static const std::vector<Action> table'));
  const m = new RegExp(`\\{"${name}", "([^"]+)",\\s*((?:"(?:[^"\\\\]|\\\\.)*"\\s*)+),`).exec(bambu);
  assert.ok(m, `the ${name} row`);
  return m[1] + ' ' + m[2];
};

test('paint: the painting tools\' brush, smart fill and rules, by the inputs the recipe sends', () => {
  assert.match(fn('json paint(const json &args)'), /if \(args.contains\("kind"\)\) return tool_paint\(args\);/);
  const body = fn('json tool_paint(const json &args)');
  assert.match(body, /b3d_door::paint_ask\(args, filament_count\(\), at\)/, 'its inputs read by paint_ask (run natively)');
  const ask = CORES.slice(CORES.indexOf('inline PaintAsk paint_ask('), CORES.indexOf('inline BrushHit brush_hit('));
  for (const k of ['kind', 'as', 'filament', 'rule', 'clear', 'at', 'overhangs_only', 'angle', 'radius', 'fill', 'fill_angle', 'from', 'to']) assert.match(ask, new RegExp(`"${k}"`), `paint reads ${k}`);
  assert.match(body, /b3d_door::paint_object\(\*mo, copy, ask, at \? &hit : nullptr\)/);
  assert.match(body, /Plater::TakeSnapshot/, 'its own undo step');
  // the tools' own TriangleSelector calls
  for (const call of ['seed_fill_select_triangles', 'SinglePointCursor::cursor_factory', 'TriangleSelector::SPHERE', 'select_patch', 'fa.set(ts)']) assert.ok(CORES.includes(call), call);
  const help = row('paint');
  for (const k of ['kind', 'rule', 'at', 'radius', 'fill', 'what', 'where']) assert.match(help, new RegExp(`\\b${k}\\b`), `help says ${k}`);
});

test('layers: the Preview slider\'s own menu (pause, filament change, custom, template, delete), or variable heights', () => {
  assert.match(fn('json layers(const json &args)'), /return layer_marks\(args\);/);
  const body = fn('json layer_marks(const json &args)');
  for (const k of ['add', 'remove', 'filament', 'gcode']) assert.match(body, new RegExp(`"${k}"`), `layers reads ${k}`);
  assert.match(CPP, /\(s\.\*\(&SliderMenu::add_code_as_tick\)\)/, 'IMSlider add_code_as_tick');
  assert.match(CPP, /\(s\.\*\(&SliderMenu::delete_tick\)\)/, 'IMSlider delete_tick');
  assert.match(CPP, /EVT_CUSTOMEVT_TICKSCHANGED/, 'the Preview hears the change as after a menu pick');
  assert.match(body, /is_slice_result_valid\(\)/, 'a mark needs the plate sliced as it is');
  assert.match(fn('int layer_index(const json &args, const std::vector<double> &zs)'), /"layer"[\s\S]*"z"/);
  const help = row('layers');
  for (const k of ['add', 'pause', 'filament', 'remove', 'adaptive', 'heights']) assert.match(help, new RegExp(`\\b${k}\\b`), `help says ${k}`);
});

test('cut: the Cut tool with connectors and its boxes, then the program\'s Perform cut', () => {
  assert.match(fn('json cut(const json &args)'), /return tool_cut\(args\);/);
  const body = fn('json tool_cut(const json &args)');
  for (const k of ['z', 'point', 'normal', 'connectors']) assert.ok(body.includes(`"${k}"`), `cut reads ${k}`);
  assert.match(body, /copy_of\(\*mo, args\)/);
  assert.match(body, /b3d_door::cut_boxes\(args\)/, 'the keep / flip / place boxes (cut_boxes, run natively)');
  const boxes = CORES.slice(CORES.indexOf('inline CutBoxes cut_boxes('));
  for (const k of ['keep', 'keep_upper', 'keep_lower', 'flip_upper', 'flip_lower', 'place_on_cut_upper', 'place_on_cut_lower', 'to_parts']) assert.ok(boxes.includes(`"${k}"`), `cut reads ${k}`);
  assert.match(body, /update_object_cut_id\(mo->cut_id, attributes, dowels\)/);
  assert.match(body, /apply_cut_object_to_model\(size_t\(object\), made\)/);
  assert.match(body, /synchronize_model_after_cut\(/);
  assert.match(body, /confirm_mesh_paint_warning\(\)/, 'the tool\'s own question before cutting through paint');
  assert.match(body, /undo_redo_to\(before_time\)/, 'a failed cut rolled back, as the tool does');
  const help = row('cut');
  for (const k of ['connectors', 'plug', 'dowel', 'keep', 'normal']) assert.match(help, new RegExp(`\\b${k}\\b`), `help says ${k}`);
});

test('transform: Lay on face through the program\'s own do_flatten, its own undo step first', () => {
  const body = fn('json transform(const json &args)');
  assert.match(body, /if \(args.contains\("lay"\)\) \{\s*lay_on_face\(mo, idx, copy_of\(mo, args\), args\["lay"\]\);/);
  assert.match(fn('void lay_on_face('), /b3d_door::lay_normal\(mo.instances\[copy\]->get_matrix\(true\), vec3_whole\(lay, "lay"\)\);\s*view3d\(\)\.do_flatten\(n, "Lay on face"\)/);
  assert.match(row('transform'), /\blay\b/);
});

test('the hand tools are Bambu Studio\'s: OrcaSlicer builds the same file without them', () => {
  for (const name of ['tool_paint', 'layer_marks', 'tool_cut', 'lay_on_face', 'emboss']) {
    const at = CPP.indexOf(`${name}(`);
    const before = CPP.slice(0, at);
    assert.ok(before.lastIndexOf('#ifndef B3D_ORCA') > before.lastIndexOf('#endif'), `${name} is inside #ifndef B3D_ORCA`);
  }
});
