# Performance

## Figures

Measured in December 2026 with version 1.0.0 on Linux, with an Intel Core i5-14400 and an SSD, on made-up computers with about 200,000 files and folders and 403 questions somebody might type. One thread does each search.

| | |
|---|---|
| A search, on average | 0.03 to 0.09 ms |
| The slowest of the 403 | 1.4 ms |
| Reading everything the first time | 0.3 to 0.4 s, with the names in the memory of the system. From a cold disk it takes longer. |
| Starting from the saved list | 0.05 s |
| Memory while someone searches | 37 MB |
| Memory after that | 9 MB |
| Processor time while nobody searches | none that could be measured |
| On the disk | 3.7 MB |

On a Mac with Apple silicon, a build machine of GitHub with 2.4 million files and folders, three searches took 0.2 to 0.8 ms.

Memory and start grow with the number of files, and searches hardly do. The strangest input, such as eight single letters or a page of pasted text, takes up to a tenth of a second here, and longer with millions of files.

A debug build of an app compiles the library without optimization. It is about half as fast then, which nobody notices.

## Compared with others

Before 1.0.0, all searchers were run on three made-up computers with all their files, and on questions with the answers that were expected: 625 in all. Files and questions were fixed before anything ran. The score is out of 100, for how often the right one comes first, in the first five and in the first ten, and a smaller part for speed.

| | First | Second | Third | Average |
|---|---|---|---|---|
| **FileSearch** | 96.9 | 98.7 | 95.1 | **96.9** |
| [fsearch](https://github.com/noahdunnagan/fsearch) | 89.8 | 93.6 | 89.5 | 91.0 |
| nucleo | 79.8 | 82.5 | 84.4 | 82.2 |
| fzf | 77.9 | 80.0 | 81.2 | 79.7 |
| frizbee | 74.2 | 80.9 | 82.1 | 79.1 |
| skim | 77.6 | 79.3 | 80.1 | 79.0 |
| fzy | 72.1 | 75.1 | 81.5 | 76.2 |
| fff | 75.7 | 77.9 | 74.0 | 75.9 |

Don't make too much of it:

- The comparison was set up by those who made FileSearch, and part of the questions were on made-up computers it had been tuned on.
- Most of the others are made for something else. fzf, skim, fzy, nucleo and frizbee match any list of lines, and know nothing of files, folders or what is junk. They are very good at that.
- Only FileSearch and fsearch were told how large and old files are.
- FileSearch was changed after that, partly because of what these questions showed. The new version hasn't been tested on questions nobody had seen.

## Measure it yourself

```sh
Tests/Ranking/run.sh                        # how often the right one comes first, and how long it takes
swift run -c release try-search             # on your own computer
```
