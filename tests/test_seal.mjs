// The phone page's own ChaCha20-Poly1305 against Node's, at every length around the block edges.
import crypto from "node:crypto";
import fs from "node:fs";
const seal = new Function(fs.readFileSync(new URL("../src/ui/phone/seal.js", import.meta.url), "utf8") + "; return seal;")();
let bad = 0;
const check = (ok, what) => { if (!ok) { ++bad; console.error("wrong:", what); } };
let all = 0xcbf29ce484222325n;  // FNV-1a of everything sealed
const lengths = [...Array(300).keys(), 4096, 65537];
const real = (key, n, m, text) => {
  const nonce = Buffer.alloc(12); nonce.writeBigUInt64BE(BigInt(n)); nonce.writeUInt32BE(m, 8);
  const c = crypto.createCipheriv("chacha20-poly1305", key, nonce, { authTagLength: 16 });
  return Buffer.concat([c.update(text), c.final(), c.getAuthTag()]);
};
for (const len of lengths) {
  const key = Buffer.from(Array.from({ length: 32 }, (_, i) => (len * 7 + i * 13) & 255)), n = len * 40000000, m = len * 7;
  const text = Buffer.from(Array.from({ length: len }, (_, i) => (i * 31 + len) & 255)), sealed = real(key, n, m, text);
  const mine = seal.close(new Uint8Array(key), n, m, new Uint8Array(text));
  check(sealed.equals(mine), `sealing ${len}`);
  check(text.equals(seal.open(new Uint8Array(key), n, m, new Uint8Array(sealed)) ?? Buffer.from("no")), `opening ${len}`);
  for (const b of sealed) all = ((all ^ BigInt(b)) * 0x100000001b3n) & 0xffffffffffffffffn;
  if (len % 37 === 0) {
    for (let at = 0; at < sealed.length; at += 5) { const x = new Uint8Array(sealed); x[at] ^= 1; check(seal.open(new Uint8Array(key), n, m, x) === null, `changed at ${at} of ${len}`); }
    check(seal.open(new Uint8Array(key), n + 1, m, new Uint8Array(sealed)) === null && seal.open(new Uint8Array(key), n, m + 1, new Uint8Array(sealed)) === null, `out of place ${len}`);
  }
}
for (let i = 0; i < 3000; ++i) {  // random keys and texts, and the extremes a carry gets wrong
  const key = crypto.randomBytes(32), text = i % 3 ? crypto.randomBytes(i % 200) : Buffer.alloc(i % 200, 255);
  check(real(key, i, 1, text).equals(seal.close(new Uint8Array(key), i, 1, new Uint8Array(text))), `random ${i}`);
}
const digest = all.toString(16).padStart(16, "0");
if (process.argv[2] === "digest") console.log(digest);  // tests/test_seal.cpp has it too: both ends agree
check(fs.readFileSync(new URL("test_seal.cpp", import.meta.url), "utf8").includes(digest), "test_seal.cpp has another digest");
console.log(bad ? `${bad} wrong` : "ok");
process.exit(bad ? 1 : 0);
