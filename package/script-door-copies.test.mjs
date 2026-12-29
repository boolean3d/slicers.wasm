// The slicer door (script-door/script_door.cpp + script-door.js) is ONE file set built into Bambu Studio and
// OrcaSlicer (slicer-api-1216). Its actions are one table in script_door.cpp that "help" reads: nothing else lists them.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const read = (p) => fs.readFileSync(path.join(ROOT, p), 'utf8');
const CPP = read('bambu-studio/browser-build/script-door/script_door.cpp');
const JS = read('bambu-studio/browser-build/script-door/script-door.js');

test('OrcaSlicer builds the very same door as Bambu Studio', () => {
  assert.equal(read('orcaslicer/browser-build/script-door/script_door.cpp'), CPP, 'copy bambu-studio/browser-build/script-door/script_door.cpp to orcaslicer/browser-build/script-door/');
  assert.equal(read('orcaslicer/browser-build/script-door/script-door.js'), JS, 'copy script-door.js the same way');
  assert.equal(read('orcaslicer/browser-build/script-door/script_door_cores.hpp'), read('bambu-studio/browser-build/script-door/script_door_cores.hpp'), 'copy script_door_cores.hpp the same way');
  const cmake = read('orcaslicer/browser-build/CMakeLists.txt');
  assert.match(cmake, /target_sources\(libslic3r_gui PRIVATE "\$\{CMAKE_CURRENT_SOURCE_DIR\}\/script-door\/script_door.cpp"\)/);
  assert.match(cmake, /COMPILE_DEFINITIONS B3D_ORCA/);
  assert.match(cmake, /--pre-js \$\{CMAKE_CURRENT_SOURCE_DIR\}\/script-door\/script-door.js/);
  assert.match(cmake, /EXPORTED_FUNCTIONS=[^"]*_b3d_door_call,_b3d_door_now/);
  assert.match(cmake, /::b3d_door_started\(\); \/\/ b3d/, 'start-up tells the door it is done, as in Bambu Studio');
});

/** The door's table as Bambu Studio builds it: each row's name (OrcaSlicer's own wording of a row, in #else, set aside). */
const table = () => [...CPP.slice(CPP.indexOf('static const std::vector<Action> table')).replace(/\n#else\n[\s\S]*?\n#endif\n/g, '\n').matchAll(/^ {8}\{"([a-z_]+)", "([^"]+)"/gm)].map((m) => ({ name: m[1], about: m[2] }));

test('every action is one row of the door\'s table, said in words, and help reads that table', () => {
  const rows = table();
  const names = rows.map((r) => r.name);
  assert.equal(new Set(names).size, names.length, 'no action twice');
  for (const want of ['help', 'options', 'settings', 'objects', 'add_modifier', 'remove_part', 'transform', 'cut', 'layers', 'paint', 'slice', 'results', 'picture'])
    assert.ok(names.includes(want), `${want} is an action`);
  for (const r of rows) assert.ok(r.about.length > 15, `${r.name} says what it is for`);
  // The dispatch runs the table; no action is answered outside it.
  assert.match(CPP, /for \(const Action &a : actions\(\)\)\s+if \(what == a.name\)/);
  assert.doesNotMatch(CPP, /if \(what == "status"\) return status\(\);/, 'the old hand-wired dispatch is gone');
});

test('the page side keeps no list of actions: how long to wait comes from the door\'s help', () => {
  assert.doesNotMatch(JS, /const LONG = \{/);
  assert.match(JS, /call\('help'\)/);
  assert.match(CPP, /out\["waits"\] = waits;/);
});

test('settings come from the program\'s own definitions, never a list here', () => {
  assert.match(CPP, /print_config_def\.get\(key\)/);
  for (const list of ['Preset::print_options()', 'Preset::filament_options()', 'Preset::printer_options()', 'PrintObjectConfig().keys()', 'PrintRegionConfig().keys()'])
    assert.ok(CPP.includes(list), list);
});

test('the door has no way to print', () => {
  for (const r of table()) assert.doesNotMatch(r.name, /print|send|upload|start/);
});
