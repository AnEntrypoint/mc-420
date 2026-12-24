const fs = require("fs");
const crypto = require("crypto");
const { execFileSync } = require("child_process");
const archive = process.argv[2] || "/srv/tftp/aloop-netboot/aloop.apkovl.tar.gz";
const sidecarPath = archive + ".pin";
const sidecar = fs.existsSync(sidecarPath)
  ? Object.fromEntries(fs.readFileSync(sidecarPath, "utf8").trim().split("\n").map((l) => l.split(/=(.*)/).slice(0, 2)))
  : {};
const expected = process.env.PIN_BINARY_SHA256 || sidecar.BINARY_SHA256 || null;
const exists = fs.existsSync(archive);
const actual = exists && expected ? crypto.createHash("sha256").update(execFileSync("tar", ["-xzOf", archive, "./opt/aloop/aloop"], { maxBuffer: 16 * 1024 * 1024 })).digest("hex") : null;
const pass = exists && expected !== null && actual === expected;
console.log(JSON.stringify({ archive, pin: sidecar.NETBOOT_PIN || null, expected, actual, pass }));
if (!pass) process.exitCode = 1;
