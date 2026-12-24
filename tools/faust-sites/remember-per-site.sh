#!/bin/sh
set -eu
[ $# -ge 1 ] || { echo "usage: remember-per-site.sh <generated faust .cpp> ..." >&2; exit 2; }
for generated in "$@"; do
  sed -E -i \
    -e 's/std::tan\(/::aloop::rememberedAt<::aloop::TanOf, __COUNTER__>(/g' \
    -e 's/std::sin\(/::aloop::rememberedAt<::aloop::SinOf, __COUNTER__>(/g' \
    -e 's/std::cos\(/::aloop::rememberedAt<::aloop::CosOf, __COUNTER__>(/g' \
    -e 's/std::exp\(/::aloop::rememberedAt<::aloop::ExpOf, __COUNTER__>(/g' \
    -e 's/std::log\(/::aloop::rememberedAt<::aloop::LogOf, __COUNTER__>(/g' \
    -e 's/std::pow\(/::aloop::rememberedPowAt<__COUNTER__>(/g' \
    -e ':bare' \
    -e 's/(^|[^A-Za-z0-9_:.>])tanhf\(/\1::aloop::rememberedAt<::aloop::TanhOf, __COUNTER__>(/' \
    -e 'tbare' \
    "$generated"
  if grep -Eq 'std::(tan|sin|cos|exp|log|pow)\(|(^|[^A-Za-z0-9_:.>])tanhf\(' "$generated"; then
    echo "remember-per-site.sh: a math call in $generated was not rewritten" >&2
    exit 1
  fi
  echo "$generated: $(grep -o '__COUNTER__' "$generated" | wc -l) call sites remembered per site"
done
