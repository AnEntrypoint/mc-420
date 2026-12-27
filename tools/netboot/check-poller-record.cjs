const fs = require("fs");
const path = require("path");
const vm = require("vm");
const crypto = require("crypto");
const { PassThrough } = require("stream");
const { EventEmitter } = require("events");
const root = process.argv[2] || path.resolve(__dirname, "../..");
const script = path.join(root, "image/serve-netboot-win.js");
const { servedBuild } = require(path.join(root, "tools/pi-lane/served.js"));
const source = fs.readFileSync(script, "utf8").replace(/^#!.*\n/, "");
const base = fs.mkdtempSync(path.join(require("os").tmpdir(), "netboot-poller-"));
process.on("exit", () => fs.rmSync(base, { recursive: true, force: true }));
const A = "a".repeat(40);
const B = "b".repeat(40);
const RUN_OF = { [A]: 1, [B]: 2 };
const sha256 = (b) => crypto.createHash("sha256").update(b).digest("hex");

function github(world, url) {
  const u = new URL(url);
  const at = u.pathname.replace("/repos/AnEntrypoint/aloop", "");
  if (u.host === "dl.test") {
    if (at === "/rt.tar.gz") return { body: "rt" };
    if (at === "/rt.sha") return { body: sha256("rt") + "  rt.tar.gz\n" };
    const run = at.match(/^\/zip\/(\d+)\//);
    if (run) world.downloadedRuns.push(Number(run[1]));
    return { body: "zip" };
  }
  if (u.host === "dl-cdn.alpinelinux.org") return { body: "alpine" };
  if (at.endsWith("/actions/workflows/pipeline.yml/runs")) {
    const head = u.searchParams.get("head_sha");
    if (head && world.failHeadQueryAfter !== null && world.headQueries++ >= world.failHeadQueryAfter) return { status: 500, body: "{}" };
    const sha = head || world.newest;
    return { body: JSON.stringify({ workflow_runs: RUN_OF[sha] ? [{ id: RUN_OF[sha], head_sha: sha }] : [] }) };
  }
  const artifacts = at.match(/^\/actions\/runs\/(\d+)\/artifacts$/);
  if (artifacts) {
    const names = ["aloop-aarch64-musl", "delayverb-lv2", "aloop-pi4-root"];
    return { body: JSON.stringify({ artifacts: names.map((name) => ({ name, expired: false, archive_download_url: "https://dl.test/zip/" + artifacts[1] + "/" + name })) }) };
  }
  if (at.startsWith("/releases/tags/")) {
    const tag = decodeURIComponent(at.slice("/releases/tags/".length));
    return { body: JSON.stringify({ assets: [{ name: tag + ".tar.gz", url: "https://dl.test/rt.tar.gz" }, { name: tag + ".tar.gz.sha256", url: "https://dl.test/rt.sha" }] }) };
  }
  return { status: 404, body: "{}" };
}

function startPoller(dir, newest, failHeadQueryAfter = null) {
  const served = path.join(dir, "served");
  fs.mkdirSync(served, { recursive: true });
  fs.writeFileSync(path.join(served, "bootcode.bin"), "x");
  const cache = path.join(dir, ".netboot-cache", "alpine-rpi-3.20.3-aarch64.tar.gz");
  fs.mkdirSync(path.dirname(cache), { recursive: true });
  fs.writeFileSync(cache, "alpine");
  const world = { newest, failHeadQueryAfter, headQueries: 0, downloadedRuns: [], builds: 0, lines: [] };
  const fakeSocket = () => Object.assign(new EventEmitter(), { bind() {}, setBroadcast() {}, send() {}, close() {}, addMembership() {} });
  const fakes = {
    os: { networkInterfaces: () => ({ lab: [{ family: "IPv4", internal: false, address: "192.168.137.1", netmask: "255.255.255.0" }] }) },
    dgram: { createSocket: fakeSocket },
    http: { createServer: () => Object.assign(new EventEmitter(), { listen() {} }) },
    https: {
      get(url, options, done) {
        const answer = github(world, url);
        const res = new PassThrough();
        res.statusCode = answer.status || 200;
        res.headers = {};
        setImmediate(() => { done(res); res.end(answer.body); });
        return new EventEmitter();
      },
    },
    child_process: {
      execFileSync() { return ""; },
      execFile(file, args, options, done) {
        const callback = typeof options === "function" ? options : done;
        if (String(args[0]).endsWith("build-netboot.sh")) world.builds++;
        setImmediate(() => callback(null, { stdout: "rt-tag\n", stderr: "" }));
      },
    },
    "extract-zip": async (zip, { dir: out }) => {
      for (const name of ["aloop", "aloop-root.sqfs"]) fs.writeFileSync(path.join(out, name), name);
    },
    "../tools/pi-lane/lock": { holderOf: () => null },
  };
  const console_ = { log: (...a) => world.lines.push(a.join(" ")), error: (...a) => world.lines.push(a.join(" ")) };
  const sandboxProcess = {
    argv: ["node", script, "--root", served, "--log", path.join(dir, "serve.log")],
    env: { GITHUB_TOKEN: "t" },
    stdout: { write: (text) => world.lines.push(String(text).replace(/\n$/, "")) },
    exit(code) { throw new Error("poller exited " + code + ": " + world.lines.slice(-4).join(" | ")); },
    on() {},
  };
  vm.runInNewContext(source, {
    require: (name) => (name in fakes ? fakes[name] : require(name)),
    process: sandboxProcess, console: console_, __dirname: path.dirname(script), Buffer, URL,
    setTimeout: () => ({ unref() {} }), setInterval: () => ({ unref() {} }), clearTimeout() {}, clearInterval() {},
  }, { filename: script });
  return world;
}

const settled = /netboot root rebuilt|up to date|pinned build already served|refusing|\[update\] failed|no green pipeline run/;
async function run(dir, newest, failHeadQueryAfter) {
  const world = startPoller(dir, newest, failHeadQueryAfter);
  for (let i = 0; i < 400 && !world.lines.some((l) => settled.test(l)); i++) await new Promise((r) => setTimeout(r, 5));
  return world;
}
const named = (dir) => {
  const build = servedBuild({ servedShaFile: path.join(dir, ".netboot-update-sha"), servedRoot: path.join(dir, "served") });
  return build ? build.sha : null;
};

async function main() {
  const failed = [];
  const check = (name, ok, world) => { if (!ok) failed.push({ name, last: world.lines.filter((l) => l.startsWith("[update]")).slice(-3) }); };

  const free = path.join(base, "free");
  const first = await run(free, A);
  check("an unpinned poller builds the newest green main", first.builds === 1, first);
  check("the Pi lane names the build an unpinned poller served", named(free) === A, first);
  const same = await run(free, A);
  check("a restarted unpinned poller does not rebuild what it serves", same.builds === 0, same);
  const next = await run(free, B);
  check("a restarted unpinned poller still advances to newer green main", next.builds === 1 && named(free) === B, next);

  const held = path.join(base, "held");
  fs.mkdirSync(held, { recursive: true });
  fs.writeFileSync(path.join(held, ".netboot-update-sha"), A + "\n");
  const pinned = await run(held, B);
  check("a bare sha written by hand pins the poller", pinned.builds === 1 && named(held) === A && pinned.downloadedRuns.every((id) => id === RUN_OF[A]), pinned);
  const again = await run(held, B);
  check("a pinned poller restarted stays on its pin", again.builds === 0 && named(held) === A, again);

  const flaky = path.join(base, "flaky");
  fs.mkdirSync(flaky, { recursive: true });
  fs.writeFileSync(path.join(flaky, ".netboot-update-sha"), A);
  const shaky = await run(flaky, B, 1);
  check("no part of a pinned payload comes from another run when GitHub fails", shaky.downloadedRuns.every((id) => id === RUN_OF[A]), shaky);

  console.log(JSON.stringify({ pass: failed.length === 0, cases: 7, failed }));
  if (failed.length) process.exitCode = 1;
}
main().catch((error) => { console.log(JSON.stringify({ pass: false, error: error.message })); process.exit(1); });
