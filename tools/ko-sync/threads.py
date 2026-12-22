import os
import sys
import time

pid, seconds = int(sys.argv[1]), float(sys.argv[2])
tick = os.sysconf('SC_CLK_TCK')


def sample():
    out = {}
    for t in os.listdir('/proc/%d/task' % pid):
        with open('/proc/%d/task/%s/stat' % (pid, t)) as f:
            s = f.read()
        name, rest = s[s.index('(') + 1:s.rindex(')')], s[s.rindex(')') + 2:].split()
        with open('/proc/%d/task/%s/status' % (pid, t)) as f:
            sw = sum(int(x.split()[1]) for x in f if 'ctxt_switches' in x)
        out[int(t)] = (name, int(rest[11]) + int(rest[12]), sw)
    return out


a = sample()
time.sleep(seconds)
b = sample()
rows = [(100.0 * (b[t][1] - a[t][1]) / tick / seconds, (b[t][2] - a[t][2]) / seconds, t - pid, b[t][0]) for t in b if t in a]
for cpu, sw, off, name in sorted(rows, reverse=True):
    if cpu >= 0.05 or sw >= 1:
        print('%6.2f %% cpu %8.1f switches/s  +%d %s' % (cpu, sw, off, name))
