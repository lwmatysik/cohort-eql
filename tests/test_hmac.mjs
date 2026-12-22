// The phone page's own HMAC-SHA256 against Node's, at every length around the block edges.
import crypto from "node:crypto";
import fs from "node:fs";
const src = fs.readFileSync(new URL("../src/ui/phone/hmac.js", import.meta.url), "utf8");
const { sha256, hmac } = new Function(src + "; return { sha256, hmac };")();
let bad = 0;
const same = (a, b, what) => { if (a !== b) { ++bad; console.error("differs:", what); } };
for (let n = 0; n < 200; ++n) {
  const text = Array.from({ length: n }, (_, i) => "aZ9 é⚑\n"[(i * 7 + n) % 7]).join(""), key = "k".repeat(n);
  same(sha256(text), crypto.createHash("sha256").update(text).digest("hex"), `sha256 of ${n}`);
  same(hmac(key, text), crypto.createHmac("sha256", key).update(text).digest("hex"), `hmac of ${n}`);
}
console.log(bad ? `${bad} wrong` : "ok");
process.exit(bad ? 1 : 0);
