#!/usr/bin/env node
// obj2h.cjs — OBJ(+MTL) -> embedded C header (same pattern as spv2h.cjs).
//
// Usage:
//   node obj2h.cjs <in.obj> <out.h> <symbol> [--mtl <file.mtl>]
//                   [--scale <s>] [--lift <y>] [--flip]
//
// Converts the mesh to an indexed triangle soup and emits:
//   pos[] (nVerts*3), nrm[] (nVerts*3), matIds[] (nVerts),
//   idx[] (nTris*3), matNames[] (nMats), matColors[] (nMats*3, Kd)
// plus `static const ModelData <symbol> = {...};` (see engine/mesh.hpp).
//
// Details:
// - v/vt/vn refs; quads/ngons fan-triangulated; vertices deduped by
//   (vIndex, vnIndex) so smooth normals survive.
// - Winding is checked against the OBJ vertex normals: if fewer than 50%
//   of faces have their geometric normal agreeing with vn (dot > 0.7),
//   all triangles are flipped (use --flip to force either way).
// - Positions: p' = p * scale, then p'.y += lift. Normals renormalized.
// - Materials: ids assigned in order of first appearance in the OBJ;
//   Kd colors from the MTL (0.5 gray if missing).

const fs = require('fs');
const path = require('path');

function die(msg) {
  console.error('obj2h: ' + msg);
  process.exit(1);
}

// --- args ---
const args = process.argv.slice(2);
const positional = [];
const opts = { mtl: null, scale: 1, lift: 0, flip: null };
for (let i = 0; i < args.length; i++) {
  const a = args[i];
  if (a === '--mtl') { opts.mtl = args[++i]; continue; }
  if (a === '--scale') { opts.scale = parseFloat(args[++i]); continue; }
  if (a === '--lift') { opts.lift = parseFloat(args[++i]); continue; }
  if (a === '--flip') { opts.flip = true; continue; }
  positional.push(a);
}
if (positional.length < 3) die('need <in.obj> <out.h> <symbol>');
const [objPath, outPath, symbol] = positional;
if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(symbol)) die('bad symbol: ' + symbol);

// --- parse MTL (optional) ---
const mats = new Map(); // name -> {kd:[r,g,b]}
let mtlPath = opts.mtl;
if (!mtlPath) {
  // default: <dir(obj)>/<mtllib line>
  const src = fs.readFileSync(objPath, 'utf8');
  const m = src.match(/^mtllib\s+(.+)$/m);
  if (m) mtlPath = path.join(path.dirname(objPath), m[1].trim());
}
if (mtlPath && fs.existsSync(mtlPath)) {
  const src = fs.readFileSync(mtlPath, 'utf8');
  let cur = null;
  for (const line of src.split(/\r?\n/)) {
    const p = line.trim().split(/\s+/);
    if (!p.length || p[0].startsWith('#')) continue;
    if (p[0] === 'newmtl') { cur = { kd: [0.5, 0.5, 0.5] }; mats.set(p[1], cur); continue; }
    if (p[0] === 'Kd' && cur) { cur.kd = [parseFloat(p[1]), parseFloat(p[2]), parseFloat(p[3])]; }
  }
}

// --- parse OBJ ---
const verts = [];   // raw positions (1-based via index)
const norms = [];
let curMat = null;
const matIds = new Map(); // name -> id
const faces = []; // {mat, corners:[[vIdx, vnIdx]|null x3+]}
let src = fs.readFileSync(objPath, 'utf8');
for (const line of src.split(/\r?\n/)) {
  const p = line.trim().split(/\s+/);
  if (!p.length || p[0].startsWith('#')) continue;
  if (p[0] === 'v') { verts.push([parseFloat(p[1]), parseFloat(p[2]), parseFloat(p[3])]); continue; }
  if (p[0] === 'vn') { norms.push([parseFloat(p[1]), parseFloat(p[2]), parseFloat(p[3])]); continue; }
  if (p[0] === 'usemtl') { curMat = p[1]; continue; }
  if (p[0] === 'f') {
    const corners = p.slice(1).map((tok) => {
      const parts = tok.split('/');
      const v = parseInt(parts[0], 10) - 1;
      const n = parts.length > 2 && parts[2] !== '' ? parseInt(parts[2], 10) - 1 : -1;
      return [v, n];
    });
    faces.push({ mat: curMat, corners });
  }
}
if (!verts.length) die('no vertices in ' + objPath);

// material ids in order of first appearance
const matNames = [];
for (const f of faces) {
  const name = f.mat || '__default__';
  if (!matIds.has(name)) {
    matIds.set(name, matNames.length);
    matNames.push(name);
  }
}

// --- fan-triangulate + dedupe ---
const keyToId = new Map(); // "v/n" -> unique vertex id
const uPos = [], uNrm = [], idx = [];
let flipAll = opts.flip === true;
// winding check first (uses raw geometry)
let agree = 0, total = 0;
for (const f of faces) {
  for (let k = 0; k + 2 < f.corners.length; k++) {
    const [a, b, c] = [f.corners[k], f.corners[k + 1], f.corners[k + 2]];
    const pa = verts[a[0]], pb = verts[b[0]], pc = verts[c[0]];
    const u = [pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]];
    const v = [pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]];
    const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
    const ln = Math.hypot(n[0], n[1], n[2]);
    if (ln < 1e-9) continue;
    const vn = norms[b[1]] ; // normal ref of the middle corner (any works)
    if (!vn || b[1] < 0) continue;
    const dot = (n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2]) / ln;
    total++;
    if (dot > 0.7) agree++;
  }
}
const agreeFrac = total ? agree / total : 1;
console.error(`obj2h: winding-vs-vn agreement ${(100 * agreeFrac).toFixed(1)}% (${agree}/${total})`);
if (opts.flip === null && total > 0 && agreeFrac < 0.5) {
  flipAll = true;
  console.error('obj2h: winding looks inverted — flipping all triangles');
}

// Material attached at face level: first face to use a unique vertex wins.
const vertMat = new Map(); // unique id -> mat id
for (const f of faces) {
  const mid = matIds.get(f.mat || '__default__');
  for (let k = 0; k + 2 < f.corners.length; k++) {
    const tri = flipAll
      ? [f.corners[k], f.corners[k + 2], f.corners[k + 1]]
      : [f.corners[k], f.corners[k + 1], f.corners[k + 2]];
    const ids = [];
    for (const c of tri) {
      const key = c[0] + '/' + c[1];
      let id = keyToId.get(key);
      if (id === undefined) {
        id = uPos.length / 3;
        const p = verts[c[0]];
        uPos.push(p[0] * opts.scale, p[1] * opts.scale + opts.lift, p[2] * opts.scale);
        const n = c[1] >= 0 ? norms[c[1]] : [0, 0, 0];
        const ln = Math.hypot(n[0], n[1], n[2]) || 1;
        uNrm.push(n[0] / ln, n[1] / ln, n[2] / ln);
        keyToId.set(key, id);
      }
      if (!vertMat.has(id)) vertMat.set(id, mid);
      ids.push(id);
    }
    idx.push(ids[0], ids[1], ids[2]);
  }
}
const uMatArr = uPos.length / 3;
const mats2 = new Array(uMatArr).fill(0);
for (const [id, mid] of vertMat) mats2[id] = mid;

// --- emit header ---
const f = (x) => String(x);
const lines = [];
lines.push('// Generated by tools/obj2h.cjs — DO NOT EDIT.');
lines.push(`// Source: ${path.basename(objPath)}${mtlPath ? ' + ' + path.basename(mtlPath) : ''} (CC0 — see assets/README.md)`);
lines.push('#pragma once');
lines.push('');
lines.push('#include "engine/mesh.hpp"');
lines.push('#include <cstdint>');
lines.push('');
lines.push('namespace nk {');
lines.push('');
const emitArr = (name, type, arr, perLine) => {
  lines.push(`static const ${type} ${name}[] = {`);
  for (let i = 0; i < arr.length; i += perLine) {
    const chunk = arr.slice(i, i + perLine).map(f).join(', ');
    lines.push('  ' + chunk + (i + perLine < arr.length ? ',' : ''));
  }
  lines.push('};');
};
emitArr(symbol + '_pos', 'float', uPos, 12);
emitArr(symbol + '_nrm', 'float', uNrm, 12);
emitArr(symbol + '_matIds', 'unsigned char', mats2, 24);
emitArr(symbol + '_idx', 'unsigned int', idx, 16);
lines.push(`static const char* const ${symbol}_matNames[] = {`);
for (const n of matNames) lines.push('  "' + n.replace(/"/g, '\\"') + '",');
lines.push('};');
const matColors = [];
for (const n of matNames) {
  const m = mats.get(n);
  matColors.push(...(m ? m.kd : [0.5, 0.5, 0.5]));
}
emitArr(symbol + '_matColors', 'float', matColors, 6);
lines.push('');
lines.push(`static const ModelData ${symbol} = {`);
lines.push(`  ${uPos.length / 3}, ${idx.length / 3}, ${matNames.length},`);
lines.push(`  ${symbol}_pos, ${symbol}_nrm, ${symbol}_matIds, ${symbol}_idx,`);
lines.push(`  ${symbol}_matNames, ${symbol}_matColors`);
lines.push('};');
lines.push('');
lines.push('} // namespace nk');

fs.writeFileSync(outPath, lines.join('\n') + '\n');
console.error(`obj2h: wrote ${outPath} — ${uPos.length / 3} verts, ${idx.length / 3} tris, ${matNames.length} materials`);