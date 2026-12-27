#!/bin/sh
# Builds the library for this computer and tests it: as an app would use it, and its parts from the inside.
#
#   Tests/CFinderTests/run.sh           a minute at most
#   Tests/CFinderTests/run.sh checked   the same with checks of every use of memory, and then of how threads work together
#   Tests/CFinderTests/run.sh use /     how much memory and processor time it takes with that folder. Only reads, says no names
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
if [ "${1:-}" = use ]; then
    build use 'Tests/CFinderTests/use.c Sources/CFinder/finder.c' -O2
    HOME=$out "$out/use" "${2:-/}"
    exit
fi
if [ "${1:-}" = checked ]; then
    build embed 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O1 -fsanitize=address,undefined &
    build parts Tests/CFinderTests/parts.c -O1 -fsanitize=address,undefined &
    build lists 'Tests/CFinderTests/lists.c Sources/CFinder/finder.c' -O1 -fsanitize=address,undefined &
    build duplicates 'Tests/CFinderTests/duplicates.c Sources/CFinder/finder.c' -O1 -fsanitize=address,undefined &
    build threads 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O1 -fsanitize=thread &
    build lists.threads 'Tests/CFinderTests/lists.c Sources/CFinder/finder.c' -O1 -fsanitize=thread &
    build duplicates.threads 'Tests/CFinderTests/duplicates.c Sources/CFinder/finder.c' -O1 -fsanitize=thread &
    all='embed parts lists duplicates threads lists.threads duplicates.threads'
    less=10
else
    build embed 'Tests/CFinderTests/embed.c Sources/CFinder/finder.c' -O2 &
    build parts Tests/CFinderTests/parts.c -O2 &
    build lists 'Tests/CFinderTests/lists.c Sources/CFinder/finder.c' -O2 &
    build duplicates 'Tests/CFinderTests/duplicates.c Sources/CFinder/finder.c' -O2 &
    all='embed parts lists duplicates'
    less=1
fi
wait
for name in $all; do [ -e "$out/$name" ] || { echo "$name can't be built."; exit 1; }; done
# macOS hands over what changed in memory that it got in ways the checker of threads doesn't see.
echo 'race:on_changes' >"$out/fine"
export TSAN_OPTIONS="suppressions=$out/fine"
run() {
    name=$1 folder=$out/files.$1.${2:-}.${4:-}
    shift
    mkdir "$folder"
    # Whoever's home it is, nothing in it is read.
    HOME=$folder "$out/$name" "$folder" "$@" >"$folder.txt" 2>&1 && return
    echo "$name $*:"
    cat "$folder.txt"
    touch "$out/failed"
}
# Looks at how long a search takes, so nothing else runs meanwhile.
run parts fixed
run embed &
[ ! -e "$out/threads" ] || run threads &
run parts random $((5000 / less)) &
run parts follow $((40 / less)) &
run parts damage $((60 / less)) &
# Each waits now and then until what it made isn't new any more.
for first in 0 4 8 12 16 20 24 28; do run parts totals 4 $first & done
for name in $all; do
    case $name in
    lists*) for what in sizes lists threads; do run "$name" $what & done ;;
    duplicates*) run "$name" fixed & run "$name" room & run "$name" random $((100 / less)) & ;;
    esac
done
wait
[ ! -e "$out/failed" ] && echo 'All fine.'
