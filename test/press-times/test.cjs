'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { pressTimes, pressTimesFrom } = require('../../tools/press-times.cjs');

const REPO = path.join(__dirname, '..', '..');
const SCRIPTS = /\.(js|cjs|mjs|py|sh)$/;
const OWN_ERASE_TIME = /\b\w*(?:ERASE|erase|Erase)\w*(?:_MS|Ms|_S|Seconds)\s*=\s*[\d.]+/;
const SCALED_BY_THE_TESTS = /constexpr (?:unsigned|int64_t) k\w*(?:Erase|Hold|Tap)\w*(?:Ms|Micros) = \d/;
const NOT_A_PRESS = /kEraseEase|kTapSpan/;

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); failures += ok ? 0 : 1; };
const under = (folder) => fs.readdirSync(folder, { withFileTypes: true }).flatMap((e) => e.name === 'node_modules' ? [] : e.isDirectory() ? under(path.join(folder, e.name)) : [path.join(folder, e.name)]);
const linesThat = (files, is) => files.flatMap((f) => fs.readFileSync(f, 'utf8').split('\n').map((line, n) => [`${path.relative(REPO, f)}:${n + 1}`, line])).filter(([, line]) => is(line)).map(([at, line]) => `${at} ${line.trim()}`);
const throws = (act) => { try { act(); return false; } catch { return true; } };

const scripts = ['test', 'tools'].flatMap((d) => under(path.join(REPO, d))).filter((f) => SCRIPTS.test(f) && f !== __filename);
const headers = under(path.join(REPO, 'src', 'control')).filter((f) => f.endsWith('.h'));

const own = linesThat(scripts, (line) => OWN_ERASE_TIME.test(line));
check(!own.length, `no script keeps an erase time of its own ${own.join('; ')}`);
const fixed = linesThat(headers, (line) => SCALED_BY_THE_TESTS.test(line) && !NOT_A_PRESS.test(line));
check(!fixed.length, `every hold and tap time of the grid goes through pressTime() ${fixed.join('; ')}`);
check(pressTimes.kLoopEraseMs > pressTimes.kHoldEraseMs, 'the reader finds the times in the headers');
check(throws(() => pressTimes.kNoSuchTimeMs), 'a time that is gone from the headers is an error, not undefined');

check(OWN_ERASE_TIME.test('const HOLD_ERASE_MS = 1150;'), 'planted: an erase time written into a script is seen');
check(SCALED_BY_THE_TESTS.test('constexpr unsigned kLoopEraseMs = 2000;'), 'planted: a hold time beside pressTime() is seen');
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'press-times-'));
fs.writeFileSync(path.join(folder, 'a.h'), 'constexpr unsigned kLoopEraseMs = pressTime(3100);\n');
check(pressTimesFrom(folder).kLoopEraseMs === 3100, 'planted: a changed header changes what the scripts hold');
fs.rmSync(folder, { recursive: true });

process.exit(failures ? 1 : 0);
