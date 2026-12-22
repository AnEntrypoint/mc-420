#!/bin/sh
set -u
for _core in 1 2 3; do
    taskset -c "$_core" chrt -f 90 sh -c 'while :; do timeout 0.03 sh -c "while :; do :; done"; sleep 0.3; done' &
done
wait
