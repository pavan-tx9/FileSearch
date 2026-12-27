# FileSearch

Finds files and folders by name as they are typed, on the whole computer. A small C library with a Swift API, for macOS 13 and Linux.

- **It gives what is meant.** `de` finds Desktop, `vscode` finds Visual Studio Code, and typos are fine.
- **It is fast.** Searching 200,000 files takes less than a tenth of a millisecond on average.
- **It stays up to date** while someone searches, and uses no processor time when nobody does.
- **It is only C and one Swift file.** Nothing to install, and it never uses the network.

## Swift

Add `https://github.com/pavan-tx9/FileSearch` in Xcode under File > Add Package Dependencies.

```swift
import FileSearch

let search = try FileSearch()              // one, for as long as the app runs
search.changed = { searchAgain() }         // there is something new to find

search.begin()                             // the search field appears

task?.cancel()                             // for each letter: stop the search before
task = Task {
    guard let found = await search.results("invoice pdf") else { return }
    for hit in found.hits { print(hit.name, hit.path, hit.highlights) }
}

// only files up to 5 MB, changed in the last week
await search.results("invoice", filter: .init(maximumSize: 5_000_000, changedSince: .now - 7 * 86_400))

search.end()                               // the search field is gone

search.opened(url)                         // the user opened this: it comes first from now on
search.touched(folder)                     // the app changed something in here: it is found at once
```

[Examples/SwiftUI](Examples/SwiftUI) is a small app that uses it.

## C

Compile `Sources/CFinder/finder.c`. The other files next to it are parts of it.

```sh
cc -O2 -c -ISources/CFinder/include Sources/CFinder/finder.c
```

Link with `-framework CoreServices` on a Mac, and with `-lpthread -lm` on Linux. CMake works too. [finder.h](Sources/CFinder/include/finder.h) explains every function, and [Examples/C](Examples/C) shows how they go together.

## Permissions on a Mac

Desktop, Documents and Downloads are left out until the app says that it may read them, so that macOS doesn't ask in the middle of a search:

```swift
let search = try FileSearch(allowed: [.desktop, .documents, .downloads])
search.allow(.documents)                   // or later
```

With Full Disk Access, everything is searched without that. An app in the sandbox can only search folders its user chose, given as `root`.

## What can be typed

| Typed | Finds |
|---|---|
| `inv berlin` | What has both, in the name or in a folder above |
| `vsc` | A few letters of each word |
| `photo`, `video` | Also `.jpg`, `.mp4` and the like |
| `src/main`, `~/Documents` | By folder |
| `'word` | Exactly this |
| `^/etc`, `.pdf$` | The path starts or ends with it |
| `!draft` | Without this |
| `mov \| mp4` | Either |

## Benchmarks

**Does it find the right file?** Out of 100 searches, how often the file someone meant came first, how often it was in the first ten, and how long a typical search took:

| Library | Came first | In the first ten | Time |
|---|---|---|---|
| **FileSearch** | **92** | **97** | **0.03 ms** |
| [fsearch](https://github.com/noahdunnagan/fsearch) | 83 | 92 | 0.08 ms |
| [skim](https://github.com/skim-rs/skim) | 79 | 94 | 45 ms |
| [fzf](https://github.com/junegunn/fzf) | 78 | 89 | 13 ms |
| [nucleo](https://github.com/helix-editor/nucleo) | 78 | 88 | 3.4 ms |
| [fzy](https://github.com/jhawthorn/fzy) | 69 | 78 | 1.5 ms |
| [frizbee](https://github.com/saghen/frizbee) | 68 | 86 | 3.5 ms |
| [fff](https://github.com/dmtrKovalenko/fff) | 65 | 85 | 5.9 ms |

A screen draws a new picture about every 16 ms, so anything quicker than that feels instant.

These are 625 searches on made-up computers of 160,000 to 340,000 files, set up by the author of FileSearch, with a version shortly before 1.0.0. Most of the others are made to search any list of text and know nothing about files.

**What does it cost?** With 200,000 files on an ordinary desktop (Linux, Intel Core i5-14400):

| What | How much |
|---|---|
| Slowest search of 403 | 1.4 ms |
| Reading the disk the first time | about 0.4 seconds, longer right after the computer starts |
| Starting again later | 0.05 seconds |
| Memory while someone searches | 37 MB |
| Memory the rest of the time | 9 MB |

On a Mac with 2.4 million files, three searches took 0.2 to 0.8 ms. `Tests/Ranking/run.sh` measures FileSearch again.

## Try it

```sh
swift run -c release try-search
```

## What it doesn't do

It doesn't look inside files, and it doesn't search servers or other disks, unless a disk is given as `root`.

## Licence

[MIT](LICENSE). The project doesn't take contributions. The tables in `letters_data.h` were made from the Unicode Character Database, © Unicode, Inc., under the [Unicode License V3](https://www.unicode.org/license.txt).
