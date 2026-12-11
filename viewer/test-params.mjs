// node viewer/test-params.mjs DIR: the viewer's state decoder against the firmware's encoder; DIR holds test-params.bin
// and test-params.json, written by host/mirror_test DIR (CI: host/viewer-data)
import { readFileSync } from "node:fs";
const html = readFileSync(new URL("index.html", import.meta.url), "utf8");
const code = html.split("DECODER BEGIN")[1].split("// ------")[0].replace(/^.*\n/, "");
const { decode, splitter, framesBetween, blend, FIELDS } = new Function(code + "; return { decode, splitter, framesBetween, blend, FIELDS };")();
const bytes = readFileSync(new URL(process.argv[2] + "/test-params.bin", "file://" + process.cwd() + "/"));
const want = JSON.parse(readFileSync(new URL(process.argv[2] + "/test-params.json", "file://" + process.cwd() + "/"), "utf8"));
let fails = 0;
const check = (c, what) => { if (!c) { console.log("FAIL", what); fails++; } };
const seen = [];
const feed = splitter((m) => seen.push(decode(m)));
for (let i = 0; i < bytes.length; ) { const k = 1 + (i * 7919) % 13; feed([...bytes.subarray(i, i + k), 0xF8]); i += k; }
check(seen.length === 1 && seen[0] && seen[0].s, "one state message");
check(FIELDS.length === want.fields.length, `field count ${FIELDS.length} vs ${want.fields.length}`);
const r = seen[0];
check(r.frame === want.frame % 16384, "frame number");
FIELDS.forEach(([name], i) => check(Math.abs(r.s[name] - want.fields[i]) < 1e-4, `${name}: ${r.s[name]} vs ${want.fields[i]}`));
const other = Uint8Array.from(bytes); other[5] = 9;
check(decode(other).version === 9, "an unknown format version");
check(framesBetween(16383, 1) === 2 && framesBetween(5, 5) === 1 && framesBetween(0, 900) === 16, "frames between");
{ // gliding between two states: numbers and the time glide, choices and flags switch at the end
  const a = { ...r.s, xa: 0.2, tt: 100, scan: 1, clr: 1 }, b = { ...r.s, xa: 0.6, tt: 100.5, scan: 3, clr: 0 };
  const m = blend(a, b, 0.5), e = blend(a, b, 1);
  check(Math.abs(m.xa - 0.4) < 1e-9 && Math.abs(m.tt - 100.25) < 1e-9, "numbers and the time glide");
  check(m.scan === 1 && e.scan === 3 && m.clr === 0, "choices at the end, no clear while gliding");
  const j = blend(a, { ...b, tt: 3 }, 0.5);
  check(j.tt === 100, "a jump in time (a new scene) does not glide");
}
check(Math.abs(r.s.tt - (r.s.tt_hi * 16 + r.s.tt_lo)) < 1e-9 && r.s.tt_hi === 37, "the time from its two parts");
console.log(fails ? fails + " failed" : "phosphor viewer: ok");
process.exit(fails ? 1 : 0);
