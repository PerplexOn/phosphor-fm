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
{ // gliding between two states: the short way round for phases, choices switch at the end
  const a = { ...r.s, phase0: 0.95, hue: 0.1, freq0: 2, mix: 1, clear: 1 }, b = { ...r.s, phase0: 0.05, hue: 0.3, freq0: 4, mix: 3 };
  const m = blend(a, b, 0.5), e = blend(a, b, 1);
  check(Math.abs(m.phase0) < 1e-9 || Math.abs(m.phase0 - 1) < 1e-9, "phase the short way: " + m.phase0);
  check(Math.abs(m.hue - 0.2) < 1e-9 && Math.abs(m.freq0 - 3) < 1e-9, "numbers glide");
  check(m.mix === 1 && e.mix === 3 && m.clear === 0, "choices at the end, no clear while gliding");
}
console.log(fails ? fails + " failed" : "phosphor viewer: ok");
process.exit(fails ? 1 : 0);
