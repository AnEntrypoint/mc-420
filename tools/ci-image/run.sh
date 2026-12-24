#!/bin/sh
set -eu
RUN_AS_RUNNER=1
EXTRA_NAMES=""
while [ $# -gt 1 ]; do
  case "$1" in
    --root) RUN_AS_RUNNER=0; shift;;
    -e) EXTRA_NAMES="$EXTRA_NAMES $2"; shift 2;;
    *) break;;
  esac
done
[ $# -eq 1 ] || { echo "usage: tools/ci-image/run.sh [--root] [-e NAME]... '<shell command>'" >&2; exit 2; }
[ -n "${CI_IMAGE:-}" ] || { echo "tools/ci-image/run.sh: CI_IMAGE is not set; run the ci-image action first" >&2; exit 2; }
COMMAND=$1
WORK=$(pwd)
set -- --rm --hostname aloop-ci -w "$WORK" -v "$WORK:$WORK" --tmpfs /dev/shm:rw,nosuid,nodev,exec,size=1g
if [ "$RUN_AS_RUNNER" = 1 ]; then
  set -- "$@" "--user=$(id -u):$(id -g)"
fi
for dir in "${GITHUB_WORKSPACE:-}" "${RUNNER_TEMP:-}"; do
  if [ -n "$dir" ] && [ -d "$dir" ] && [ "$dir" != "$WORK" ]; then
    set -- "$@" -v "$dir:$dir"
  fi
done
for file in "${GITHUB_STEP_SUMMARY:-}" "${GITHUB_OUTPUT:-}" "${GITHUB_ENV:-}" "${GITHUB_PATH:-}"; do
  if [ -n "$file" ] && [ -e "$file" ]; then
    set -- "$@" -v "$file:$file"
  fi
done
for name in $(env | sed -n 's/^\(\(GITHUB\|RUNNER\|CCACHE\|ALOOP\|KO\)_[A-Za-z0-9_]*\)=.*/\1/p') $EXTRA_NAMES; do
  set -- "$@" -e "$name"
done
exec docker run "$@" -e HOME=/tmp -e CI=true -e CCACHE_DIR="${CCACHE_DIR:-$WORK/.ccache}" \
  -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0='*' \
  "$CI_IMAGE" sh -euc "$COMMAND"
