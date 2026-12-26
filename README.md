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

200,000 files on Linux, Intel Core i5-14400, one thread for each search:

| Measured | Result |
|---|---|
| Average search | 0.03 to 0.09 ms |
| Slowest of 403 searches | 1.4 ms |
| First read of the disk | 0.3 to 0.4 s, if the system has it in memory |
| Start from the saved list | 0.05 s |
| Memory while searching | 37 MB |
| Memory afterwards | 9 MB |

On a Mac with 2.4 million files, three searches took 0.2 to 0.8 ms.

Compared with others, on 625 questions about made-up computers. The score is mostly how often the right file comes first or near it, and partly speed:

| Library | Score of 100 | Typical search |
|---|---|---|
| **FileSearch** | **96.9** | **0.03 ms** |
| [fsearch](https://github.com/noahdunnagan/fsearch) | 91.0 | 0.09 ms |
| [nucleo](https://github.com/helix-editor/nucleo) | 82.2 | 3.1 ms |
| [fzf](https://github.com/junegunn/fzf) | 79.7 | 13 ms |
| [frizbee](https://github.com/saghen/frizbee) | 79.1 | 4.3 ms |
| [skim](https://github.com/skim-rs/skim) | 79.0 | 61 ms |
| [fzy](https://github.com/jhawthorn/fzy) | 76.2 | 1.5 ms |
| [fff](https://github.com/dmtrKovalenko/fff) | 75.9 | 11 ms |

This was set up by the author of FileSearch, with a version shortly before 1.0.0. Most of the others match any list of lines and know nothing about files. `Tests/Ranking/run.sh` measures FileSearch again.

## Try it

```sh
swift run -c release try-search
```

## What it doesn't do

It doesn't look inside files, and it doesn't search servers or other disks, unless a disk is given as `root`.

## Licence

[MIT](LICENSE). The project doesn't take contributions. The tables in `letters_data.h` were made from the Unicode Character Database, © Unicode, Inc., under the [Unicode License V3](https://www.unicode.org/license.txt).
