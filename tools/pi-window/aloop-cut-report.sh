#!/bin/sh
set -eu
PRE0="$1"; PRE1="$2"; POST0="$3"; POST1="$4"
val() { grep -o "\"$2\": *[^,}]*" "$1" | head -1 | sed "s/^\"[^\"]*\": *//" | tr -d " "; }
for f in "$PRE0" "$PRE1" "$POST0" "$POST1"; do [ -s "$f" ] || { echo "missing status snapshot $f" >&2; exit 2; }; done
p0l=$(val "$PRE0" late); p1l=$(val "$PRE1" late)
q0l=$(val "$POST0" late); q1l=$(val "$POST1" late)
p0c=$(val "$PRE0" xruns_capture); p1c=$(val "$PRE1" xruns_capture); p0p=$(val "$PRE0" xruns_playback); p1p=$(val "$PRE1" xruns_playback)
q0c=$(val "$POST0" xruns_capture); q1c=$(val "$POST1" xruns_capture); q0p=$(val "$POST0" xruns_playback); q1p=$(val "$POST1" xruns_playback)
p0a=$(val "$PRE0" audio_samples); p1a=$(val "$PRE1" audio_samples); q0a=$(val "$POST0" audio_samples); q1a=$(val "$POST1" audio_samples)
pv0=$(val "$PRE0" voices); pv1=$(val "$PRE1" voices); qv0=$(val "$POST0" voices); qv1=$(val "$POST1" voices)
pd=$(val "$PRE1" load); qd=$(val "$POST1" load)
ready=$(val "$POST1" ready); thr=$(val "$POST1" threaded); shed=$(val "$POST1" shed)
pre_late=$((p1l - p0l)); post_late=$((q1l - q0l))
pre_xc=$((p1c - p0c)); pre_xp=$((p1p - p0p)); post_xc=$((q1c - q0c)); post_xp=$((q1p - q0p))
pre_s=$(awk -v a="$p0a" -v b="$p1a" "BEGIN{printf \"%.2f\", (b-a)/48000}")
post_s=$(awk -v a="$q0a" -v b="$q1a" "BEGIN{printf \"%.2f\", (b-a)/48000}")
echo "PRE  audio_s=$pre_s late=$pre_late xrun_capture=$pre_xc xrun_playback=$pre_xp voices=$pv0->$pv1 load_end=$pd"
echo "POST audio_s=$post_s late=$post_late xrun_capture=$post_xc xrun_playback=$post_xp voices=$qv0->$qv1 load_end=$qd"
echo "WITNESS late_delta pre=$pre_late post=$post_late | xrun_120s pre=$((pre_xc + pre_xp)) post=$((post_xc + post_xp)) | synth ready=$ready threaded=$thr shed=$shed"
