#!/bin/bash
set -euo pipefail
[ $# -ge 3 ] || { echo "usage: tools/sound-ledger/fetch.sh parent <dest> <commit> | reference <dest> <commit>" >&2; exit 2; }
WHAT=$1; DEST=$2; COMMIT=$3
REPO=${GITHUB_REPOSITORY:?GITHUB_REPOSITORY names the repository}
WORKFLOWS=${LEDGER_WORKFLOWS:-pipeline.yml}
rm -rf "$DEST"
mkdir -p "$DEST"

download_render() {
  local run=$1
  [ -n "$(timeout 60 gh api "repos/$REPO/actions/runs/$run/artifacts?name=sound-render" -q '.artifacts[] | select(.expired | not) | .id')" ] || return 1
  timeout 600 gh run download "$run" -R "$REPO" -n sound-render -D "$DEST"
}

case $WHAT in
  parent)
    if [ -n "${LEDGER_BASE_RUN:-}" ]; then
      download_render "$LEDGER_BASE_RUN" || { echo "run $LEDGER_BASE_RUN has no sound-render artifact" >&2; exit 3; }
      exit 0
    fi
    for sha in $(git rev-list --first-parent --max-count="${LEDGER_ANCESTORS:-30}" "$COMMIT~1"); do
      for workflow in $WORKFLOWS; do
        for run in $(timeout 60 gh api "repos/$REPO/actions/workflows/$workflow/runs?head_sha=$sha&status=completed&per_page=10" -q '.workflow_runs[].id' 2>/dev/null || true); do
          if download_render "$run"; then
            exit 0
          fi
        done
      done
    done
    echo "no sound-render in the last ${LEDGER_ANCESTORS:-30} first-parent ancestors of $COMMIT" >&2
    exit 3
    ;;
  reference)
    timeout 600 gh release download "sound-ref-$COMMIT" -R "$REPO" -p sound-render.tar -D "$DEST" || exit 3
    tar -xf "$DEST/sound-render.tar" -C "$DEST"
    rm -f "$DEST/sound-render.tar"
    ;;
  *)
    echo "unknown: $WHAT" >&2
    exit 2
    ;;
esac
