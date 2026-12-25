// ChaCha20-Poly1305 (RFC 8439): what the page and Cohort say to each other is hidden, and can't be
// changed on the way. Browsers only offer theirs to HTTPS pages. The same as src/core/Seal.cpp;
// checked against Node's by tests/test_seal.mjs.
"use strict";
const seal = (() => {
  const rot = (x, n) => (x << n) | (x >>> (32 - n));
  // `blocks` of the key stream, from number `first`.
  const stream = (key, nonce, first, blocks) => {
    const k = new DataView(key.buffer, key.byteOffset), v = new DataView(nonce.buffer), s = new Int32Array(16), x = new Int32Array(16);
    const out = new Uint8Array(blocks * 64), o = new DataView(out.buffer);
    s.set([0x61707865, 0x3320646e, 0x79622d32, 0x6b206574]);  // "expand 32-byte k"
    for (let i = 0; i < 8; ++i) s[4 + i] = k.getInt32(i * 4, true);
    for (let i = 0; i < 3; ++i) s[13 + i] = v.getInt32(i * 4, true);
    const quarter = (a, b, c, d) => {
      x[a] += x[b]; x[d] = rot(x[d] ^ x[a], 16); x[c] += x[d]; x[b] = rot(x[b] ^ x[c], 12);
      x[a] += x[b]; x[d] = rot(x[d] ^ x[a], 8); x[c] += x[d]; x[b] = rot(x[b] ^ x[c], 7);
    };
    for (let n = 0; n < blocks; ++n) {
      s[12] = first + n;
      x.set(s);
      for (let i = 0; i < 10; ++i) {
        quarter(0, 4, 8, 12); quarter(1, 5, 9, 13); quarter(2, 6, 10, 14); quarter(3, 7, 11, 15);
        quarter(0, 5, 10, 15); quarter(1, 6, 11, 12); quarter(2, 7, 8, 13); quarter(3, 4, 9, 14);
      }
      for (let i = 0; i < 16; ++i) o.setInt32(n * 64 + i * 4, x[i] + s[i], true);
    }
    return out;
  };
  const chacha = (key, nonce, bytes) => {
    const out = stream(key, nonce, 1, Math.ceil(bytes.length / 64));  // (block 0 is Poly1305's key)
    for (let i = 0; i < bytes.length; ++i) out[i] ^= bytes[i];
    return out.subarray(0, bytes.length);
  };
  // Poly1305 in ten 13-bit limbs: every sum of products stays a whole number a double can hold.
  const poly = (key, hidden) => {
    const limbs = (b, top) => {
      const t = i => b[i] | b[i + 1] << 8;
      return [t(0) & 8191, (t(0) >>> 13 | t(2) << 3) & 8191, (t(2) >>> 10 | t(4) << 6) & 8191, (t(4) >>> 7 | t(6) << 9) & 8191, (t(6) >>> 4 | t(8) << 12) & 8191,
              t(8) >>> 1 & 8191, (t(8) >>> 14 | t(10) << 2) & 8191, (t(10) >>> 11 | t(12) << 5) & 8191, (t(12) >>> 8 | t(14) << 8) & 8191, t(14) >>> 5 | top];
    };
    const half = key.slice(0, 16);
    for (const i of [3, 7, 11, 15]) half[i] &= 15;
    for (const i of [4, 8, 12]) half[i] &= 252;
    const r = limbs(half, 0), h = new Array(10).fill(0), d = new Array(10);
    const add = b => {
      limbs(b, 2048).forEach((x, i) => { h[i] += x; });
      for (let k = 0; k < 10; ++k) {
        d[k] = 0;
        for (let i = 0; i < 10; ++i) d[k] += h[i] * (i <= k ? r[k - i] : 5 * r[k - i + 10]);
      }
      let c = 0;
      for (let i = 0; i < 10; ++i) { const x = d[i] + c; c = Math.floor(x / 8192); h[i] = x - c * 8192; }
      h[0] += c * 5; c = h[0] >>> 13; h[0] &= 8191; h[1] += c;
    };
    const b = new Uint8Array(16);
    for (let at = 0; at < hidden.length; at += 16) { b.fill(0); b.set(hidden.subarray(at, at + 16)); add(b); }
    b.fill(0); new DataView(b.buffer).setUint32(8, hidden.length, true); add(b);
    // The rest once a message: whole numbers are plainer.
    let n = 0n, s = 0n, tag = new Uint8Array(16);
    for (let i = 9; i >= 0; --i) n = n * 8192n + BigInt(h[i]);
    for (let i = 31; i >= 16; --i) s = s << 8n | BigInt(key[i]);
    n = n % ((1n << 130n) - 5n) + s;
    for (let i = 0; i < 16; ++i) { tag[i] = Number(n & 255n); n >>= 8n; }
    return tag;
  };
  const nonceOf = (n, message) => {
    const out = new Uint8Array(12), v = new DataView(out.buffer);
    v.setUint32(0, Math.floor(n / 2 ** 32)); v.setUint32(4, n >>> 0); v.setUint32(8, message);
    return out;
  };
  const tagOf = (key, nonce, hidden) => poly(stream(key, nonce, 0, 1), hidden);
  return {
    // Message number `message` of request `n`: never the same pair twice with one key. Bytes in and out.
    close(key, n, message, bytes) {
      const nonce = nonceOf(n, message), hidden = chacha(key, nonce, bytes), out = new Uint8Array(hidden.length + 16);
      out.set(hidden); out.set(tagOf(key, nonce, hidden), hidden.length);
      return out;
    },
    // null: not from someone with the key, or not for that place.
    open(key, n, message, sealed) {
      if (sealed.length < 16) return null;
      const nonce = nonceOf(n, message), hidden = sealed.subarray(0, sealed.length - 16), tag = tagOf(key, nonce, hidden);
      let diff = 0;
      tag.forEach((x, i) => { diff |= x ^ sealed[hidden.length + i]; });
      return diff ? null : chacha(key, nonce, hidden);
    },
  };
})();
