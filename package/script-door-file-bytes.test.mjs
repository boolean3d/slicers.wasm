// The door's file_bytes (script_door.cpp): the plate card in a Boolean3d chat draws the sliced plate's toolpaths from
// the printer file the slicer tab hands over in parts (cadterminal server/claude-connector/plates.js readTabFile asks
// { file, from, size } and reads { from, bytes: base64, length }). This test compiles the door's own base64 and
// read_part, as written in script_door.cpp, and runs them on real bytes: every piece, decoded and put together, must
// be the file, byte for byte, as the card reads it (600 000-byte pieces, the last one shorter).
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const CPP = fs.readFileSync(path.join(ROOT, 'bambu-studio/browser-build/script-door/script_door.cpp'), 'utf8');

/** One function of the door, whole, by its first line. */
function fn(head) {
  const at = CPP.indexOf(head);
  assert.ok(at >= 0, `script_door.cpp has ${head}`);
  let depth = 0, i = CPP.indexOf('{', at);
  for (; i < CPP.length; i++) { if (CPP[i] === '{') depth++; else if (CPP[i] === '}' && --depth === 0) break; }
  return CPP.slice(at, i + 1);
}

const compiler = ['c++', 'g++', 'clang++', 'em++'].find((c) => { try { execFileSync(c, ['--version'], { stdio: 'ignore' }); return true; } catch { return false; } });

test('the file_bytes row is in the door\'s table, asked as the plate card asks', () => {
  assert.match(CPP, /\{"file_bytes", "[^"]+",\s*"file\? [^"]*from\? [^"]*size\? [^"]*"/);
  // the answer the card reads, in the line's own words (claude-line.js fileBytes: { from, bytes, length })
  assert.match(fn('json file_bytes(const json &args)'), /\{"from", from\}, \{"bytes", base64\(part.data\(\), part.size\(\)\)\}, \{"length", length\}/);
  // which file is read: file_to_read, run below
  assert.match(fn('json file_bytes(const json &args)'), /file_to_read\(file, from, boost::filesystem::exists\(PLATE_FILE\), fresh\);\s*if \(fresh\) export_plate\(file\);/);
});

test('the door\'s own base64 and read_part hand over the whole file, piece by piece, byte for byte', () => {
  assert.ok(compiler, 'a C++ compiler (c++, g++, clang++ or em++) is needed to run the door\'s own code');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'door-bytes-'));
  try {
    const src = path.join(dir, 't.cpp');
    fs.writeFileSync(src, `#include <algorithm>
#include <cstdio>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>
const char *const PLATE_FILE = "/tmp/door/plate.gcode.3mf";
${fn('std::string base64(const unsigned char *p, size_t n)')}
${fn('std::string file_to_read(const std::string &asked, long long from, bool plate_file_there, bool &fresh)')}
${fn('std::vector<unsigned char> read_part(const std::string &file, long long from, long long size, long long &length)')}
int main(int argc, char **argv) {
  if (std::string(argv[1]) == "which") {   // which <asked|-> <from> <there 0|1>: the file read and whether it is written fresh first
    bool fresh = false;
    try { const std::string f = file_to_read(argv[2] == std::string("-") ? "" : argv[2], std::stoll(argv[3]), argv[4][0] == '1', fresh); std::printf("%s %d\\n", f.c_str(), int(fresh)); }
    catch (const std::exception &e) { std::printf("refused %s\\n", e.what()); }
    return 0;
  }
  long long length = 0;
  const std::vector<unsigned char> part = read_part(argv[1], std::stoll(argv[2]), std::stoll(argv[3]), length);
  std::printf("%lld %s\\n", length, base64(part.data(), part.size()).c_str());
}
`);
    const bin = path.join(dir, 't');
    execFileSync(compiler, ['-std=c++17', '-O1', src, '-o', bin]);
    // a file of 1 500 001 bytes: three pieces as the card asks (600 000, 600 000, 300 001); and the 0, 1, 2 byte tails base64 pads
    for (const size of [0, 1, 2, 3, 1500001]) {
      const file = path.join(dir, 'plate.gcode.3mf');
      const bytes = crypto.randomBytes(size);
      fs.writeFileSync(file, bytes);
      const pieces = [];
      let length = null;
      for (let from = 0; from === 0 || from < length; from += 600000) {
        const [len, b64 = ''] = execFileSync(bin, [file, String(from), '600000'], { maxBuffer: 1 << 24 }).toString().trim().split(' ');
        length = Number(len);
        assert.equal(b64, Buffer.from(bytes.subarray(from, from + 600000)).toString('base64'), `${size} bytes, from ${from}: the same base64 as the card decodes`);
        pieces.push(Buffer.from(b64, 'base64'));
        if (!size) break;
      }
      assert.equal(length, size);
      assert.ok(Buffer.concat(pieces).equals(bytes), `${size} bytes come back whole`);
    }
    // which file: the plate's own, written fresh when a read starts (or it is not there yet); a kept one; nothing else
    const which = (...a) => execFileSync(bin, ['which', ...a]).toString().trim();
    assert.equal(which('-', '0', '1'), '/tmp/door/plate.gcode.3mf 1', 'a read of the plate from 0: its file written fresh first');
    assert.equal(which('-', '600000', '1'), '/tmp/door/plate.gcode.3mf 0', 'its next pieces: the same file, not written again');
    assert.equal(which('-', '600000', '0'), '/tmp/door/plate.gcode.3mf 1', 'not there yet: written first');
    assert.equal(which('/tmp/door/look-a.gcode.3mf', '0', '0'), '/tmp/door/look-a.gcode.3mf 0', 'a kept plate file, read as it is');
    assert.equal(which('/etc/passwd', '0', '1'), 'refused Only a plate file this tab kept can be read.');
    assert.equal(which('/tmp/door/../x.gcode.3mf', '0', '1'), 'refused Only a plate file this tab kept can be read.');
    assert.equal(which('/x/tmp/door/a.gcode.3mf', '0', '1'), 'refused Only a plate file this tab kept can be read.', 'the whole path, not a part of it');
    assert.equal(which('/tmp/door/a.gcode.3mf.zip', '0', '1'), 'refused Only a plate file this tab kept can be read.');
    // a read that starts past the file's end: nothing, and the file's whole length (never a huge or negative part)
    {
      const file = path.join(dir, 'short.gcode.3mf');
      fs.writeFileSync(file, Buffer.from('abc'));
      assert.equal(execFileSync(bin, [file, '10', '600000']).toString().trim(), '3');
    }
        // a file that is gone: length -1, which file_bytes says in words
    const gone = execFileSync(bin, [path.join(dir, 'none.gcode.3mf'), '0', '10']).toString().trim();
    assert.equal(gone, '-1');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});
