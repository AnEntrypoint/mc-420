'use strict';
const fs = require('fs');
const path = require('path');

const CONTROL = path.join(__dirname, '..', 'src', 'control');
const SHIPPED = /constexpr (?:unsigned|int64_t) (k\w+(?:Ms|Micros)) = pressTime\((\d+)\);/g;

function pressTimesFrom(folder = CONTROL) {
  const found = {};
  for (const name of fs.readdirSync(folder).filter((n) => n.endsWith('.h')))
    for (const [, time, value] of fs.readFileSync(path.join(folder, name), 'utf8').matchAll(SHIPPED)) {
      if (time in found) throw new Error(`two press times are called ${time}`);
      found[time] = Number(value);
    }
  return new Proxy(found, { get(times, time) { if (typeof time === 'string' && !(time in times)) throw new Error(`src/control has no press time ${time}`); return times[time]; } });
}

module.exports = { pressTimesFrom, pressTimes: pressTimesFrom() };
