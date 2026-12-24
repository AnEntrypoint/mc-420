#!/bin/bash
set -euo pipefail
[ $# -ge 3 ] || { echo "usage: tools/sound-ledger/fetch.sh parent <dest> <commit> | reference <dest> <commit>" >&2; exit 2; }
WHAT=$1; DEST=$2; COMMIT=$3
REPO=${GITHUB_REPOSITORY:?GITHUB_REPOSITORY names the repository}
ANCESTORS=${LEDGER_ANCESTORS:-300}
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
    timeout 120 gh api "repos/$REPO/actions/workflows/pipeline.yml/runs?branch=main&status=completed&per_page=100" -q '.workflow_runs[] | "\(.head_sha) \(.id) \(.conclusion)"' > "$DEST/runs" \
      || { echo "the completed pipeline runs could not be listed" >&2; exit 1; }
    git rev-list --first-parent --max-count="$ANCESTORS" "$COMMIT~1" > "$DEST/ancestors"
    refused=0
    while read -r sha; do
      while read -r _ run conclusion; do
        names=$(timeout 60 gh api "repos/$REPO/actions/runs/$run/artifacts?per_page=100" -q '.artifacts[] | select(.expired | not) | .name') \
          || { echo "the artifacts of run $run could not be listed" >&2; exit 1; }
        grep -qx sound-render <<< "$names" || continue
        if [ "$conclusion" != success ] && ! grep -qx sound-ledger-passed <<< "$names"; then
          echo "run $run of $sha has a render its ledger did not accept"
          refused=1
          continue
        fi
        rm -f "$DEST/runs" "$DEST/ancestors"
        download_render "$run" || { echo "the render of run $run could not be fetched" >&2; exit 1; }
        exit 0
      done < <(grep "^$sha " "$DEST/runs")
    done < "$DEST/ancestors"
    rm -f "$DEST/runs" "$DEST/ancestors"
    [ "$refused" = 0 ] || { echo "every render of the last $ANCESTORS first-parent ancestors of $COMMIT was refused by its ledger: rig.yml's base-run names one to judge against" >&2; exit 1; }
    echo "no sound-render in the last $ANCESTORS first-parent ancestors of $COMMIT" >&2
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
