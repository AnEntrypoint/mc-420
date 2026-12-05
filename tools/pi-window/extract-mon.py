import base64, gzip, sys, zlib
text = open(sys.argv[1], errors='replace').read()
start = text.index('== mon\n') + len('== mon\n')
end = text.index('== end', start)
blob = ''.join(l for l in text[start:end].splitlines() if l and not l.startswith('==') and not l.startswith('{') and 'ssh rc' not in l)
raw = base64.b64decode(blob)
open(sys.argv[2], 'wb').write(raw)
print(sys.argv[1], 'decoded bytes', len(raw), 'gzip', raw[:2].hex())
