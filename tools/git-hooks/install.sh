#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
HOOKS=$(cd "$HERE" && git rev-parse --path-format=absolute --git-path hooks)
mkdir -p "$HOOKS"
install -m 755 "$HERE/post-commit" "$HOOKS/.post-commit.new"
mv -f "$HOOKS/.post-commit.new" "$HOOKS/post-commit"
echo "installed $HOOKS/post-commit"
