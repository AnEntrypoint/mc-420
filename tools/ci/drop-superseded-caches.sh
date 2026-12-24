#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: drop-superseded-caches.sh <key prefix> <key to keep>" >&2; exit 2; }
PREFIX=$1
KEEP=$2
gh api -X GET "repos/$GITHUB_REPOSITORY/actions/caches" -f key="$PREFIX" -f ref=refs/heads/main -f per_page=100 \
  -q ".actions_caches[] | select(.key != \"$KEEP\") | [.id, .key, .size_in_bytes] | @tsv" |
while IFS="$(printf '\t')" read -r id key size; do
  gh api -X DELETE "repos/$GITHUB_REPOSITORY/actions/caches/$id" > /dev/null && echo "dropped $key ($size bytes)"
done
