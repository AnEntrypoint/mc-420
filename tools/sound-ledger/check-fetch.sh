#!/bin/bash
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mkdir -p "$1" && cd "$1" && pwd)
export GIT_CONFIG_GLOBAL=$T/gitconfig GITHUB_REPOSITORY=o/r
unset GIT_CONFIG_COUNT LEDGER_BASE_RUN
printf '[user]\n\tname = t\n\temail = t@localhost\n' > "$GIT_CONFIG_GLOBAL"
mkdir "$T/repo" "$T/bin"
cd "$T/repo"
git init -q
for name in green accepted refused head; do git commit -q --allow-empty -m $name; git rev-parse HEAD > "$T/$name"; done
cat > "$T/bin/gh" <<EOF
#!/bin/bash
case "\$*" in
  *"runs?branch=main"*) [ ! -e "$T/offline" ] || exit 1; echo "$(cat "$T/refused") 3 failure"; [ -e "$T/no-accepted" ] || echo "$(cat "$T/accepted") 2 failure"; echo "$(cat "$T/green") 1 success" ;;
  *"runs/3/artifacts"*) echo sound-render ;;
  *"runs/2/artifacts?per_page"*) echo sound-render; echo sound-ledger-passed ;;
  *"runs/1/artifacts?per_page"*) [ -e "$T/green-expired" ] || echo sound-render ;;
  *"artifacts?name=sound-render"*) echo 5 ;;
  "run download"*) echo "\$3" > "\${@: -1}/commit" ;;
esac
EOF
chmod +x "$T/bin/gh"
export PATH=$T/bin:$PATH
fail=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: $2, not $3"; fail=1; fi; }
bash "$HERE/fetch.sh" parent "$T/base" HEAD
check "a render its ledger refused is no base; the accepted one before it is" "$(cat "$T/base/commit")" 2
touch "$T/no-accepted"
bash "$HERE/fetch.sh" parent "$T/base" HEAD
check "a green run from before the acceptance record counts" "$(cat "$T/base/commit")" 1
touch "$T/green-expired"
code=0; bash "$HERE/fetch.sh" parent "$T/base" HEAD || code=$?
check "with only refused renders the ledger stays red instead of starting over" "$code" 1
touch "$T/offline"
code=0; bash "$HERE/fetch.sh" parent "$T/base" HEAD || code=$?
check "an unreadable run list is an error, not a missing base" "$code" 1
exit "$fail"
