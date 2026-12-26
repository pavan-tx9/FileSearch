#!/bin/sh
# How often what somebody meant comes first, on three made-up Macs. Lists what doesn't.
#
#   Tests/Ranking/run.sh            all three
#   Tests/Ranking/run.sh academic   one of them
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d "${TMPDIR:-/tmp}/finder-ranking.XXXXXX")
trap 'rm -rf "$out"' EXIT
case $(uname) in Darwin) libs='-framework CoreServices' ;; *) libs='-lpthread -lm' ;; esac
${CC:-cc} -std=gnu11 -O2 -w -I../../Sources/CFinder/include ranking.c $libs -o "$out/ranking"
for who in ${*:-academic developer photographer}; do
    case $who in academic) home=/Users/aki ;; developer) home=/Users/elena ;; photographer) home=/Users/lena ;; *) exit 2 ;; esac
    xz -dc "$who.files.xz" >"$out/files"
    echo "$who:"
    "$out/ranking" "$home" "$out/files" "$who.questions" | tee "$out/found"
    tail -n 1 "$out/found" | sed 's/.*Score \([0-9.]*\)\. .*/\1/' >>"$out/scores"
done
awk '{ sum += $1 } END { printf "Score of all: %.1f\n", sum / NR; exit NR == 3 && sum / NR < 96.5 }' "$out/scores"
