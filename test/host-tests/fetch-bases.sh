#!/bin/sh
set -u
cd "$(dirname "$0")/../.." || exit 1
BEFORE=${1:-}
case "$BEFORE" in
  "" | 0000000000000000000000000000000000000000) BEFORE=$(git rev-parse HEAD^ 2> /dev/null || true) ;;
esac
set --
while IFS='=' read -r key sha; do
  case "$key" in ALOOP_*_BASE) set -- "$@" "$sha" ;; esac
done < test/host-tests/bases.env
git fetch -q --no-tags --depth=1 origin "$@" ${BEFORE:+"$BEFORE"} || git fetch -q --no-tags --depth=1 origin "$@" || exit 1
if [ -z "$BEFORE" ] || ! git cat-file -e "$BEFORE^{commit}" 2> /dev/null; then
  BEFORE=$(git rev-parse HEAD^ 2> /dev/null || git rev-parse HEAD)
  echo "::notice::the pushed-before commit is not fetchable; the before-and-after checks compare against $BEFORE"
fi
echo "before-and-after checks compare against $BEFORE"
[ -z "${GITHUB_ENV:-}" ] || echo "ALOOP_TEST_BEFORE=$BEFORE" >> "$GITHUB_ENV"
