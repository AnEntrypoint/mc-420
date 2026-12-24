const [count, pick] = process.argv.slice(2).map(Number);
let rest = Buffer.alloc(0);
process.stdin.on('data', (data) => {
  rest = rest.length ? Buffer.concat([rest, data]) : data;
  const frames = Math.floor(rest.length / (count * 4));
  const out = Buffer.alloc(frames * 4);
  for (let i = 0; i < frames; i++) rest.copy(out, i * 4, (i * count + pick - 1) * 4, (i * count + pick) * 4);
  process.stdout.write(out);
  rest = Buffer.from(rest.subarray(frames * count * 4));
});
