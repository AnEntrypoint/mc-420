#!/bin/bash
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
HOOK=${2:-$HERE/post-commit}
[ $# -ge 1 ] || { echo "usage: tools/git-hooks/check.sh <empty scratch dir> [hook to judge]" >&2; exit 2; }
mkdir -p "$1"
T=$(cd "$1" && pwd)
export GIT_CONFIG_GLOBAL=$T/gitconfig GIT_CONFIG_SYSTEM=/dev/null ALOOP_PUSH_PAUSE=0.2 ALOOP_PUSH_TRIES=20
unset GIT_CONFIG_COUNT GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
printf '[user]\n\tname = writer\n\temail = writer@localhost\n[init]\n\tdefaultBranch = main\n[gc]\n\tauto = 0\n' > "$GIT_CONFIG_GLOBAL"
SHARED=$T/shared
AWAY=$T/away
COMMITS=8
fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
state() { (cd "$SHARED" && sha256sum .git/index && git diff --cached | sha256sum && find . -path ./.git -prune -o -type f -printf '%p %T@ %i\n' | sort && find . -path ./.git -prune -o -type f -print0 | sort -z | xargs -0 sha256sum); }
foreign_push() { (cd "$AWAY" && git pull -q --rebase origin main && echo "$2" >> "$1" && git commit -qm "away: $2" -- "$1" && for _ in $(seq 1 200); do git push -q origin main && exit 0; git pull -q --rebase origin main; done; exit 1) > "$T/away.log" 2>&1; }

git init -q --bare "$T/origin.git"
git clone -q "$T/origin.git" "$SHARED" 2> /dev/null
cd "$SHARED" || exit 1
mkdir a b other
for f in a/file b/file other/unfinished other/staged other/foreign; do printf 'one\ntwo\nthree\n' > "$f"; done
git add . && git commit -qm start && git push -q origin main
git clone -q "$T/origin.git" "$AWAY"
echo "an edit nobody committed" >> other/unfinished
echo "an edit somebody staged" >> other/staged
git add other/staged
echo "a new file nobody added" > other/new

foreign_push other/foreign first
git commit -qm "a pathspec commit" --allow-empty --only
before=$(state)
"$HOOK" > "$T/reject.log" 2>&1 || sh "$HOOK" > "$T/reject.log" 2>&1
check "after a rejected push the index and every file keep their bytes, times and inodes" '[ "$before" = "$(state)" ]'
check "and the commit is on origin beside the foreign one" 'git -C "$T/origin.git" merge-base --is-ancestor "$(git rev-parse HEAD)" main && [ "$(git -C "$T/origin.git" show main:other/foreign | tail -1)" = first ]'
check "and the message says the checkout lacks commits" 'grep -q "git merge --ff-only origin/main" "$T/reject.log"'

install -m 755 "$HOOK" .git/hooks/post-commit
others=$(sha256sum other/unfinished other/staged other/new; git diff --cached | sha256sum)
writer() {
  for i in $(seq 1 "$COMMITS"); do
    echo "$1 $i" >> "$1/file"
    for _ in $(seq 1 200); do git commit -qm "$1 $i" -- "$1/file" >> "$T/$1.log" 2>&1 && break; sleep 0.05; done
  done
}
writer a & one=$!
writer b & two=$!
for i in 1 2 3 4; do foreign_push other/foreign "during $i" || echo "the foreign clone could not push $i"; done
wait "$one" "$two"
published() { git -C "$T/origin.git" log --format=%s main; }
count=$(published | grep -c "^[ab] [0-9]*$")
check "two writers and a foreign clone at once: origin has all $((2 * COMMITS)) commits ($count)" '[ "$count" -eq $((2 * COMMITS)) ]'
check "origin's files hold every line of both writers" '[ "$(git -C "$T/origin.git" show main:a/file | grep -c "^a ")" -eq $COMMITS ] && [ "$(git -C "$T/origin.git" show main:b/file | grep -c "^b ")" -eq $COMMITS ]'
check "and every line of the foreign clone" '[ "$(git -C "$T/origin.git" show main:other/foreign | grep -c during)" -eq 4 ]'
check "the uncommitted, staged and untracked edits are as they were" '[ "$others" = "$(sha256sum other/unfinished other/staged other/new; git diff --cached | sha256sum)" ]'
check "nothing was stashed and no rebase or temporary ref is left" '[ -z "$(git stash list)" ] && [ ! -e .git/rebase-merge ] && [ -z "$(git for-each-ref refs/post-commit)" ]'
git fetch -q origin
git merge -q --ff-only origin/main > "$T/ff.log" 2>&1
check "git merge --ff-only takes the foreign commits in and keeps those edits" '[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] && [ "$others" = "$(sha256sum other/unfinished other/staged other/new; git diff --cached | sha256sum)" ]'

(cd "$AWAY" && git pull -q --rebase origin main && sed -i 's/^two$/theirs/' b/file && git commit -qam "away: conflict" && git push -q origin main)
sed -i 's/^two$/ours/' b/file
git commit -qm "b conflicts" -- b/file > "$T/conflict.log" 2>&1
check "a conflict is said aloud with the file, and nothing is pushed" 'grep -q "NOT PUSHED.*b/file" "$T/conflict.log" && ! grep -qx "b conflicts" <(published)'
sed -i 's/^ours$/theirs/' b/file
git commit -qm "b agrees" -- b/file > "$T/agree.log" 2>&1
check "a later commit that agrees with origin pushes both" 'grep -qx "b conflicts" <(published) && grep -qx "b agrees" <(published)'

mv "$T/origin.git" "$T/gone.git"
echo offline >> a/file
ALOOP_PUSH_TRIES=2 git commit -qm "a offline" -- a/file > "$T/offline.log" 2>&1
mv "$T/gone.git" "$T/origin.git"
check "an unreachable origin is said aloud" 'grep -q "NOT PUSHED" "$T/offline.log"'
echo online >> a/file
git commit -qm "a online" -- a/file > "$T/online.log" 2>&1
check "and the next commit pushes both" 'grep -qx "a offline" <(published) && grep -qx "a online" <(published)'
check "the uncommitted edits survived all of it" '[ "$others" = "$(sha256sum other/unfinished other/staged other/new; git diff --cached | sha256sum)" ]'
exit "$fail"
