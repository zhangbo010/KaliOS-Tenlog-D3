/*! KaliOS Zero-Dependency Offline 3D STL Viewer & FDM Slicer for Tenlog D3 IDEX (ESP32) */
(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  root.KaliSlicer = api;
})(typeof window !== 'undefined' ? window : globalThis, function () {
  'use strict';

  function parseSTL(buf) {
    const dv = new DataView(buf);
    const triCount = buf.byteLength >= 84 ? dv.getUint32(80, true) : 0;
    const isBinary = buf.byteLength >= 84 && (84 + triCount * 50 === buf.byteLength);
    let tris, n;
    if (isBinary) {
      n = triCount;
      tris = new Float32Array(n * 9);
      let off = 84;
      for (let i = 0; i < n; i++) {
        off += 12; // skip stored normal, recompute cleanly
        const b = i * 9;
        for (let k = 0; k < 9; k++) tris[b + k] = dv.getFloat32(off + k * 4, true);
        off += 38; // 36 bytes verts + 2 bytes attr
      }
    } else {
      const txt = new TextDecoder('utf-8').decode(new Uint8Array(buf));
      const re = /vertex\s+([+-]?\d*\.?\d+(?:[eE][+-]?\d+)?)\s+([+-]?\d*\.?\d+(?:[eE][+-]?\d+)?)\s+([+-]?\d*\.?\d+(?:[eE][+-]?\d+)?)/g;
      const arr = [];
      let m;
      while ((m = re.exec(txt)) !== null) {
        arr.push(parseFloat(m[1]), parseFloat(m[2]), parseFloat(m[3]));
      }
      n = Math.floor(arr.length / 9);
      tris = new Float32Array(arr.slice(0, n * 9));
    }
    return buildMesh(tris, n);
  }

  function buildMesh(tris, n) {
    const normals = new Float32Array(n * 3);
    let minX = Infinity, minY = Infinity, minZ = Infinity;
    let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;
    for (let i = 0; i < n; i++) {
      const b = i * 9;
      const x0 = tris[b], y0 = tris[b + 1], z0 = tris[b + 2];
      const x1 = tris[b + 3], y1 = tris[b + 4], z1 = tris[b + 5];
      const x2 = tris[b + 6], y2 = tris[b + 7], z2 = tris[b + 8];
      const ux = x1 - x0, uy = y1 - y0, uz = z1 - z0;
      const vx = x2 - x0, vy = y2 - y0, vz = z2 - z0;
      let nx = uy * vz - uz * vy;
      let ny = uz * vx - ux * vz;
      let nz = ux * vy - uy * vx;
      const nl = Math.hypot(nx, ny, nz) || 1;
      normals[i * 3] = nx / nl;
      normals[i * 3 + 1] = ny / nl;
      normals[i * 3 + 2] = nz / nl;
      if (x0 < minX) minX = x0; if (x1 < minX) minX = x1; if (x2 < minX) minX = x2;
      if (x0 > maxX) maxX = x0; if (x1 > maxX) maxX = x1; if (x2 > maxX) maxX = x2;
      if (y0 < minY) minY = y0; if (y1 < minY) minY = y1; if (y2 < minY) minY = y2;
      if (y0 > maxY) maxY = y0; if (y1 > maxY) maxY = y1; if (y2 > maxY) maxY = y2;
      if (z0 < minZ) minZ = z0; if (z1 < minZ) minZ = z1; if (z2 < minZ) minZ = z2;
      if (z0 > maxZ) maxZ = z0; if (z1 > maxZ) maxZ = z1; if (z2 > maxZ) maxZ = z2;
    }
    return {
      tris, normals, count: n,
      bounds: {
        minX, maxX, minY, maxY, minZ, maxZ,
        sizeX: maxX - minX, sizeY: maxY - minY, sizeZ: maxZ - minZ
      }
    };
  }

  function transformMesh(raw, opts) {
    opts = opts || {};
    const s = (opts.scalePct != null ? opts.scalePct : 100) / 100;
    const rad = (opts.rotZDeg || 0) * Math.PI / 180;
    const cs = Math.cos(rad), sn = Math.sin(rad);
    const bedW = opts.bedW || 300, bedD = opts.bedD || 300;
    const src = raw.tris, n = raw.count;
    const dst = new Float32Array(n * 9);
    let minX = Infinity, minY = Infinity, minZ = Infinity;
    let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;
    for (let i = 0; i < n * 3; i++) {
      const k = i * 3;
      const ox = src[k] * s, oy = src[k + 1] * s, oz = src[k + 2] * s;
      const rx = ox * cs - oy * sn;
      const ry = ox * sn + oy * cs;
      dst[k] = rx; dst[k + 1] = ry; dst[k + 2] = oz;
      if (rx < minX) minX = rx; if (rx > maxX) maxX = rx;
      if (ry < minY) minY = ry; if (ry > maxY) maxY = ry;
      if (oz < minZ) minZ = oz; if (oz > maxZ) maxZ = oz;
    }
    const tx = bedW * 0.5 - (minX + maxX) * 0.5;
    const ty = bedD * 0.5 - (minY + maxY) * 0.5;
    const tz = -minZ;
    for (let i = 0; i < n * 3; i++) {
      const k = i * 3;
      dst[k] += tx; dst[k + 1] += ty; dst[k + 2] += tz;
    }
    return buildMesh(dst, n);
  }

  function packTrisToBinarySTL(list) {
    const buf = new ArrayBuffer(84 + list.length * 50);
    const dv = new DataView(buf);
    dv.setUint32(80, list.length, true);
    let off = 84;
    for (const t of list) {
      off += 12;
      for (let i = 0; i < 9; i++) { dv.setFloat32(off, t[i], true); off += 4; }
      off += 2;
    }
    return buf;
  }

  function makeTestCubeSTL(size) {
    const s = size || 20, h = s / 2;
    const v = [
      [-h, -h, 0], [h, -h, 0], [h, h, 0], [-h, h, 0],
      [-h, -h, s], [h, -h, s], [h, h, s], [-h, h, s]
    ];
    const f = [
      [0, 2, 1], [0, 3, 2], [4, 5, 6], [4, 6, 7],
      [0, 1, 5], [0, 5, 4], [2, 3, 7], [2, 7, 6],
      [0, 4, 7], [0, 7, 3], [1, 2, 6], [1, 6, 5]
    ];
    return packTrisToBinarySTL(f.map(([a, b, c]) => v[a].concat(v[b], v[c])));
  }

  function makeTestHollowBoxSTL(outer, inner, height) {
    const o = (outer || 20) / 2, i = (inner || 10) / 2, H = height || 4;
    const tris = [];
    const quad = (a, b, c, d) => { tris.push(a.concat(b, c), a.concat(c, d)); };
    // Outer walls (outward normals)
    quad([-o,-o,0],[o,-o,0],[o,-o,H],[-o,-o,H]);
    quad([o,-o,0],[o,o,0],[o,o,H],[o,-o,H]);
    quad([o,o,0],[-o,o,0],[-o,o,H],[o,o,H]);
    quad([-o,o,0],[-o,-o,0],[-o,-o,H],[-o,o,H]);
    // Inner hole walls (normals pointing toward center)
    quad([-i,-i,0],[-i,-i,H],[i,-i,H],[i,-i,0]);
    quad([i,-i,0],[i,-i,H],[i,i,H],[i,i,0]);
    quad([i,i,0],[i,i,H],[-i,i,H],[-i,i,0]);
    quad([-i,i,0],[-i,i,H],[-i,-i,H],[-i,-i,0]);
    // Top & bottom rings
    const ring = (z, flip) => {
      const pairs = [
        [[-o,-o,z],[o,-o,z],[i,-i,z],[-i,-i,z]],
        [[o,-o,z],[o,o,z],[i,i,z],[i,-i,z]],
        [[o,o,z],[-o,o,z],[-i,i,z],[i,i,z]],
        [[-o,o,z],[-o,-o,z],[-i,-i,z],[-i,i,z]]
      ];
      for (const [a,b,c,d] of pairs) {
        if (flip) quad(a, d, c, b); else quad(a, b, c, d);
      }
    };
    ring(H, false);
    ring(0, true);
    return packTrisToBinarySTL(tris);
  }

  function earClip2D(pts) {
    const n = pts.length;
    if (n < 3) return [];
    const idx = [];
    for (let i = 0; i < n; i++) idx.push(i);
    const tris = [];
    const cross = (a, b, c) => (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    const inTri = (p, a, b, c) => {
      const c1 = cross(a, b, p), c2 = cross(b, c, p), c3 = cross(c, a, p);
      return c1 >= -1e-9 && c2 >= -1e-9 && c3 >= -1e-9;
    };
    let guard = n * n + 10;
    while (idx.length > 3 && guard-- > 0) {
      let clipped = false;
      const m = idx.length;
      for (let i = 0; i < m; i++) {
        const ia = idx[(i + m - 1) % m], ib = idx[i], ic = idx[(i + 1) % m];
        const a = pts[ia], b = pts[ib], c = pts[ic];
        if (cross(a, b, c) <= 1e-9) continue;
        let hit = false;
        for (let k = 0; k < m; k++) {
          const ik = idx[k];
          if (ik === ia || ik === ib || ik === ic) continue;
          if (inTri(pts[ik], a, b, c)) { hit = true; break; }
        }
        if (!hit) {
          tris.push([ia, ib, ic]);
          idx.splice(i, 1);
          clipped = true;
          break;
        }
      }
      if (!clipped) break;
    }
    if (idx.length === 3) tris.push([idx[0], idx[1], idx[2]]);
    return tris;
  }

  function makeInsoleSTL(length, height) {
    const L = length > 0 ? length : 100;
    const H = height > 0 ? height : 1;
    // Anatomical left-foot insole control polygon (heel y=0, toe y=1, medial arch on -X)
    const ctrl = [
      [0.00, 0.00], [0.095, 0.015], [0.135, 0.08], [0.140, 0.22],
      [0.145, 0.38], [0.175, 0.56], [0.195, 0.72], [0.175, 0.85],
      [0.105, 0.945], [0.015, 0.995], [-0.075, 1.00], [-0.145, 0.945],
      [-0.185, 0.83], [-0.185, 0.68], [-0.145, 0.54], [-0.095, 0.42],
      [-0.110, 0.26], [-0.125, 0.10], [-0.090, 0.02]
    ];
    const m = ctrl.length;
    const sub = 4;
    const raw = [];
    for (let i = 0; i < m; i++) {
      const p0 = ctrl[(i + m - 1) % m];
      const p1 = ctrl[i];
      const p2 = ctrl[(i + 1) % m];
      const p3 = ctrl[(i + 2) % m];
      for (let s = 0; s < sub; s++) {
        const t = s / sub, t2 = t * t, t3 = t2 * t;
        const x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2 + (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3);
        const y = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3);
        raw.push([x, y]);
      }
    }
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (const p of raw) {
      if (p[0] < minX) minX = p[0]; if (p[0] > maxX) maxX = p[0];
      if (p[1] < minY) minY = p[1]; if (p[1] > maxY) maxY = p[1];
    }
    const sc = L / ((maxY - minY) || 1);
    const cx = (minX + maxX) * 0.5, cy = (minY + maxY) * 0.5;
    let pts = raw.map(p => [(p[0] - cx) * sc, (p[1] - cy) * sc]);
    // Ensure CCW winding
    let area2 = 0;
    for (let i = 0; i < pts.length; i++) {
      const a = pts[i], b = pts[(i + 1) % pts.length];
      area2 += a[0] * b[1] - b[0] * a[1];
    }
    if (area2 < 0) pts.reverse();
    const faces = earClip2D(pts);
    const tris = [];
    for (const [a, b, c] of faces) {
      const pa = pts[a], pb = pts[b], pc = pts[c];
      // Bottom cap (-Z)
      tris.push([pa[0], pa[1], 0, pc[0], pc[1], 0, pb[0], pb[1], 0]);
      // Top cap (+Z)
      tris.push([pa[0], pa[1], H, pb[0], pb[1], H, pc[0], pc[1], H]);
    }
    const n = pts.length;
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n;
      const a = pts[i], b = pts[j];
      tris.push([a[0], a[1], 0, b[0], b[1], 0, b[0], b[1], H]);
      tris.push([a[0], a[1], 0, b[0], b[1], H, a[0], a[1], H]);
    }
    return packTrisToBinarySTL(tris);
  }

  function addBoxTris(tris, x0, y0, z0, x1, y1, z1) {
    const q = (a, b, c, d) => { tris.push(a.concat(b, c), a.concat(c, d)); };
    q([x0, y0, z0], [x0, y1, z0], [x1, y1, z0], [x1, y0, z0]); // bottom (-Z)
    q([x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]); // top (+Z)
    q([x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1]); // front (-Y)
    q([x1, y0, z0], [x1, y1, z0], [x1, y1, z1], [x1, y0, z1]); // right (+X)
    q([x1, y1, z0], [x0, y1, z0], [x0, y1, z1], [x1, y1, z1]); // back (+Y)
    q([x0, y1, z0], [x0, y0, z0], [x0, y0, z1], [x0, y1, z1]); // left (-X)
  }

  function makeBedLevelSTL() {
    const tris = [];
    const pts = [[0, 0], [-90, -90], [90, -90], [90, 90], [-90, 90]];
    const h = 14, z = 0.4;
    for (const [cx, cy] of pts) addBoxTris(tris, cx - h, cy - h, 0, cx + h, cy + h, z);
    return packTrisToBinarySTL(tris);
  }

  function makeIdexCalibSTL() {
    const tris = [];
    const q = (a, b, c, d) => { tris.push(a.concat(b, c), a.concat(c, d)); };
    const o = 15, i = 8, z1 = 2, z2 = 4;
    // Bottom cap (-Z)
    q([-o, -o, 0], [-o, o, 0], [o, o, 0], [o, -o, 0]);
    // Outer base walls (z=0..2)
    q([-o, -o, 0], [o, -o, 0], [o, -o, z1], [-o, -o, z1]);
    q([o, -o, 0], [o, o, 0], [o, o, z1], [o, -o, z1]);
    q([o, o, 0], [-o, o, 0], [-o, o, z1], [o, o, z1]);
    q([-o, o, 0], [-o, -o, 0], [-o, -o, z1], [-o, o, z1]);
    // Shoulder ring at z=2 (+Z) connecting outer [-o..o] to inner [-i..i]
    q([-o, -o, z1], [o, -o, z1], [i, -i, z1], [-i, -i, z1]);
    q([o, -o, z1], [o, o, z1], [i, i, z1], [i, -i, z1]);
    q([o, o, z1], [-o, o, z1], [-i, i, z1], [i, i, z1]);
    q([-o, o, z1], [-o, -o, z1], [-i, -i, z1], [-i, i, z1]);
    // Upper boss walls (z=2..4)
    q([-i, -i, z1], [i, -i, z1], [i, -i, z2], [-i, -i, z2]);
    q([i, -i, z1], [i, i, z1], [i, i, z2], [i, -i, z2]);
    q([i, i, z1], [-i, i, z1], [-i, i, z2], [i, i, z2]);
    q([-i, i, z1], [-i, -i, z1], [-i, -i, z2], [-i, i, z2]);
    // Top cap (+Z)
    q([-i, -i, z2], [i, -i, z2], [i, i, z2], [-i, i, z2]);
    return packTrisToBinarySTL(tris);
  }

  function makeRetractTowerSTL() {
    const tris = [];
    const q = (a, b, c, d) => { tris.push(a.concat(b, c), a.concat(c, d)); };
    const xs = [-20, -16, -10, 10, 16, 20];
    const ys = [-6, -3, 3, 6];
    const z1 = 2, z2 = 20;
    const nx = xs.length - 1, ny = ys.length - 1;
    // Bottom cap (z=0, -Z) and top base cap (z=2, +Z, skipping 2 tower footprints)
    for (let ix = 0; ix < nx; ix++) {
      const x0 = xs[ix], x1 = xs[ix + 1];
      for (let iy = 0; iy < ny; iy++) {
        const y0 = ys[iy], y1 = ys[iy + 1];
        q([x0, y0, 0], [x0, y1, 0], [x1, y1, 0], [x1, y0, 0]);
        if (!((ix === 1 || ix === 3) && iy === 1)) {
          q([x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]);
        }
      }
    }
    // 4 outer walls of base matching grid subdivisions (zero T-junctions)
    for (let ix = 0; ix < nx; ix++) {
      q([xs[ix], ys[0], 0], [xs[ix + 1], ys[0], 0], [xs[ix + 1], ys[0], z1], [xs[ix], ys[0], z1]);
      q([xs[ix + 1], ys[ny], 0], [xs[ix], ys[ny], 0], [xs[ix], ys[ny], z1], [xs[ix + 1], ys[ny], z1]);
    }
    for (let iy = 0; iy < ny; iy++) {
      q([xs[nx], ys[iy], 0], [xs[nx], ys[iy + 1], 0], [xs[nx], ys[iy + 1], z1], [xs[nx], ys[iy], z1]);
      q([xs[0], ys[iy + 1], 0], [xs[0], ys[iy], 0], [xs[0], ys[iy], z1], [xs[0], ys[iy + 1], z1]);
    }
    // Two 6x6x18mm towers on cells (1,1) and (3,1)
    for (const ix of [1, 3]) {
      const x0 = xs[ix], x1 = xs[ix + 1], y0 = ys[1], y1 = ys[2];
      q([x0, y0, z1], [x1, y0, z1], [x1, y0, z2], [x0, y0, z2]);
      q([x1, y0, z1], [x1, y1, z1], [x1, y1, z2], [x1, y0, z2]);
      q([x1, y1, z1], [x0, y1, z1], [x0, y1, z2], [x1, y1, z2]);
      q([x0, y1, z1], [x0, y0, z1], [x0, y0, z2], [x0, y1, z2]);
      q([x0, y0, z2], [x1, y0, z2], [x1, y1, z2], [x0, y1, z2]);
    }
    return packTrisToBinarySTL(tris);
  }

  function makeRingSTL(od, id, height, segs) {
    const rO = (od > 0 ? od : 30) * 0.5;
    const rI = (id > 0 ? id : 22) * 0.5;
    const H = height > 0 ? height : 10;
    const N = segs >= 12 ? Math.round(segs) : 48;
    const tris = [];
    const q = (a, b, c, d) => { tris.push(a.concat(b, c), a.concat(c, d)); };
    for (let i = 0; i < N; i++) {
      const a0 = (i / N) * Math.PI * 2, a1 = ((i + 1) / N) * Math.PI * 2;
      const c0 = Math.cos(a0), s0 = Math.sin(a0), c1 = Math.cos(a1), s1 = Math.sin(a1);
      const o0 = [rO * c0, rO * s0], o1 = [rO * c1, rO * s1];
      const i0 = [rI * c0, rI * s0], i1 = [rI * c1, rI * s1];
      q([o0[0], o0[1], 0], [o1[0], o1[1], 0], [o1[0], o1[1], H], [o0[0], o0[1], H]); // outer
      q([i1[0], i1[1], 0], [i0[0], i0[1], 0], [i0[0], i0[1], H], [i1[0], i1[1], H]); // inner
      q([i0[0], i0[1], H], [o0[0], o0[1], H], [o1[0], o1[1], H], [i1[0], i1[1], H]); // top (+Z)
      q([o0[0], o0[1], 0], [i0[0], i0[1], 0], [i1[0], i1[1], 0], [o1[0], o1[1], 0]); // bottom (-Z)
    }
    return packTrisToBinarySTL(tris);
  }

  function makeRoundedPadSTL(w, d, h, r) {
    const W = w > 0 ? w : 60, D = d > 0 ? d : 60, H = h > 0 ? h : 6;
    const R = Math.min(r >= 0 ? r : 8, Math.min(W, D) * 0.45);
    const hw = W * 0.5 - R, hd = D * 0.5 - R;
    const corners = [
      [hw, -hd, -Math.PI * 0.5, 0],
      [hw, hd, 0, Math.PI * 0.5],
      [-hw, hd, Math.PI * 0.5, Math.PI],
      [-hw, -hd, Math.PI, Math.PI * 1.5]
    ];
    const pts = [];
    const steps = 5;
    for (const [cx, cy, a0, a1] of corners) {
      for (let s = 0; s <= steps; s++) {
        const a = a0 + (a1 - a0) * (s / steps);
        pts.push([cx + Math.cos(a) * R, cy + Math.sin(a) * R]);
      }
    }
    const faces = earClip2D(pts);
    const tris = [];
    for (const [a, b, c] of faces) {
      const pa = pts[a], pb = pts[b], pc = pts[c];
      tris.push([pa[0], pa[1], 0, pc[0], pc[1], 0, pb[0], pb[1], 0]);
      tris.push([pa[0], pa[1], H, pb[0], pb[1], H, pc[0], pc[1], H]);
    }
    const n = pts.length;
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n;
      const a = pts[i], b = pts[j];
      tris.push([a[0], a[1], 0, b[0], b[1], 0, b[0], b[1], H]);
      tris.push([a[0], a[1], 0, b[0], b[1], H, a[0], a[1], H]);
    }
    return packTrisToBinarySTL(tris);
  }

  const PRESETS = [
    { id: 'insole_100', name: '鞋垫 100×1mm (透气样片)', file: 'insole_100mm_1mm.stl', topBot: 0, pattern: 'gyroid', nozzle: 'T0', note: '顶底层=0 全透气螺旋体，可切换直线/网格对比', make: () => makeInsoleSTL(100, 1) },
    { id: 'insole_250', name: '鞋垫 250×3mm (标准40码)', file: 'insole_250mm_3mm.stl', topBot: 0, pattern: 'gyroid', nozzle: 'T0', note: '成人 40 码透气鞋垫（15 层螺旋体），如需封皮改顶底层≥1', make: () => makeInsoleSTL(250, 3) },
    { id: 'pillow_pad', name: '螺旋体缓冲垫 60×60×6mm', file: 'gyroid_pad_60mm.stl', topBot: 0, pattern: 'gyroid', nozzle: 'T0', note: 'TPU/PLA 软硬度与螺旋体回弹测试垫片', make: () => makeRoundedPadSTL(60, 60, 6, 8) },
    { id: 'cube_20', name: '20mm XYZ 校准方块', file: 'cube_20mm.stl', topBot: 3, pattern: 'gyroid', nozzle: 'T0', note: '标准 20×20×20mm 尺寸与脉冲校准方块', make: () => makeTestCubeSTL(20) },
    { id: 'bed_level', name: '热床 5 点调平片 (208mm)', file: 'bed_level_5pt.stl', topBot: 2, pattern: 'rectilinear', nozzle: 'T0', note: '0.4mm 两层五点调平，检查首层附着与双 Z 水平', make: () => makeBedLevelSTL() },
    { id: 'idex_align', name: 'IDEX 双头对齐块 (M218)', file: 'idex_align_m218.stl', topBot: 2, pattern: 'grid', nozzle: 'DUAL', rules: '1-10:T0, 11+:T1', note: '前10层(0-2mm)T0、11层起(2-4mm)T1，量上下错位校准 M218', make: () => makeIdexCalibSTL() },
    { id: 'retract_tower', name: '回抽拉丝测试双塔 (20mm)', file: 'retract_tower.stl', topBot: 2, pattern: 'grid', nozzle: 'T0', note: '跨距 20mm 双塔，用于调校固件回抽 M207/M208', make: () => makeRetractTowerSTL() },
    { id: 'ring_30', name: '薄壁圆环 Ø30×10mm (流量/圆度)', file: 'ring_30mm.stl', topBot: 2, pattern: 'gyroid', nozzle: 'T0', note: '外径30/内径22/高10mm，检查皮带圆度与挤出流量', make: () => makeRingSTL(30, 22, 10, 48) }
  ];

  // --- Geometry helpers ---
  function signedArea(loop) {
    let a = 0;
    for (let i = 0, n = loop.length; i < n; i++) {
      const p = loop[i], q = loop[(i + 1) % n];
      a += p[0] * q[1] - q[0] * p[1];
    }
    return a * 0.5;
  }

  function simplifyLoop(loop, tol) {
    if (loop.length < 4) return loop;
    const out = [];
    const n = loop.length;
    for (let i = 0; i < n; i++) {
      const p = loop[(i - 1 + n) % n], c = loop[i], q = loop[(i + 1) % n];
      const dx = q[0] - p[0], dy = q[1] - p[1];
      const dl = Math.hypot(dx, dy);
      if (dl < 1e-6) continue;
      const dist = Math.abs((c[0] - p[0]) * dy - (c[1] - p[1]) * dx) / dl;
      if (dist > tol) out.push(c);
    }
    return out.length >= 3 ? out : loop;
  }

  function keyPt(x, y) {
    return `${Math.round(x * 200)},${Math.round(y * 200)}`;
  }

  function stitchSegments(segs) {
    const map = new Map();
    for (let i = 0; i < segs.length; i++) {
      const k = keyPt(segs[i][0], segs[i][1]);
      let a = map.get(k);
      if (!a) { a = []; map.set(k, a); }
      a.push(i);
    }
    const used = new Uint8Array(segs.length);
    const loops = [];
    for (let i = 0; i < segs.length; i++) {
      if (used[i]) continue;
      used[i] = 1;
      const loop = [[segs[i][0], segs[i][1]]];
      let cx = segs[i][2], cy = segs[i][3];
      const startK = keyPt(segs[i][0], segs[i][1]);
      let closed = false;
      for (let guard = 0; guard < segs.length + 2; guard++) {
        const k = keyPt(cx, cy);
        if (k === startK && loop.length >= 3) { closed = true; break; }
        loop.push([cx, cy]);
        const cands = map.get(k);
        let nextIdx = -1;
        if (cands) {
          for (const ci of cands) {
            if (!used[ci]) { nextIdx = ci; break; }
          }
        }
        if (nextIdx < 0) {
          // Nearest unused start within 0.15 mm for tolerant stitching
          let best = 0.15 * 0.15;
          for (let j = 0; j < segs.length; j++) {
            if (used[j]) continue;
            const d2 = (segs[j][0] - cx) ** 2 + (segs[j][1] - cy) ** 2;
            if (d2 < best) { best = d2; nextIdx = j; }
          }
          if (nextIdx < 0) {
            const d2 = (loop[0][0] - cx) ** 2 + (loop[0][1] - cy) ** 2;
            if (d2 < 0.25 && loop.length >= 3) closed = true;
            break;
          }
        }
        used[nextIdx] = 1;
        cx = segs[nextIdx][2]; cy = segs[nextIdx][3];
      }
      if (closed && loop.length >= 3) {
        const sl = simplifyLoop(loop, 0.02);
        if (sl.length >= 3 && Math.abs(signedArea(sl)) > 0.05) loops.push(sl);
      }
    }
    return loops;
  }

  function offsetLoop(loop, dist) {
    // Positive dist moves inward for CCW outer loops AND outward into solid for CW hole loops.
    const n = loop.length;
    if (n < 3) return null;
    const origArea = signedArea(loop);
    if (Math.abs(origArea) < 0.05) return null;
    const out = [];
    for (let i = 0; i < n; i++) {
      const p = loop[(i - 1 + n) % n], c = loop[i], q = loop[(i + 1) % n];
      const dx1 = c[0] - p[0], dy1 = c[1] - p[1], l1 = Math.hypot(dx1, dy1) || 1;
      const dx2 = q[0] - c[0], dy2 = q[1] - c[1], l2 = Math.hypot(dx2, dy2) || 1;
      const n1x = -dy1 / l1, n1y = dx1 / l1;
      const n2x = -dy2 / l2, n2y = dx2 / l2;
      let bx = n1x + n2x, by = n1y + n2y;
      const bl = Math.hypot(bx, by);
      let ox, oy;
      if (bl < 1e-4) {
        ox = n1x * dist; oy = n1y * dist;
      } else {
        bx /= bl; by /= bl;
        const denom = bx * n1x + by * n1y;
        const scale = Math.abs(denom) < 0.35 ? 2.0 : Math.min(2.0, Math.max(-2.0, 1.0 / denom));
        ox = bx * dist * scale; oy = by * dist * scale;
      }
      out.push([c[0] + ox, c[1] + oy]);
    }
    const newArea = signedArea(out);
    if (Math.abs(newArea) < 0.04) return null;
    // Outer CCW loop must stay positive and shrink when offset inward; CW hole must stay negative and grow in magnitude.
    if (origArea > 0 && (newArea <= 0 || newArea >= origArea * 1.01)) return null;
    if (origArea < 0 && newArea >= 0) return null;
    return out;
  }

  function convexHull(pts) {
    if (pts.length < 3) return pts.slice();
    const s = pts.slice().sort((a, b) => a[0] === b[0] ? a[1] - b[1] : a[0] - b[0]);
    const cross = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    const lo = [], hi = [];
    for (const p of s) {
      while (lo.length >= 2 && cross(lo[lo.length - 2], lo[lo.length - 1], p) <= 0) lo.pop();
      lo.push(p);
    }
    for (let i = s.length - 1; i >= 0; i--) {
      const p = s[i];
      while (hi.length >= 2 && cross(hi[hi.length - 2], hi[hi.length - 1], p) <= 0) hi.pop();
      hi.push(p);
    }
    lo.pop(); hi.pop();
    return lo.concat(hi);
  }

  function scanlineInfill(loops, step, angleRad, inset) {
    if (!loops.length || step <= 0) return [];
    const cs = Math.cos(-angleRad), sn = Math.sin(-angleRad);
    const rcs = Math.cos(angleRad), rsn = Math.sin(angleRad);
    const edges = [];
    let minY = Infinity, maxY = -Infinity;
    for (const lp of loops) {
      const n = lp.length;
      for (let i = 0; i < n; i++) {
        const a = lp[i], b = lp[(i + 1) % n];
        const ax = a[0] * cs - a[1] * sn, ay = a[0] * sn + a[1] * cs;
        const bx = b[0] * cs - b[1] * sn, by = b[0] * sn + b[1] * cs;
        if (ay < minY) minY = ay; if (ay > maxY) maxY = ay;
        if (by < minY) minY = by; if (by > maxY) maxY = by;
        if (Math.abs(by - ay) > 1e-6) edges.push([ax, ay, bx, by]);
      }
    }
    const lines = [];
    const y0 = minY + step * 0.5;
    for (let y = y0; y < maxY; y += step) {
      const xs = [];
      for (let i = 0; i < edges.length; i++) {
        const e = edges[i];
        if ((e[1] <= y && e[3] > y) || (e[3] <= y && e[1] > y)) {
          const t = (y - e[1]) / (e[3] - e[1]);
          xs.push(e[0] + t * (e[2] - e[0]));
        }
      }
      if (xs.length < 2) continue;
      xs.sort((a, b) => a - b);
      for (let k = 0; k + 1 < xs.length; k += 2) {
        const x1 = xs[k] + inset, x2 = xs[k + 1] - inset;
        if (x2 - x1 < 0.3) continue;
        lines.push([
          x1 * rcs - y * rsn, x1 * rsn + y * rcs,
          x2 * rcs - y * rsn, x2 * rsn + y * rcs
        ]);
      }
    }
    // Nearest-endpoint chaining for crisp zig-zag travel reduction
    if (lines.length < 2) return lines;
    const used = new Uint8Array(lines.length);
    const ordered = [];
    let cx = lines[0][0], cy = lines[0][1];
    for (let stepIdx = 0; stepIdx < lines.length; stepIdx++) {
      let best = -1, bestD = Infinity, flip = false;
      for (let i = 0; i < lines.length; i++) {
        if (used[i]) continue;
        const l = lines[i];
        const d1 = (l[0] - cx) ** 2 + (l[1] - cy) ** 2;
        const d2 = (l[2] - cx) ** 2 + (l[3] - cy) ** 2;
        if (d1 < bestD) { bestD = d1; best = i; flip = false; }
        if (d2 < bestD) { bestD = d2; best = i; flip = true; }
      }
      if (best < 0) break;
      used[best] = 1;
      const l = lines[best];
      const seg = flip ? [l[2], l[3], l[0], l[1]] : l;
      ordered.push(seg);
      cx = seg[2]; cy = seg[3];
    }
    return ordered;
  }

  function pointInPolys(x, y, loops) {
    let inside = false;
    for (let li = 0; li < loops.length; li++) {
      const lp = loops[li];
      for (let i = 0, j = lp.length - 1; i < lp.length; j = i++) {
        const xi = lp[i][0], yi = lp[i][1], xj = lp[j][0], yj = lp[j][1];
        if ((yi > y) !== (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
      }
    }
    return inside;
  }

  function clipSegToPolys(x0, y0, x1, y1, loops, minLen) {
    const dx = x1 - x0, dy = y1 - y0;
    const len = Math.hypot(dx, dy);
    if (len < minLen) return [];
    const ts = [0, 1];
    for (let li = 0; li < loops.length; li++) {
      const lp = loops[li];
      const n = lp.length;
      for (let i = 0; i < n; i++) {
        const ax = lp[i][0], ay = lp[i][1];
        const bx = lp[(i + 1) % n][0], by = lp[(i + 1) % n][1];
        const ex = bx - ax, ey = by - ay;
        const denom = dx * ey - dy * ex;
        if (Math.abs(denom) < 1e-9) continue;
        const qx = ax - x0, qy = ay - y0;
        const t = (qx * ey - qy * ex) / denom;
        const u = (qx * dy - qy * dx) / denom;
        if (t > 1e-6 && t < 1 - 1e-6 && u >= -1e-6 && u <= 1 + 1e-6) ts.push(t);
      }
    }
    ts.sort((a, b) => a - b);
    const out = [];
    for (let i = 0; i + 1 < ts.length; i++) {
      const t0 = ts[i], t1 = ts[i + 1];
      if ((t1 - t0) * len < minLen) continue;
      const tm = (t0 + t1) * 0.5;
      if (pointInPolys(x0 + dx * tm, y0 + dy * tm, loops)) {
        out.push([x0 + dx * t0, y0 + dy * t0, x0 + dx * t1, y0 + dy * t1]);
      }
    }
    return out;
  }

  function chainSegments(segs) {
    if (segs.length < 2) return segs;
    const map = new Map();
    const put = (x, y, idx) => {
      const k = `${Math.round(x * 10)},${Math.round(y * 10)}`;
      let a = map.get(k);
      if (!a) { a = []; map.set(k, a); }
      a.push(idx);
    };
    for (let i = 0; i < segs.length; i++) {
      put(segs[i][0], segs[i][1], i);
      put(segs[i][2], segs[i][3], i);
    }
    const used = new Uint8Array(segs.length);
    const out = [];
    let cx = segs[0][0], cy = segs[0][1];
    let done = 0;
    let seed = 0;
    while (done < segs.length) {
      let best = -1, flip = false, bestD = Infinity;
      const gx = Math.round(cx * 10), gy = Math.round(cy * 10);
      for (let ox = -1; ox <= 1; ox++) {
        for (let oy = -1; oy <= 1; oy++) {
          const cands = map.get(`${gx + ox},${gy + oy}`);
          if (!cands) continue;
          for (let ci = 0; ci < cands.length; ci++) {
            const idx = cands[ci];
            if (used[idx]) continue;
            const l = segs[idx];
            const d1 = (l[0] - cx) ** 2 + (l[1] - cy) ** 2;
            const d2 = (l[2] - cx) ** 2 + (l[3] - cy) ** 2;
            if (d1 < bestD) { bestD = d1; best = idx; flip = false; }
            if (d2 < bestD) { bestD = d2; best = idx; flip = true; }
          }
        }
      }
      if (best < 0 || bestD > 0.25) {
        while (seed < segs.length && used[seed]) seed++;
        if (seed >= segs.length) break;
        best = seed; flip = false;
      }
      used[best] = 1; done++;
      const l = segs[best];
      const seg = flip ? [l[2], l[3], l[0], l[1]] : l;
      out.push(seg);
      cx = seg[2]; cy = seg[3];
    }
    return out;
  }

  function gyroidInfill(loops, z, lineW, infillPct) {
    if (!loops.length || infillPct <= 0) return [];
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (let li = 0; li < loops.length; li++) {
      const lp = loops[li];
      for (let i = 0; i < lp.length; i++) {
        const px = lp[i][0], py = lp[i][1];
        if (px < minX) minX = px; if (px > maxX) maxX = px;
        if (py < minY) minY = py; if (py > maxY) maxY = py;
      }
    }
    const w = maxX - minX, h = maxY - minY;
    if (w < 0.4 || h < 0.4) return [];
    // Approximate Gyroid minimal-surface wavelength tuned to infill density
    const lambda = Math.max(lineW * 2.2, (2.5 * lineW) / (infillPct / 100));
    const k = (2 * Math.PI) / lambda;
    const cell = Math.max(0.45, Math.min(lambda / 10, Math.max(w, h) / 140));
    const nx = Math.max(2, Math.ceil(w / cell));
    const ny = Math.max(2, Math.ceil(h / cell));
    const sx = new Float32Array(nx + 1), cx = new Float32Array(nx + 1);
    const sy = new Float32Array(ny + 1), cy = new Float32Array(ny + 1);
    for (let ix = 0; ix <= nx; ix++) { const a = k * (minX + ix * cell); sx[ix] = Math.sin(a); cx[ix] = Math.cos(a); }
    for (let iy = 0; iy <= ny; iy++) { const a = k * (minY + iy * cell); sy[iy] = Math.sin(a); cy[iy] = Math.cos(a); }
    const sz = Math.sin(k * z), cz = Math.cos(k * z);

    const stride = nx + 1;
    const field = new Float32Array(stride * (ny + 1));
    for (let iy = 0; iy <= ny; iy++) {
      const syv = sy[iy], cyv = cy[iy], row = iy * stride;
      const t2 = syv * cz;
      for (let ix = 0; ix <= nx; ix++) {
        field[row + ix] = sx[ix] * cyv + t2 + sz * cx[ix];
      }
    }

    const interp = (x1, y1, v1, x2, y2, v2) => {
      const d = v2 - v1;
      const t = Math.abs(d) < 1e-9 ? 0.5 : Math.max(0, Math.min(1, -v1 / d));
      return [x1 + t * (x2 - x1), y1 + t * (y2 - y1)];
    };

    const raw = [];
    const pushSeg = (p, q) => {
      const clipped = clipSegToPolys(p[0], p[1], q[0], q[1], loops, 0.25);
      for (let i = 0; i < clipped.length; i++) raw.push(clipped[i]);
    };

    for (let iy = 0; iy < ny; iy++) {
      const y0 = minY + iy * cell, y1 = y0 + cell;
      const r0 = iy * stride, r1 = r0 + stride;
      for (let ix = 0; ix < nx; ix++) {
        const v0 = field[r0 + ix], v1 = field[r0 + ix + 1];
        const v2 = field[r1 + ix + 1], v3 = field[r1 + ix];
        const mask = (v0 > 0 ? 1 : 0) | (v1 > 0 ? 2 : 0) | (v2 > 0 ? 4 : 0) | (v3 > 0 ? 8 : 0);
        if (mask === 0 || mask === 15) continue;
        const x0 = minX + ix * cell, x1 = x0 + cell;
        const e0 = () => interp(x0, y0, v0, x1, y0, v1); // bottom
        const e1 = () => interp(x1, y0, v1, x1, y1, v2); // right
        const e2 = () => interp(x1, y1, v2, x0, y1, v3); // top
        const e3 = () => interp(x0, y1, v3, x0, y0, v0); // left
        switch (mask) {
          case 1: case 14: pushSeg(e3(), e0()); break;
          case 2: case 13: pushSeg(e0(), e1()); break;
          case 3: case 12: pushSeg(e3(), e1()); break;
          case 4: case 11: pushSeg(e1(), e2()); break;
          case 6: case 9:  pushSeg(e0(), e2()); break;
          case 7: case 8:  pushSeg(e3(), e2()); break;
          case 5: {
            const fc = Math.sin(k * (x0 + cell * 0.5)) * Math.cos(k * (y0 + cell * 0.5))
                     + Math.sin(k * (y0 + cell * 0.5)) * cz + sz * Math.cos(k * (x0 + cell * 0.5));
            if (fc > 0) { pushSeg(e3(), e2()); pushSeg(e0(), e1()); }
            else { pushSeg(e3(), e0()); pushSeg(e1(), e2()); }
            break;
          }
          case 10: {
            const fc = Math.sin(k * (x0 + cell * 0.5)) * Math.cos(k * (y0 + cell * 0.5))
                     + Math.sin(k * (y0 + cell * 0.5)) * cz + sz * Math.cos(k * (x0 + cell * 0.5));
            if (fc > 0) { pushSeg(e3(), e0()); pushSeg(e1(), e2()); }
            else { pushSeg(e3(), e2()); pushSeg(e0(), e1()); }
            break;
          }
        }
      }
    }
    return chainSegments(raw);
  }

  function intersectTriZ(tris, normals, ti, z) {
    const b = ti * 9;
    const ax = tris[b], ay = tris[b + 1], az = tris[b + 2];
    const bx = tris[b + 3], by = tris[b + 4], bz = tris[b + 5];
    const cx = tris[b + 6], cy = tris[b + 7], cz = tris[b + 8];
    const pts = [];
    const edge = (x1, y1, z1, x2, y2, z2) => {
      if ((z1 < z && z2 > z) || (z2 < z && z1 > z)) {
        const t = (z - z1) / (z2 - z1);
        pts.push([x1 + t * (x2 - x1), y1 + t * (y2 - y1)]);
      }
    };
    edge(ax, ay, az, bx, by, bz);
    edge(bx, by, bz, cx, cy, cz);
    edge(cx, cy, cz, ax, ay, az);
    if (pts.length !== 2) return null;
    let p0 = pts[0], p1 = pts[1];
    const dx = p1[0] - p0[0], dy = p1[1] - p0[1];
    if (dx * dx + dy * dy < 1e-8) return null;
    // Right-hand rule: for CCW outer loop, outward normal of (p0->p1) is (dy, -dx)
    const fnx = normals[ti * 3], fny = normals[ti * 3 + 1];
    if (dy * fnx + (-dx) * fny < 0) { const tmp = p0; p0 = p1; p1 = tmp; }
    return [p0[0], p0[1], p1[0], p1[1]];
  }

  function parseLayerRules(ruleStr, totalLayers, defaultTool) {
    const def = defaultTool === 'T1' ? 'T1' : 'T0';
    const arr = new Array(totalLayers).fill(def);
    if (ruleStr && String(ruleStr).trim()) {
      const tokens = String(ruleStr).split(/[,;\n\r]+/);
      for (const raw of tokens) {
        const tok = raw.trim();
        if (!tok) continue;
        // Accept: "1-50:T0", "21+:T1", "15:T1", "1-50 T0"
        const m = tok.match(/^(\d+)\s*(?:-\s*(\d+)|(\+))?\s*[:=\s]\s*(T[01])$/i);
        if (!m) continue;
        const start = Math.max(1, parseInt(m[1], 10));
        const end = m[2] ? Math.min(totalLayers, parseInt(m[2], 10)) : (m[3] ? totalLayers : start);
        const tool = m[4].toUpperCase();
        for (let l = start; l <= end; l++) {
          if (l >= 1 && l <= totalLayers) arr[l - 1] = tool;
        }
      }
    }
    let t0Layers = 0, t1Layers = 0;
    for (let i = 0; i < totalLayers; i++) {
      if (arr[i] === 'T1') t1Layers++; else t0Layers++;
    }
    return { toolByLayer: arr, usedT0: t0Layers > 0, usedT1: t1Layers > 0, t0Layers, t1Layers };
  }

  function defaultStartGcode(dualUsed) {
    if (dualUsed) {
      return [
        'G21', 'G90', 'M82',
        'M140 S{BED}',
        'M104 T0 S{T0}',
        'M104 T1 S{T1}',
        'G28',
        '{TOOL} S1',
        'M190 S{BED}',
        'M109 T0 S{T0}',
        'M109 T1 S{T1}',
        'M107', 'G92 E0'
      ].join('\n');
    }
    return [
      'G21', 'G90', 'M82',
      'M140 S{BED}',
      'M104 {TOOL} S{T_INIT}',
      'G28',
      '{TOOL} S1',
      'M190 S{BED}',
      'M109 {TOOL} S{T_INIT}',
      'M107', 'G92 E0'
    ].join('\n');
  }

  async function sliceMeshAsync(mesh, cfg, onProgress) {
    cfg = Object.assign({
      nozzle: 'T0', dualMode: false, layerRules: '',
      layerH: 0.2, firstLayerH: 0.2, lineW: 0.4,
      walls: 2, topLayers: 3, bottomLayers: 3, infillPct: 20, infillPattern: 'rectilinear',
      hotendTemp: 200, hotendTemp1: 200, bedTemp: 60,
      printSpeed: 50, travelSpeed: 120, fanPct: 100,
      skirt: true, fwRetract: true, retLen: 1.5, retSpd: 35,
      purgeLen: 12, swapPurgeLen: 8, startGcode: '',
      filamentDia: 1.75, flow: 1.0, bedW: 300, bedD: 300
    }, cfg || {});

    const lh = Math.max(0.05, Number(cfg.layerH) || 0.2);
    const flh = Math.max(0.05, Number(cfg.firstLayerH) || lh);
    const lw = Math.max(0.2, Number(cfg.lineW) || 0.4);
    const walls = Math.max(1, Math.min(8, Math.round(Number(cfg.walls) || 2)));
    const topN = Math.max(0, Math.round(Number(cfg.topLayers) || 0));
    const botN = Math.max(0, Math.round(Number(cfg.bottomLayers) || 0));
    const infPct = Math.max(0, Math.min(100, Number(cfg.infillPct) || 0));
    const dia = Math.max(1.0, Number(cfg.filamentDia) || 1.75);
    const flow = Math.max(0.5, Number(cfg.flow) || 1.0);
    const defTool = cfg.nozzle === 'T1' ? 'T1' : 'T0';
    const maxZ = mesh.bounds.maxZ;
    if (maxZ <= 0.01) throw new Error('模型高度为 0');

    const zs = [];
    let zAcc = flh;
    while (zAcc <= maxZ + 1e-4) {
      zs.push(Math.min(zAcc, maxZ));
      zAcc += lh;
      if (zs.length > 2500) break;
    }
    const numLayers = zs.length;

    const rules = cfg.dualMode
      ? parseLayerRules(cfg.layerRules, numLayers, defTool)
      : { toolByLayer: new Array(numLayers).fill(defTool), usedT0: defTool === 'T0', usedT1: defTool === 'T1', t0Layers: defTool === 'T0' ? numLayers : 0, t1Layers: defTool === 'T1' ? numLayers : 0 };
    const dualUsed = rules.usedT0 && rules.usedT1;
    const initTool = rules.toolByLayer[0] || defTool;

    // Bin triangles by layer index
    const bins = Array.from({ length: numLayers }, () => []);
    const { tris, normals, count } = mesh;
    for (let i = 0; i < count; i++) {
      const b = i * 9;
      const tMin = Math.min(tris[b + 2], tris[b + 5], tris[b + 8]);
      const tMax = Math.max(tris[b + 2], tris[b + 5], tris[b + 8]);
      let l0 = Math.floor((tMin - flh) / lh);
      if (l0 < 0) l0 = 0;
      let l1 = Math.ceil((tMax - flh) / lh) + 1;
      if (l1 >= numLayers) l1 = numLayers - 1;
      for (let li = l0; li <= l1; li++) {
        const zSlice = zs[li] - (li === 0 ? flh * 0.5 : lh * 0.5) + 1e-5;
        if (tMin <= zSlice && tMax >= zSlice) bins[li].push(i);
      }
    }

    const filArea = Math.PI * (dia * 0.5) ** 2;
    const printF = Math.round(Math.max(10, Number(cfg.printSpeed) || 50) * 60);
    const firstF = Math.round(Math.min(Math.max(10, Number(cfg.printSpeed) || 50), 20) * 60);
    const travelF = Math.round(Math.max(30, Number(cfg.travelSpeed) || 120) * 60);
    const retF = Math.round(Math.max(5, Number(cfg.retSpd) || 35) * 60);
    const retLen = Math.max(0.2, Number(cfg.retLen) || 1.5);
    const purgeLen = Math.max(0, Number(cfg.purgeLen) || 0);
    const swapPurgeLen = Math.max(0, Number(cfg.swapPurgeLen) || 0);
    const fanPwm = Math.round(Math.max(0, Math.min(100, Number(cfg.fanPct) || 0)) * 2.55);
    const t0Temp = Math.round(cfg.hotendTemp);
    const t1Temp = Math.round(cfg.hotendTemp1);
    const bedTemp = Math.round(cfg.bedTemp);
    const tInit = initTool === 'T1' ? t1Temp : t0Temp;
    const purgeX = initTool === 'T1' ? 292 : 8;

    const rawStart = (cfg.startGcode && String(cfg.startGcode).trim())
      ? String(cfg.startGcode).trim()
      : defaultStartGcode(dualUsed);
    const hasInlinePurge = /\{PURGE\}/i.test(rawStart);
    const expandedStart = rawStart
      .replace(/\{BED\}/gi, String(bedTemp))
      .replace(/\{T0\}/gi, String(t0Temp))
      .replace(/\{T1\}/gi, String(t1Temp))
      .replace(/\{T_INIT\}/gi, String(tInit))
      .replace(/\{TOOL\}/gi, initTool)
      .replace(/\{PURGE_X\}/gi, String(purgeX))
      .replace(/\{PURGE\}/gi, purgeLen.toFixed(1));

    const g = [
      `; KaliOS Offline Slicer (Tenlog D3 IDEX)`,
      `; Mode: ${dualUsed ? 'DUAL' : initTool} | LayerH: ${lh.toFixed(2)} | LineW: ${lw.toFixed(2)} | Walls: ${walls} | Infill: ${infPct}% | Pattern: ${cfg.infillPattern || 'rectilinear'}`,
      `; Layers: T0=${rules.t0Layers} T1=${rules.t1Layers} | Purge: ${purgeLen.toFixed(1)}mm | SwapPurge: ${swapPurgeLen.toFixed(1)}mm`
    ];
    for (const ln of expandedStart.split(/\r?\n/)) {
      const tr = ln.trim();
      if (tr) g.push(tr);
    }

    const usedE = { T0: 0, T1: 0 };
    let activeTool = initTool;
    let curX = purgeX, curY = 20, curZ = 0.28, E = 0;
    let retracted = false;
    let swapCount = 0;
    let totalSec = 0;
    const previewLayers = [];
    const fmt = (v, d) => Number(v).toFixed(d);

    if (!hasInlinePurge && purgeLen > 0) {
      const yEnd = Math.min(200, 20 + Math.max(40, purgeLen * 10));
      g.push(`;INITIAL_PURGE ${activeTool} ${purgeLen.toFixed(1)}mm`);
      g.push(`G1 Z0.28 F3000`);
      g.push(`G1 X${purgeX} Y20 F3000`);
      g.push(`G1 X${purgeX} Y${fmt(yEnd, 1)} E${purgeLen.toFixed(1)} F1200`);
      g.push('G92 E0');
      usedE[activeTool] += purgeLen;
      curY = yEnd;
    }

    function emitRetract(on) {
      if (on === retracted) return;
      if (cfg.fwRetract) {
        g.push(on ? 'G10' : 'G11');
      } else {
        if (on) g.push(`G1 E${fmt(E - retLen, 4)} F${retF}`);
        else g.push(`G1 E${fmt(E, 4)} F${retF}`);
      }
      retracted = on;
      totalSec += retLen / Math.max(5, retF / 60);
    }

    function emitToolchange(nextTool, layerZ) {
      if (nextTool === activeTool) return;
      emitRetract(true);
      const liftZ = layerZ + 0.4;
      g.push(`G1 Z${fmt(liftZ, 2)} F1200`);
      g.push(`;TOOLCHANGE ${activeTool} -> ${nextTool}`);
      g.push(nextTool);
      g.push('G92 E0');
      activeTool = nextTool;
      E = 0;
      retracted = false;
      swapCount++;
      curZ = liftZ;
      if (swapPurgeLen > 0) {
        const px = activeTool === 'T1' ? 292 : 8;
        const yEnd = Math.min(180, 20 + Math.max(30, swapPurgeLen * 10));
        g.push(`;SWAP_PURGE ${activeTool} ${swapPurgeLen.toFixed(1)}mm`);
        g.push(`G0 X${px} Y20 F${travelF}`);
        g.push(`G1 Z${fmt(Math.max(layerZ, 0.32), 2)} F1200`);
        g.push(`G1 X${px} Y${fmt(yEnd, 1)} E${fmt(swapPurgeLen, 4)} F600`);
        g.push('G92 E0');
        usedE[activeTool] += swapPurgeLen;
        E = 0;
        retracted = false;
        emitRetract(true);
        g.push(`G1 Z${fmt(liftZ, 2)} F1200`);
        curX = px; curY = yEnd; curZ = liftZ;
        totalSec += swapPurgeLen / 10;
      }
    }

    function moveTravel(x, y, z) {
      const dist = Math.hypot(x - curX, y - curY);
      if (dist > 1.5) emitRetract(true);
      if (Math.abs(z - curZ) > 1e-4) {
        g.push(`G0 X${fmt(x, 2)} Y${fmt(y, 2)} Z${fmt(z, 2)} F${travelF}`);
        curZ = z;
      } else if (dist > 1e-3) {
        g.push(`G0 X${fmt(x, 2)} Y${fmt(y, 2)} F${travelF}`);
      }
      totalSec += dist / (travelF / 60);
      curX = x; curY = y;
      if (retracted) emitRetract(false);
    }

    function emitSeg(x0, y0, x1, y1, z, dEPerMm, fFeed, pv, ptype) {
      const jump = Math.hypot(x0 - curX, y0 - curY);
      if (jump > 0.08) moveTravel(x0, y0, z);
      const dist = Math.hypot(x1 - x0, y1 - y0);
      if (dist < 1e-3) return;
      const dE = dist * dEPerMm;
      E += dE;
      usedE[activeTool] += dE;
      g.push(`G1 X${fmt(x1, 2)} Y${fmt(y1, 2)} E${fmt(E, 4)} F${fFeed}`);
      pv.push(x0, y0, z, x1, y1, z, ptype);
      totalSec += dist / (fFeed / 60);
      curX = x1; curY = y1;
    }

    function emitLoop(lp, z, dEPerMm, fFeed, pv, ptype) {
      if (lp.length < 3) return;
      moveTravel(lp[0][0], lp[0][1], z);
      for (let i = 0; i < lp.length; i++) {
        const a = lp[i], b = lp[(i + 1) % lp.length];
        emitSeg(a[0], a[1], b[0], b[1], z, dEPerMm, fFeed, pv, ptype);
      }
    }

    const isBrowser = typeof window !== 'undefined' && typeof setTimeout === 'function';

    for (let li = 0; li < numLayers; li++) {
      const z = zs[li];
      const hCur = li === 0 ? flh : lh;
      const zSlice = z - hCur * 0.5 + 1e-5;
      const area = (lw - Math.min(lw, hCur)) * hCur + Math.PI * (Math.min(lw, hCur) * 0.5) ** 2;
      const dEPerMm = (area / filArea) * flow;
      const fFeed = li === 0 ? firstF : printF;
      const pv = [];

      if (li === 1 && fanPwm > 0) g.push(`M106 S${fanPwm}`);
      g.push(`;LAYER:${li}`);

      if (li > 0 && rules.toolByLayer[li] !== activeTool) {
        emitToolchange(rules.toolByLayer[li], z);
      }

      const rawSegs = [];
      const bList = bins[li];
      for (let k = 0; k < bList.length; k++) {
        const seg = intersectTriZ(tris, normals, bList[k], zSlice);
        if (seg) rawSegs.push(seg);
      }
      const contours = stitchSegments(rawSegs);

      // Compute walls (outer -> inner)
      const wallSets = [];
      let innermost = [];
      for (const lp of contours) {
        let prev = lp;
        for (let wi = 0; wi < walls; wi++) {
          const dist = lw * (0.5 + wi);
          const off = offsetLoop(lp, dist);
          if (!off) break;
          if (!wallSets[wi]) wallSets[wi] = [];
          wallSets[wi].push(off);
          prev = off;
        }
        const innerRef = offsetLoop(lp, lw * (walls + 0.0));
        innermost.push(innerRef || prev);
      }

      // Skirt on layer 0
      if (li === 0 && cfg.skirt && contours.length > 0) {
        const allPts = [];
        for (const lp of contours) for (const p of lp) allPts.push(p);
        const hull = convexHull(allPts);
        if (hull.length >= 3) {
          for (const d of [5.0, 5.0 + lw]) {
            const sk = offsetLoop(hull, -d);
            if (sk) {
              const clamped = sk.map(p => [
                Math.max(2, Math.min(cfg.bedW - 2, p[0])),
                Math.max(2, Math.min(cfg.bedD - 2, p[1]))
              ]);
              emitLoop(clamped, z, dEPerMm, firstF, pv, 3);
            }
          }
        }
      }

      // Emit inner walls first for cleaner outer surface, then outer wall (color-coded by activeTool)
      for (let wi = wallSets.length - 1; wi >= 0; wi--) {
        const set = wallSets[wi];
        if (!set) continue;
        const ptype = activeTool === 'T1' ? (wi === 0 ? 4 : 5) : (wi === 0 ? 0 : 1);
        for (const lp of set) emitLoop(lp, z, dEPerMm, fFeed, pv, ptype);
      }

      // Solid top/bottom or sparse infill (rectilinear / grid / true 3D gyroid)
      const isSolid = li < botN || li >= numLayers - topN;
      if (innermost.length > 0 && (isSolid || infPct > 0)) {
        const angBase = (li % 2 === 0 ? 45 : -45) * Math.PI / 180;
        const inset = lw * 0.2;
        if (isSolid) {
          const infLines = scanlineInfill(innermost, lw, angBase, inset);
          for (const s of infLines) emitSeg(s[0], s[1], s[2], s[3], z, dEPerMm, fFeed, pv, 6);
        } else if (cfg.infillPattern === 'gyroid') {
          const gLines = gyroidInfill(innermost, z, lw, infPct);
          for (const s of gLines) emitSeg(s[0], s[1], s[2], s[3], z, dEPerMm, fFeed, pv, 2);
        } else if (cfg.infillPattern === 'grid' || infPct >= 80) {
          const step = (2 * lw) / (infPct / 100);
          const l1 = scanlineInfill(innermost, step, angBase, inset);
          const l2 = scanlineInfill(innermost, step, angBase + Math.PI * 0.5, inset);
          for (const s of l1) emitSeg(s[0], s[1], s[2], s[3], z, dEPerMm, fFeed, pv, 2);
          for (const s of l2) emitSeg(s[0], s[1], s[2], s[3], z, dEPerMm, fFeed, pv, 2);
        } else {
          const step = lw / (infPct / 100);
          const infLines = scanlineInfill(innermost, step, angBase, inset);
          for (const s of infLines) emitSeg(s[0], s[1], s[2], s[3], z, dEPerMm, fFeed, pv, 2);
        }
      }

      previewLayers.push(new Float32Array(pv));
      if (isBrowser && li % 4 === 0) {
        if (onProgress) onProgress(Math.round(((li + 1) / numLayers) * 100), `切片层 ${li + 1} / ${numLayers}`);
        await new Promise(r => setTimeout(r, 0));
      }
    }

    emitRetract(true);
    g.push(
      'M104 T0 S0', 'M104 T1 S0', 'M140 S0', 'M107',
      'G91', 'G1 Z10 F600', 'G90', 'G28 X Y', 'M84',
      ';END'
    );

    const gcode = g.join('\n') + '\n';
    const totalE = usedE.T0 + usedE.T1;
    const filamentM = totalE / 1000;
    const weightG = (totalE * filArea / 1000) * 1.24; // PLA 1.24 g/cm^3
    return {
      gcode,
      previewLayers,
      stats: {
        layers: numLayers,
        lines: g.length,
        bytes: gcode.length,
        filamentM: Number(filamentM.toFixed(2)),
        t0M: Number((usedE.T0 / 1000).toFixed(2)),
        t1M: Number((usedE.T1 / 1000).toFixed(2)),
        weightG: Number(weightG.toFixed(1)),
        timeMin: Number((totalSec / 60).toFixed(1)),
        t0Layers: rules.t0Layers,
        t1Layers: rules.t1Layers,
        swapCount
      }
    };
  }

  // --- Lightweight Pure WebGL1 3D Viewer (with 2D fallback) ---
  function mat4Persp(fov, aspect, near, far) {
    const f = 1 / Math.tan(fov * 0.5), nf = 1 / (near - far);
    return new Float32Array([f/aspect,0,0,0, 0,f,0,0, 0,0,(far+near)*nf,-1, 0,0,(2*far*near)*nf,0]);
  }
  function mat4Look(ex, ey, ez, tx, ty, tz) {
    let zx = ex - tx, zy = ey - ty, zz = ez - tz;
    let zl = Math.hypot(zx, zy, zz) || 1; zx /= zl; zy /= zl; zz /= zl;
    // up = (0,0,1)
    let xx = -zy, xy = zx, xz = 0;
    let xl = Math.hypot(xx, xy) || 1; xx /= xl; xy /= xl;
    const yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
    return new Float32Array([
      xx,yx,zx,0, xy,yy,zy,0, xz,yz,zz,0,
      -(xx*ex+xy*ey+xz*ez), -(yx*ex+yy*ey+yz*ez), -(zx*ex+zy*ey+zz*ez), 1
    ]);
  }
  function mat4Mul(a, b) {
    const o = new Float32Array(16);
    for (let i = 0; i < 4; i++) for (let j = 0; j < 4; j++)
      o[j * 4 + i] = a[i]*b[j*4] + a[4+i]*b[j*4+1] + a[8+i]*b[j*4+2] + a[12+i]*b[j*4+3];
    return o;
  }

  function createViewer(canvas) {
    const gl = canvas.getContext('webgl', { antialias: true, alpha: false }) || canvas.getContext('experimental-webgl');
    let mode = 'mesh', maxLayer = 0, singleLayer = false, meshData = null, pathLayers = [];
    let yaw = 0.72, pitch = 0.52, dist = 340, panX = 150, panY = 150, panZ = 15;
    let dragging = 0, lx = 0, ly = 0;

    let resizeRaf = 0;
    let redrawFn = () => {};
    const scheduleResize = () => {
      if (resizeRaf) return;
      const run = () => { resizeRaf = 0; redrawFn(); };
      if (typeof requestAnimationFrame === 'function') resizeRaf = requestAnimationFrame(run);
      else run();
    };
    if (typeof window !== 'undefined' && window.addEventListener) {
      window.addEventListener('resize', scheduleResize);
    }
    if (typeof ResizeObserver !== 'undefined') {
      const ro = new ResizeObserver(scheduleResize);
      ro.observe(canvas.parentElement || canvas);
    }

    if (!gl) {
      const ctx = canvas.getContext('2d');
      const draw2d = () => {
        const cw = canvas.clientWidth || 0, ch = canvas.clientHeight || 0;
        if (cw < 2 || ch < 2) return;
        const w = canvas.width = cw, h = canvas.height = ch;
        ctx.fillStyle = '#111317'; ctx.fillRect(0, 0, w, h);
        ctx.fillStyle = '#94A3B8'; ctx.font = '13px monospace';
        ctx.fillText('WebGL 不可用 — 仍可正常切片 (2D 俯视预览)', 14, 24);
        const s = Math.min(w, h) / 340, ox = w * 0.5 - 150 * s, oy = h * 0.5 + 150 * s;
        ctx.strokeStyle = '#2A303B'; ctx.strokeRect(ox, oy - 300 * s, 300 * s, 300 * s);
        if (mode === 'path' && pathLayers.length) {
          const pv = pathLayers[Math.max(0, Math.min(pathLayers.length - 1, maxLayer))];
          const cols = ['#F59E0B', '#4EA1F3', '#34D399', '#94A3B8', '#EC4899', '#22D3EE', '#A78BFA'];
          for (let i = 0; i < pv.length; i += 7) {
            ctx.strokeStyle = cols[pv[i + 6]] || '#fff';
            ctx.beginPath(); ctx.moveTo(ox + pv[i] * s, oy - pv[i + 1] * s); ctx.lineTo(ox + pv[i + 3] * s, oy - pv[i + 4] * s); ctx.stroke();
          }
        }
      };
      redrawFn = draw2d;
      return {
        setMesh(m) { meshData = m; draw2d(); },
        setPaths(p) { pathLayers = p || []; maxLayer = Math.max(0, pathLayers.length - 1); draw2d(); },
        setMode(m) { mode = m; draw2d(); },
        setMaxLayer(n) { maxLayer = n; draw2d(); },
        setSingleLayer(v) { singleLayer = !!v; draw2d(); },
        resetCamera() { draw2d(); },
        render: draw2d
      };
    }

    const vs = `attribute vec3 aP; attribute vec3 aC; attribute vec3 aN;
      uniform mat4 uMVP; uniform float uLit; varying vec3 vC; varying float vL;
      void main(){ gl_Position=uMVP*vec4(aP,1.0); vC=aC;
        if(uLit>0.5){ vec3 l1=normalize(vec3(0.45,-0.55,0.75)); vec3 l2=normalize(vec3(-0.6,0.5,0.35));
          vL=0.38+0.55*max(dot(aN,l1),0.0)+0.22*max(dot(aN,l2),0.0); } else { vL=1.0; } }`;
    const fs = `precision mediump float; varying vec3 vC; varying float vL;
      void main(){ gl_FragColor=vec4(vC*vL,1.0); }`;
    const comp = (t, s) => { const sh = gl.createShader(t); gl.shaderSource(sh, s); gl.compileShader(sh); return sh; };
    const prog = gl.createProgram();
    gl.attachShader(prog, comp(gl.VERTEX_SHADER, vs));
    gl.attachShader(prog, comp(gl.FRAGMENT_SHADER, fs));
    gl.linkProgram(prog);
    gl.useProgram(prog);
    const aP = gl.getAttribLocation(prog, 'aP'), aC = gl.getAttribLocation(prog, 'aC'), aN = gl.getAttribLocation(prog, 'aN');
    const uMVP = gl.getUniformLocation(prog, 'uMVP'), uLit = gl.getUniformLocation(prog, 'uLit');

    // Buildplate 300x300 grid + axes
    const gp = [], gc = [], gn = [];
    const pl = (x1,y1,z1,x2,y2,z2,r,g,b) => { gp.push(x1,y1,z1,x2,y2,z2); gc.push(r,g,b,r,g,b); gn.push(0,0,1,0,0,1); };
    for (let i = 0; i <= 300; i += 10) {
      const maj = (i % 50 === 0);
      const c = maj ? [0.24, 0.29, 0.36] : [0.14, 0.17, 0.21];
      pl(i,0,0,i,300,0,c[0],c[1],c[2]);
      pl(0,i,0,300,i,0,c[0],c[1],c[2]);
    }
    pl(0,0,0.2,40,0,0.2,0.9,0.28,0.28);
    pl(0,0,0.2,0,40,0.2,0.25,0.85,0.45);
    pl(0,0,0.2,0,0,40,0.3,0.62,0.95);

    const gridBuf = { p: gl.createBuffer(), c: gl.createBuffer(), n: gl.createBuffer(), cnt: gp.length / 3 };
    gl.bindBuffer(gl.ARRAY_BUFFER, gridBuf.p); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(gp), gl.STATIC_DRAW);
    gl.bindBuffer(gl.ARRAY_BUFFER, gridBuf.c); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(gc), gl.STATIC_DRAW);
    gl.bindBuffer(gl.ARRAY_BUFFER, gridBuf.n); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(gn), gl.STATIC_DRAW);

    const meshBuf = { p: gl.createBuffer(), c: gl.createBuffer(), n: gl.createBuffer(), cnt: 0 };
    const pathBuf = { p: gl.createBuffer(), c: gl.createBuffer(), n: gl.createBuffer(), cnt: 0 };

    function uploadBuf(buf, pos, col, nrm, cnt) {
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.p); gl.bufferData(gl.ARRAY_BUFFER, pos, gl.STATIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.c); gl.bufferData(gl.ARRAY_BUFFER, col, gl.STATIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.n); gl.bufferData(gl.ARRAY_BUFFER, nrm, gl.STATIC_DRAW);
      buf.cnt = cnt;
    }

    function rebuildPathBuf() {
      if (!pathLayers.length) { pathBuf.cnt = 0; return; }
      const lim = Math.min(pathLayers.length - 1, Math.max(0, maxLayer));
      const start = singleLayer ? lim : 0;
      let segs = 0;
      for (let i = start; i <= lim; i++) segs += pathLayers[i].length / 7;
      const pos = new Float32Array(segs * 6), col = new Float32Array(segs * 6), nrm = new Float32Array(segs * 6);
      const pal = [[0.96,0.62,0.04],[0.31,0.63,0.95],[0.20,0.83,0.60],[0.58,0.64,0.72],[0.93,0.28,0.60],[0.13,0.83,0.93],[0.65,0.55,0.98]];
      let o = 0;
      for (let i = start; i <= lim; i++) {
        const pv = pathLayers[i];
        const fade = i === lim ? 1.15 : 0.35;
        for (let k = 0; k < pv.length; k += 7) {
          const rgb = pal[pv[k + 6]] || pal[0];
          pos[o]=pv[k]; pos[o+1]=pv[k+1]; pos[o+2]=pv[k+2];
          pos[o+3]=pv[k+3]; pos[o+4]=pv[k+4]; pos[o+5]=pv[k+5];
          const r=Math.min(1,rgb[0]*fade), g=Math.min(1,rgb[1]*fade), b=Math.min(1,rgb[2]*fade);
          col[o]=r; col[o+1]=g; col[o+2]=b; col[o+3]=r; col[o+4]=g; col[o+5]=b;
          nrm[o+2]=1; nrm[o+5]=1;
          o += 6;
        }
      }
      uploadBuf(pathBuf, pos, col, nrm, segs * 2);
    }

    function drawBuf(buf, prim, lit) {
      if (!buf.cnt) return;
      gl.uniform1f(uLit, lit ? 1.0 : 0.0);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.p); gl.enableVertexAttribArray(aP); gl.vertexAttribPointer(aP, 3, gl.FLOAT, false, 0, 0);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.c); gl.enableVertexAttribArray(aC); gl.vertexAttribPointer(aC, 3, gl.FLOAT, false, 0, 0);
      gl.bindBuffer(gl.ARRAY_BUFFER, buf.n); gl.enableVertexAttribArray(aN); gl.vertexAttribPointer(aN, 3, gl.FLOAT, false, 0, 0);
      gl.drawArrays(prim, 0, buf.cnt);
    }

    function render() {
      const cw = canvas.clientWidth || 0, ch = canvas.clientHeight || 0;
      if (cw < 2 || ch < 2) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.max(1, Math.floor(cw * dpr));
      const h = Math.max(1, Math.floor(ch * dpr));
      if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; }
      gl.viewport(0, 0, w, h);
      gl.clearColor(0.067, 0.075, 0.090, 1.0);
      gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
      gl.enable(gl.DEPTH_TEST);
      const ex = panX + dist * Math.cos(pitch) * Math.sin(yaw);
      const ey = panY - dist * Math.cos(pitch) * Math.cos(yaw);
      const ez = panZ + dist * Math.sin(pitch);
      const mvp = mat4Mul(mat4Persp(0.72, w / h, 1, 2500), mat4Look(ex, ey, ez, panX, panY, panZ));
      gl.uniformMatrix4fv(uMVP, false, mvp);
      drawBuf(gridBuf, gl.LINES, false);
      if (mode === 'path' && pathBuf.cnt) drawBuf(pathBuf, gl.LINES, false);
      else drawBuf(meshBuf, gl.TRIANGLES, true);
    }

    function fitMesh(m) {
      if (!m || !m.count) return;
      const b = m.bounds;
      panX = (b.minX + b.maxX) * 0.5;
      panY = (b.minY + b.maxY) * 0.5;
      panZ = Math.max(5, b.sizeZ * 0.45);
      dist = Math.max(65, Math.max(b.sizeX, b.sizeY, b.sizeZ) * 2.4 + 45);
    }

    canvas.addEventListener('contextmenu', e => e.preventDefault());
    canvas.addEventListener('mousedown', e => { dragging = (e.button === 2 || e.shiftKey) ? 2 : 1; lx = e.clientX; ly = e.clientY; });
    window.addEventListener('mouseup', () => { dragging = 0; });
    window.addEventListener('mousemove', e => {
      if (!dragging) return;
      const dx = e.clientX - lx, dy = e.clientY - ly; lx = e.clientX; ly = e.clientY;
      if (dragging === 1) {
        yaw -= dx * 0.009;
        pitch = Math.max(0.08, Math.min(1.52, pitch + dy * 0.009));
      } else {
        const s = dist * 0.002;
        panX -= dx * s * Math.cos(yaw); panY -= dx * s * Math.sin(yaw); panZ += dy * s;
      }
      render();
    });
    canvas.addEventListener('wheel', e => {
      e.preventDefault();
      dist = Math.max(35, Math.min(900, dist * (e.deltaY > 0 ? 1.1 : 0.91)));
      render();
    }, { passive: false });
    canvas.addEventListener('touchstart', e => { if (e.touches.length === 1) { dragging = 1; lx = e.touches[0].clientX; ly = e.touches[0].clientY; } }, { passive: true });
    canvas.addEventListener('touchmove', e => {
      if (dragging && e.touches.length === 1) {
        const dx = e.touches[0].clientX - lx, dy = e.touches[0].clientY - ly;
        lx = e.touches[0].clientX; ly = e.touches[0].clientY;
        yaw -= dx * 0.01; pitch = Math.max(0.08, Math.min(1.52, pitch + dy * 0.01));
        render();
      }
    }, { passive: true });
    canvas.addEventListener('touchend', () => { dragging = 0; });

    redrawFn = render;
    render();
    return {
      setMesh(m) {
        meshData = m;
        const n = m.count, col = new Float32Array(n * 9), nrm = new Float32Array(n * 9);
        for (let i = 0; i < n; i++) {
          const nx = m.normals[i * 3], ny = m.normals[i * 3 + 1], nz = m.normals[i * 3 + 2];
          for (let v = 0; v < 3; v++) {
            const k = i * 9 + v * 3;
            col[k] = 0.30; col[k + 1] = 0.63; col[k + 2] = 0.95;
            nrm[k] = nx; nrm[k + 1] = ny; nrm[k + 2] = nz;
          }
        }
        uploadBuf(meshBuf, m.tris, col, nrm, n * 3);
        fitMesh(m);
        render();
      },
      setPaths(p) { pathLayers = p || []; maxLayer = Math.max(0, pathLayers.length - 1); rebuildPathBuf(); render(); },
      setMode(m) { mode = m; render(); },
      setMaxLayer(n) { maxLayer = n; rebuildPathBuf(); render(); },
      setSingleLayer(v) { singleLayer = !!v; rebuildPathBuf(); render(); },
      resetCamera() { yaw = 0.72; pitch = 0.52; if (meshData) fitMesh(meshData); else { panX = 150; panY = 150; panZ = 15; dist = 340; } render(); },
      render
    };
  }

  return {
    parseSTL, transformMesh, sliceMeshAsync, createViewer,
    makeTestCubeSTL, makeTestHollowBoxSTL, makeInsoleSTL,
    makeBedLevelSTL, makeIdexCalibSTL, makeRetractTowerSTL, makeRingSTL, makeRoundedPadSTL,
    PRESETS, parseLayerRules, defaultStartGcode
  };
});
