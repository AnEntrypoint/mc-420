import re
import sys

ttl = open(sys.argv[1]).read()
body = ttl[ttl.index('lv2:port'):]
kinds, defaults = {}, []
for block in re.findall(r'\[(.*?)\]', body, re.S):
    at = re.search(r'lv2:index\s+(\d+)', block)
    if not at:
        continue
    i = int(at.group(1))
    control = 'ControlPort' in block
    kinds[i] = 'c' if control else '-' if 'AudioPort' not in block else 'i' if 'InputPort' in block else 'o'
    value = re.search(r'lv2:default\s+([-0-9.e+]+)', block)
    if control and value and float(value.group(1)) != 0.0:
        defaults.append('%d=%s' % (i, value.group(1)))
    if len(sys.argv) > 2:
        name = re.search(r'lv2:symbol\s+"([^"]+)"', block)
        print(i, kinds[i], name.group(1) if name else '', value.group(1) if value else '', file=sys.stderr)
print(''.join(kinds.get(i, '-') for i in range(max(kinds) + 1)), *defaults)
