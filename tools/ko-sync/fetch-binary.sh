#!/bin/bash
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: tools/ko-sync/fetch-binary.sh <commit> <dest dir>" >&2; exit 2; }
COMMIT=$(git rev-parse "$1^{commit}"); DEST=$2
REPO=${GITHUB_REPOSITORY:?GITHUB_REPOSITORY names the repository}
BINARY_SOURCES="src effects/home/faust tools/surge tools/ci/build-aloop.sh"
mkdir -p "$DEST"
for sha in $(git rev-list --first-parent --max-count="${KO_BINARY_ANCESTORS:-40}" "$COMMIT"); do
  for workflow in pipeline.yml build-binary.yml; do
    for run in $(timeout 60 gh api "repos/$REPO/actions/workflows/$workflow/runs?head_sha=$sha&status=completed&per_page=10" -q '.workflow_runs[].id' 2>/dev/null || true); do
      if timeout 600 gh run download "$run" -R "$REPO" -n aloop-aarch64-musl -D "$DEST" 2> /dev/null; then
        chmod 755 "$DEST/aloop"
        if [ "$sha" != "$COMMIT" ]; then
          if ! git diff --quiet "$sha" "$COMMIT" -- $BINARY_SOURCES; then
            echo "::error::$COMMIT has no built aloop, and the newest ancestor that has one, $sha, was built from other sources ($BINARY_SOURCES differ). Run the pipeline for $COMMIT first." >&2
            exit 4
          fi
          echo "::warning::$COMMIT has no built aloop; this is the one of its ancestor $sha, built from the same sources" >&2
        fi
        echo "$sha $workflow $run"
        exit 0
      fi
    done
  done
done
echo "no aloop-aarch64-musl artifact for $COMMIT or its last ${KO_BINARY_ANCESTORS:-40} first-parent ancestors" >&2
exit 3
