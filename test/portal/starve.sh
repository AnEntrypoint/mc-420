#!/bin/sh
set -u
for _core in 1 2 3; do
    taskset -c "$_core" chrt -f 90 sh -c 'while :; do turns=0; while [ "$turns" -lt 100000 ]; do turns=$((turns + 1)); done; sleep 0.3; done' &
done
wait
