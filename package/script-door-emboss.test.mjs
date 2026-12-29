// The door's emboss (script_door.cpp, Bambu Studio's SVG and Text tools) is asked exactly as the Boolean3d logo recipe
// asks it (cadterminal server/claude-connector/logoOnFace.js: help must list `emboss`; it sends { object, svg | text,
// font?, from, toward, up, width | fit, depth, volume, side, filament? } and reads { volume, name, size, box }).
// Where the shape lands (size, depth, side, which way up, the wall) is run natively against libslic3r:
// bambu-studio/browser-build/script-door/test/run-cores-test.sh.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const CPP = fs.readFileSync(path.join(ROOT, 'bambu-studio/browser-build/script-door/script_door.cpp'), 'utf8');
const CORES = fs.readFileSync(path.join(ROOT, 'bambu-studio/browser-build/script-door/script_door_cores.hpp'), 'utf8');
const body = (() => { const at = CPP.indexOf('json emboss(const json &args)'); return CPP.slice(at, CPP.indexOf('\n}\n', at)); })();

test('emboss is a row of the door\'s table (help lists it), Bambu Studio only', () => {
  const row = / {8}\{"emboss", "([^"]+)",\s*"([^"]+)"\s*"([^"]+)"/.exec(CPP);
  assert.ok(row, 'the emboss row');
  const before = CPP.slice(0, row.index);
  assert.ok(before.lastIndexOf('#ifndef B3D_ORCA') > before.lastIndexOf('#endif'), 'the emboss row is inside #ifndef B3D_ORCA');
  const inputs = row[2] + row[3];
  for (const k of ['object', 'svg', 'text', 'font', 'from', 'toward', 'up', 'width', 'fit', 'depth', 'side', 'volume', 'filament']) assert.match(inputs, new RegExp(`\\b${k}\\b`), `help says ${k}`);
});

test('emboss reads every input the logo recipe sends, and answers what it reads back', () => {
  assert.match(body, /object_at\(args, object\)/, 'emboss reads object as every action does');
  // its inputs are read and refused by emboss_ask (run natively in test/cores_test.cpp), the rest here
  assert.match(body, /b3d_door::emboss_ask\(args, filament_count\(\)\)/);
  assert.match(body, /b3d_door::check_wall\(ask, wall\)/);
  const ask = CORES.slice(CORES.indexOf('inline EmbossAsk emboss_ask('), CORES.indexOf('inline void check_wall('));
  for (const k of ['svg', 'text', 'from', 'toward', 'up', 'width', 'fit', 'depth', 'side', 'volume', 'filament']) assert.match(ask, new RegExp(`"${k}"`), `emboss reads ${k}`);
  for (const k of ['font', 'name']) assert.match(body, new RegExp(`"${k}"`), `emboss reads ${k}`);
  for (const k of ['volume', 'name', 'size', 'box']) assert.match(body, new RegExp(`\\{"${k}", `), `the answer has ${k}`);
  // the refusals the recipe passes on to the person, in its own words
  assert.match(body, /The middle of that face is not on the part \(a hole or a gap there\)\./);
  assert.match(CORES, /"The wall there is " \+ mm\(wall\) \+ " mm thick: a " \+ mm\(a.depth\) \+ " mm deep logo would go through it\."/);
  // the program's own pieces, not copies: the SVG tool's shape, EmbossJob's mesh, the tools' placement, its undo step
  assert.match(CORES, /init_image\(svg\)/);
  assert.match(CORES, /create_shape_with_ids\(\*svg\.image, params\)/);
  assert.match(CORES, /Emboss::text2vshapes\(/);
  assert.match(CORES, /polygons2model\(outlines, project\)/);
  assert.match(CORES, /Emboss::create_transformation_onto_surface\(/);
  assert.match(CPP, /#include "script_door_cores.hpp"/);
  assert.match(body, /b3d_door::emboss_on\(/);
  assert.match(body, /take_snapshot\(_u8L\("Add Emboss text Volume"\)\)/);
  assert.match(body, /"extruder", new ConfigOptionInt\(filament > 0 \? filament : 1\)/);
});
