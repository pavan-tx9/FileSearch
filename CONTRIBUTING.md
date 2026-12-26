# Contributing

Problems and ideas are welcome as issues. For a wrong result, say what was typed, what came first, and what should have.

## Test

```sh
Tests/CFinderTests/run.sh            # the C part, from the outside and the inside. About half a minute.
Tests/CFinderTests/run.sh checked    # the same with checks of memory and threads
swift test                           # what Swift adds
Tests/Ranking/run.sh                 # whether what is meant comes first
```

All of them run for each change, on macOS and Linux.

| | |
|---|---|
| `Tests/CFinderTests/embed.c` | Uses the library as an app does: files come and go, disks disappear, lists are damaged |
| `Tests/CFinderTests/parts.c` | Tests the parts. Fast ways to search are compared with slow and simple ones, on thousands of random lists. |
| `Tests/Ranking` | Three made-up Macs, and 403 questions with what somebody wanted |

## Change what comes first

It is easy to make one search better and ten others worse. So:

1. Run `Tests/Ranking/run.sh` and keep the output.
2. Change a price or a rule. The prices are in `Sources/CFinder/standing.h`.
3. Run it again, and compare. The score of all shouldn't go down.
4. Add the search that was wrong to `test_meant` in `parts.c`.

A `.files.xz` has a line for each file: the number of the line of its folder or -1, what it is (0 folder, 1 file, 2 link), its size, when it was changed, and its name. A `.questions` has what was typed and then one or more right answers, separated by tabs.

## Style

- C11 with GNU extensions, for Clang and GCC, without warnings, and nothing to install.
- It is one unit: a new part is a `.h` that `finder.c` includes, and everything in it is `static`.
- Comments say why, in plain words. What isn't obvious from the code is worth a line.
- Whatever changes for apps belongs into `finder.h`, `FileSearch.swift`, the guides and `CHANGELOG.md`.
