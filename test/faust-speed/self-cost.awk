function remember(spec,    id, rest) {
  if (match(spec, /^\([0-9]+\)/)) {
    id = substr(spec, RSTART, RLENGTH)
    rest = substr(spec, RLENGTH + 1)
    sub(/^ /, "", rest)
    if (rest != "") names[id] = rest
    return names[id]
  }
  return spec
}
/^cfn=/ { remember(substr($0, 5)); next }
/^fn=/ { fn = remember(substr($0, 4)); skip = 0; next }
/^calls=/ { skip = 1; next }
/^[0-9+*-]/ {
  if (skip) { skip = 0; next }
  self[fn] += $2
  next
}
END {
  for (f in self) printf "%d\t%s\n", self[f], f
}
