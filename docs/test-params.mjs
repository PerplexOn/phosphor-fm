// node docs/test-params.mjs DIR: the viewer's state decoder against the firmware's encoder; DIR holds test-params.bin
// and test-params.json, written by host/mirror_test DIR (CI: host/viewer-data)
import { readFileSync } from "node:fs";
const html = readFileSync(new URL("index.html", import.meta.url), "utf8");
const code = html.split("DECODER BEGIN")[1].split("// ------")[0].replace(/^.*\n/, "");
const { decode, splitter, framesBetween, blend, FIELDS, DEF, encodeScene, sceneFile, readSceneFile } = new Function(code + "; return { decode, splitter, framesBetween, blend, FIELDS, DEF, encodeScene, sceneFile, readSceneFile };")();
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
{ // the scenes: the firmware's message decodes bit for bit; the page's own goes back the same way; files keep it
  const sb = readFileSync(new URL(process.argv[2] + "/test-scene.bin", "file://" + process.cwd() + "/"));
  const sw = JSON.parse(readFileSync(new URL(process.argv[2] + "/test-scene.json", "file://" + process.cwd() + "/"), "utf8"));
  const got = [];
  const f2 = splitter((m) => got.push(decode(m)));
  for (let i = 0; i < sb.length; i += 7) f2([...sb.subarray(i, i + 7)]);
  const sc = got[0]?.scene;
  check(sc && sc.k === sw.k && sc.mine === sw.mine && sc.values.length === DEF.length, "a scene message");
  check(sc && sc.values.every((v, i) => v === Math.fround(sw.values[i])), "the scene's values exact");
  check(sc && Object.is(sc.values[2], -0), "minus zero stays");
  const back = encodeScene(3, sc.values);         // 03 k np ... : the 02 message without its flags byte
  check(back.length === sb.length - 1 && back[4] === 3 && back[5] === 3 && back[6] === DEF.length, "a page scene message");
  check(back.subarray(7).every((b, i) => b === sb[8 + i]), "the page encodes values as the firmware does");
  const file = readSceneFile(sceneFile([{ name: "Test", values: sc.values }]));
  check(file.length === 1 && file[0].name === "TEST" && file[0].values.every((v, i) => Object.is(v, sc.values[i]) || v === sc.values[i]), "a scene file round trip");
  const odd = readSceneFile(JSON.stringify({ format: "phosphor-fm-scenes", version: 1, scenes: [{ values: { xr: 99, zr: 7, nope: 1 } }] }));
  check(odd[0].values[1] === DEF[1][6] && odd[0].values[11] === 7 && odd[0].values[0] === DEF[0][6], "out of range and missing: the defaults");
  let threw = 0; try { readSceneFile("{}"); } catch (e) { threw = 1; }
  check(threw, "not a scene file");
  check(decode(Uint8Array.from([0xF0, 0x7D, 0x46, 0x50, 0x04, 0x7F, 0x01, 0xF7])).sceneRc.rc === 1, "a store answer");
}
console.log(fails ? fails + " failed" : "phosphor viewer: ok");
process.exit(fails ? 1 : 0);
