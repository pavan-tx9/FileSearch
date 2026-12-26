# FileSearch

Finds files and folders by name as they are typed, on the whole computer, for apps on macOS and Linux.

```swift
let search = try FileSearch()
search.begin()
let found = await search.results("invoce 2026 pdf")   // typos are fine
```

- **It gives what is meant.** `de` is Desktop, `vscode` is Visual Studio Code, `anna jonas` is the folder with their photos and not the 300 photos in it. What people keep comes before what programs leave behind, and what was opened lately comes first.
- **It is fast.** A search of 200,000 files takes less than a tenth of a millisecond, on one thread.
- **It is quiet.** While nobody searches, it uses no processor time and little memory.
- **It stays up to date.** New, renamed and deleted files show about two seconds after someone types, or at once if the app says what it changed.
- **It is small.** Plain C with nothing to install, a file for Swift, and nothing else. It never uses the network.

## Install

**Swift Package Manager**, in Xcode under File > Add Package Dependencies, or in `Package.swift`:

```swift
dependencies: [.package(url: "https://github.com/pavan-tx9/FileSearch", from: "1.0.0")],
targets: [.target(name: "MyApp", dependencies: ["FileSearch"])]
```

**C and C++**: compile `Sources/CFinder/finder.c`, and that is all. The other files next to it are parts of it.

```sh
cc -O2 -c -ISources/CFinder/include Sources/CFinder/finder.c
```

Link with `-framework CoreServices` on a Mac, and with `-lpthread -lm` on Linux. There is a [CMake](Documentation/C.md#cmake) file as well.

It needs macOS 13 or Linux, and a C compiler that knows C11 with GNU extensions (Clang or GCC). The Swift part needs Swift 5.9.

## Use it in Swift

```swift
import FileSearch

@MainActor final class SearchModel: ObservableObject {
    @Published var typed = "" { didSet { searchAgain() } }
    @Published private(set) var hits: [FileSearch.Hit] = []

    private let search = try? FileSearch()                    // one, for as long as the app runs
    private var task: Task<Void, Never>?

    init() { search?.changed = { [weak self] in self?.searchAgain() } }

    func begin() { search?.begin() }                          // the search field appears
    func end() { search?.end() }                              // and is gone again

    private func searchAgain() {
        task?.cancel()                                        // the search for the letter before
        task = Task { [search, typed] in
            guard let found = await search?.results(typed) else { return }
            hits = found.hits
        }
    }
}
```

[Examples/SwiftUI](Examples/SwiftUI) is a small app around this. The [Swift guide](Documentation/Swift.md) goes through all of it.

## Use it in C

```c
#include "finder.h"

finder *f = finder_new(&(finder_options){.store = "/Users/me/Library/Caches/my.app/finder"});
finder_begin(f);                                              /* the search field appears */

finder_results *r = finder_search(f, "report pdf", NULL, 200);
size_t n;
const finder_hit *hit = finder_results_hits(r, &n);
for (size_t i = 0; i < n; i++) puts(hit[i].path);
finder_results_free(r);

finder_end(f);                                                /* and is gone again */
finder_free(f);
```

The first time, there is nothing to find until some of the disk is read, and `changed` tells when there is. [Examples/C](Examples/C) shows how to wait for it, and the [C guide](Documentation/C.md) has the rest, also for other languages.

## Try it

```sh
swift run -c release try-search              # the whole computer
swift run -c release try-search ~/Documents  # one folder
```

On a Mac, folders are left out if Terminal may not read them. See [Permissions](Documentation/Permissions.md).

## Documentation

| | |
|---|---|
| [Swift guide](Documentation/Swift.md) | From the search field to highlights, filters and permissions |
| [C guide](Documentation/C.md) | Building, threads, who frees what, CMake, other languages |
| [Searching](Documentation/Searching.md) | What can be typed, and what comes first. Good to have for the help pages of an app |
| [Permissions](Documentation/Permissions.md) | What macOS asks, the sandbox, and what is never read |
| [How it works](Documentation/HowItWorks.md) | The list, the index, how it stays up to date, what is on the disk |
| [Performance](Documentation/Performance.md) | Figures, a comparison with other searchers, and how far to trust it |
| [Troubleshooting](Documentation/Troubleshooting.md) | When something isn't found, and other questions |
| [Changes](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) | |

## What it doesn't do

It searches names and paths, not what is inside files. It doesn't search servers, and it doesn't search other disks unless it is given one as `root`. There is no version for iOS or Windows.

## Licence

[MIT](LICENSE). The tables of letters in `letters_data.h` were made from data of the Unicode Character Database, © Unicode, Inc., under the [Unicode License V3](https://www.unicode.org/license.txt).
