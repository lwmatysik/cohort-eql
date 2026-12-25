// HMAC-SHA256 (RFC 2104, FIPS 180-4), as hex. Browsers only offer theirs to HTTPS pages, and the
// page makes its keys from the pairing code with this, without ever sending it (seal.js uses them).
// Checked by tests/test_hmac.mjs.
"use strict";
const { sha256, hmac } = (() => {
  // The constants: the fractions of the square and cube roots of the first primes.
  const K = [], H = [];
  for (let n = 2; K.length < 64; ++n) {
    let prime = true;
    for (let i = 2; i * i <= n; ++i) if (n % i === 0) { prime = false; break; }
    if (!prime) continue;
    const part = x => ((x - Math.floor(x)) * 2 ** 32) | 0;
    if (H.length < 8) H.push(part(Math.sqrt(n)));
    K.push(part(Math.cbrt(n)));
  }
  const rot = (x, n) => (x >>> n) | (x << (32 - n));
  const hash = bytes => {
    const all = new Uint8Array(((bytes.length + 8 >> 6) + 1) * 64), view = new DataView(all.buffer), h = H.slice(), w = new Int32Array(64);
    all.set(bytes); all[bytes.length] = 0x80;
    view.setUint32(all.length - 8, Math.floor(bytes.length / 2 ** 29)); view.setUint32(all.length - 4, bytes.length << 3);
    for (let at = 0; at < all.length; at += 64) {
      for (let i = 0; i < 64; ++i) {
        if (i < 16) { w[i] = view.getInt32(at + i * 4); continue; }
        const a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (rot(a, 7) ^ rot(a, 18) ^ (a >>> 3)) + w[i - 7] + (rot(b, 17) ^ rot(b, 19) ^ (b >>> 10));
      }
      let [a, b, c, d, e, f, g, k] = h;
      for (let i = 0; i < 64; ++i) {
        const t1 = (k + (rot(e, 6) ^ rot(e, 11) ^ rot(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
        const t2 = ((rot(a, 2) ^ rot(a, 13) ^ rot(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) | 0;
        k = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
      }
      [a, b, c, d, e, f, g, k].forEach((x, i) => { h[i] = (h[i] + x) | 0; });
    }
    const out = new Uint8Array(32);
    h.forEach((x, i) => new DataView(out.buffer).setInt32(i * 4, x));
    return out;
  };
  const utf8 = s => new TextEncoder().encode(s), hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join("");
  const join = (a, b) => { const o = new Uint8Array(a.length + b.length); o.set(a); o.set(b, a.length); return o; };
  return {
    sha256: text => hex(hash(utf8(text))),
    hmac: (key, text) => {
      let k = utf8(key);
      if (k.length > 64) k = hash(k);
      const pad = x => { const p = new Uint8Array(64).fill(x); k.forEach((b, i) => { p[i] ^= b; }); return p; };
      return hex(hash(join(pad(0x5c), hash(join(pad(0x36), utf8(text))))));
    },
  };
})();
