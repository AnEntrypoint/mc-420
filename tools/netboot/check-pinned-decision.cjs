const fs = require("fs");
const path = require("path");
const root = process.argv[2] || path.resolve(__dirname, "../..");
const src = fs.readFileSync(path.join(root, "image/serve-netboot-win.js"), "utf8");
const start = src.indexOf("function pinnedDecision(");
const end = src.indexOf("\n}\n", start);
if (start < 0 || end < 0) { console.log(JSON.stringify({ pass: false, error: "pinnedDecision not found in the poller" })); process.exit(1); }
const pinnedDecision = new Function(src.slice(start, end + 3) + "\nreturn pinnedDecision;")();
const P = "7b6ca2423ffc71fedef0b6f952fe3327f0f0682c";
const M = "a3ddaa7ae95295dfed5fc067dff4e56668d334d5";
const run = (sha) => ({ id: 1, head_sha: sha });
const cases = [
  { name: "pinned runs match the pin", got: pinnedDecision(P, run(P), run(P)), want: { sha: P + ":" + P } },
  { name: "newer main on both workflows is refused", got: pinnedDecision(P, run(M), run(M)), refuse: true },
  { name: "binary at pin, lv2 at newer main is refused", got: pinnedDecision(P, run(P), run(M)), refuse: true },
  { name: "no green binary run is refused", got: pinnedDecision(P, null, run(P)), refuse: true },
  { name: "no green lv2 run is refused", got: pinnedDecision(P, run(P), null), refuse: true },
];
const results = cases.map((c) => {
  const ok = c.refuse ? typeof c.got.refuse === "string" && c.got.sha === undefined : JSON.stringify(c.got) === JSON.stringify(c.want);
  return { name: c.name, ok, got: c.got };
});
const pass = results.every((r) => r.ok);
console.log(JSON.stringify({ pass, cases: results.length, failed: results.filter((r) => !r.ok).map((r) => r.name) }));
if (!pass) process.exitCode = 1;
