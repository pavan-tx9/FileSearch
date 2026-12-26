#!/bin/sh
# Builds the library for this computer and tests it: as an app would use it, and its parts from the inside.
#
#   Tests/CFinderTests/run.sh           a minute at most
#   Tests/CFinderTests/run.sh checked   the same with checks of every use of memory, and then of how threads work together
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/finder-test.XXXXXX")
trap 'rm -rf "$out"' EXIT
case $(uname) in Darwin) libs='-framework CoreServices' ;; *) libs='-lpthread -lm' ;; esac
build() {
    name=$1 file=$2
    shift 2
    ${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -g "$@" -ISources/CFinder/include -ISources/CFinder $file $libs -o "$out/$name"
}
if [ "${1:-}" = checked ]; then
    build embed 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O1 -fsanitize=address,undefined &
    build parts Tests/CFinderTests/parts.c -O1 -fsanitize=address,undefined &
    build threads 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O1 -fsanitize=thread &
    less=10
else
    build embed 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O2 &
    build parts Tests/CFinderTests/parts.c -O2 &
    less=1
fi
wait
# macOS hands over what changed in memory that it got in ways the checker of threads doesn't see.
echo 'race:on_changes' >"$out/fine"
export TSAN_OPTIONS="suppressions=$out/fine"
run() {
    name=$1 folder=$out/files.$1.${2:-}
    shift
    mkdir "$folder"
    # Whoever's home it is, nothing in it is read.
    HOME=$folder "$out/$name" "$folder" "$@" >"$folder.txt" 2>&1 && return
    echo "$name $*:"
    cat "$folder.txt"
    touch "$out/failed"
}
run embed &
[ ! -e "$out/threads" ] || run threads &
run parts fixed &
run parts random $((5000 / less)) &
run parts follow $((40 / less)) &
run parts damage $((60 / less)) &
wait
[ ! -e "$out/failed" ] && echo 'All fine.'
