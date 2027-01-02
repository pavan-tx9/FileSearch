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

// a short list: only what is likely to be meant, and nothing that is hidden or that programs keep for themselves
await search.results("invoice", filter: .init(hasPrograms: false, isLikely: true, hasHidden: false), most: 7)

search.end()                               // the search field is gone

search.opened(url)                         // the user opened this: it comes first from now on
search.forgetOpened()                      // and that is forgotten again
search.touched(folder)                     // the app changed something in here: it is found at once
```

[Examples/SwiftUI](Examples/SwiftUI) is a small app that uses it.

## Folder sizes

```swift
let total = await search.total(of: folder)          // size, files, and whether that is all: isComplete
let shown = await search.contents(of: folder)       // all that is right in it, each folder with its total
```

The total of a folder is there at once, and it follows what changes on the disk: ask again when `changed` is called. `size` is the length of the files, as it is shown next to each of them, and `room` leaves out what of that isn't on the disk, such as the empty part of a disk image or what is only in the cloud. A file with several names (hard links) counts once: in each folder that has any of them, and in a list only one of them has its `room`, so a map that adds up the files is right. If something in there may not be read, `isComplete` is false.

It is right within three seconds, or at once after `touched`. Linux doesn't tell when a file is written to in place. That is noticed for the thousand files that changed last, and for any other one after `touched` with its folder. With millions of files, changes take longer to be noticed.

## The biggest and the newest

```swift
await search.list(.biggest, filter: .init(kind: .file))                      // the 100 biggest files
await search.list(.biggest, filter: .init(below: home, kind: .folder))       // the biggest folders in one
await search.list(.newest, filter: .init(kind: .file), most: 20)             // what changed last
```

## Duplicates

```swift
let task = Task {
    let found = await search.duplicates(filter: .init(minimumSize: 1_000_000)) { part in
        print("\(Int(part * 100)) %")
    }
    for group in found?.groups ?? [] { print(group.room, group.paths) }
}
task.cancel()                                       // ends it at once
```

This reads the files, but only when it is called. All that is in them is compared, not just a hash. Nothing is ever deleted. Hard links to one file are no duplicates, a file that changes meanwhile is left out, and what is only in the cloud isn't fetched.

`room` is what goes free at least when all but one of a group are deleted. A copy that was made in Finder is mostly a clone, which shares its room with the first one, and so it isn't counted. Linux has clones on some disks (btrfs, XFS), too, but there FileSearch can't tell, and `room` may be too much.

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
| **FileSearch** 1.3.7 | **89** | **97** | **0.02 ms** |
| [fsearch](https://github.com/noahdunnagan/fsearch) 0.2.2 | 77 | 88 | 0.19 ms |
| [skim](https://github.com/skim-rs/skim) 6.0.1 | 69 | 80 | 30 ms |
| [fzf](https://github.com/junegunn/fzf) 0.77.0 | 68 | 82 | 17 ms |
| [nucleo](https://github.com/helix-editor/nucleo) 0.5.0 | 68 | 81 | 5.2 ms |
| [frizbee](https://github.com/saghen/frizbee) 0.13.0 | 59 | 72 | 4.0 ms |
| [fzy](https://github.com/jhawthorn/fzy) 1.1 | 50 | 63 | 1.1 ms |
| [fff](https://github.com/dmtrKovalenko/fff) 0.12.1 | 50 | 72 | 9.1 ms |

A screen draws a new picture about every 16 ms, so anything quicker than that feels instant.

Measured on 31 December 2026 with 1,020 searches on three made-up computers of 130,000 to 205,000 files. Don't make too much of it:

- The author of FileSearch set this up. The searches were written by AI agents that didn't know how FileSearch works, and it was tuned on others. One later change was checked against these, too.
- Most of the others are made to search any list of text and know nothing about files. fzy takes a space as a letter to find, and fff leaves out hidden files.
- For skim, fzf, nucleo and frizbee two settings were tried, and the better one counts.
- fsearch is made for the Mac. Only its search ran here, on Linux, without the part for Apple's chips, so it may be faster on a Mac.
- FileSearch uses one processor core for a search. Most of the others use all of them, here 16.

**What does it cost?** With 130,000 to 205,000 files on an ordinary desktop (Linux, Intel Core i5-14400):

| What | How much |
|---|---|
| Slowest search of 1,020 | 1.3 ms |
| A search after a pause, as between two letters | 1 to 2 ms on average, 5 ms at most |
| Reading the disk the first time | about 0.1 seconds, longer right after the computer starts |
| Starting again later | 0.08 seconds |
| Memory while someone searches | 20 to 34 MB |
| Memory the rest of the time | 3 to 5 MB |

Version 1.0.0 was measured on a Mac with 2.4 million files, too: three searches took 0.4 to 2 ms. It used 166 MB while someone searched, 191 MB with folder sizes, and 2.5 MB the rest of the time.

`Tests/Ranking/run.sh` measures FileSearch again, with 1,423 other searches that it was tuned on. There the right file comes first in 93 of 100, and is in the first ten in 98.

## Try it

```sh
swift run -c release try-search
```

## What it doesn't do

It finds files by name, not by what is written in them. On a Mac, Spotlight can do that, and an app can use both.

It doesn't search servers or other disks, unless a disk is given as `root`.

## Licence

[MIT](LICENSE). The project doesn't take contributions. The tables in `letters_data.h` were made from the Unicode Character Database, © Unicode, Inc., under the [Unicode License V3](https://www.unicode.org/license.txt).
