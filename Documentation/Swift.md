# Swift guide

## One search for the whole app

Make one `FileSearch` when the app starts, and keep it. It costs nothing until `begin` is called.

```swift
let search = try FileSearch()
```

It throws only if there is no folder for caches. All of it can be used from any thread.

| Parameter | |
|---|---|
| `root` | Search only what is in this folder. Otherwise it is the whole computer, without other disks and servers. |
| `store` | Where the list is saved. Otherwise it is in the caches of the app. Two at the same time with the same `root` but other folders to skip each need their own. |
| `skip` | Folders to leave out, with all that is in them. |
| `allowed` | Which of Desktop, Documents and Downloads the user let the app into. See [Permissions](Permissions.md). |
| `hold` | How many seconds the list stays in memory after the last search. Otherwise it is a minute. |

## While someone searches

Call `begin` when the search field appears, and `end` when it is gone. From `begin` on, the list is loaded and kept up to date. `end` lets go of it after `hold`. With more than one search field, call them for each.

If the search field is always there, call `begin` when it gets the focus and `end` when it loses it. That is what makes the library use nothing at all in between.

## For each letter

```swift
task?.cancel()
task = Task {
    guard let found = await search.results(typed) else { return }
    show(found.hits)
}
```

- `results` searches on another thread. If the task is cancelled, the search ends at once and it returns `nil`. So leave what is shown as it is, and nothing flickers.
- There is no need to wait until someone stops typing.
- Give it what is in the field as it is. Spaces at the end are fine, and with nothing typed nothing is found.
- `search.search(typed)` does the same on the thread it is called from. It mostly takes well under a millisecond, but if someone pastes a page of text it can take up to a few tenths of a second. So keep it off the main thread.

## When there is something new

```swift
search.changed = { [weak model] in model?.searchAgain() }
```

It is called on the main thread when the list is loaded, more of the disk was read, files came or went, or `status` has another state. Search again for the same, and look at `status`. Without this, the first search after a start stays empty.

## What was found

`found.hits` has the best first, and `found.more` says whether there were others. Ask for more than 200 with `most:`. The first ones are the same however many are asked for.

| `Hit` | |
|---|---|
| `path`, `url`, `name` | |
| `kind` | `.folder`, `.file`, `.link`, or `.other` for such things as pipes. An app is a `.folder`. |
| `size` | In bytes, and 0 for folders |
| `modified` | |
| `highlights` | What to highlight in `path`, as ranges of the text |
| `marks`, `nameStart` | The same in bytes of UTF-8, and where the name starts |

This makes what was typed bold:

```swift
var text = AttributedString()
var at = hit.path.startIndex
for mark in hit.highlights {
    text += AttributedString(hit.path[at..<mark.lowerBound])
    var meant = AttributedString(hit.path[mark])
    meant.inlinePresentationIntent = .stronglyEmphasized
    text += meant
    at = mark.upperBound
}
text += AttributedString(hit.path[at...])
```

Paths are without links on the way, also if `root` was given with some. On a Mac, `/tmp`, `/var` and `/etc` are links, so what is in `/tmp` is found as `/private/tmp/…`. Before comparing paths with those from elsewhere, put both through `realpath`. `resolvingSymlinksInPath()` won't do, as it leaves `/private` out. What the app gives to `opened`, `touched` and the filter `below` may have links.

A name on a disk doesn't have to be valid text. Such names have a � in `path`, so `url` doesn't lead there. In C, a path has the bytes as they are.

## Filters

```swift
await search.results("report", filter: .init(below: folder, kind: .file))
await search.results("mov | mp4", filter: .init(minimumSize: 1 << 30, unchangedSince: lastYear))
```

What people type can say much of this too: see [Searching](Searching.md).

## What the app knows

```swift
search.opened(url)       // the user opened this: it comes first from now on
search.touched(folder)   // the app just changed something in here: it is found at once
```

Call `opened` for whatever the user opens in the app, also outside of the search. It is saved next to the list, and the last 2,000 count. Call `touched` with the folder after making, renaming, moving or deleting something, and with both folders after a move.

## How far it is

```swift
switch search.status.state {
case .resting:  // nobody searches
case .loading:  // the saved list comes from the disk, a moment
case .reading:  // everything is read: the first time, and now and then. What is there so far is found already.
case .ready:
case .failed:   // `root` isn't there or can't be read. It is looked for again by itself.
}
```

`count` is how many files and folders there are so far, `unread` how many folders couldn't be read, and `leftOut` which folders need [permission](Permissions.md).

A line such as "812,000 files so far…" while it is `.reading` is all an app needs to show. There is no need to block the search field.

## A folder or a disk of its own

```swift
let project = try FileSearch(root: projectFolder)
let disk = try FileSearch(root: URL(fileURLWithPath: "/Volumes/Archive"))
```

Each has its own list. If the disk is taken out, the state is `.failed`, and when it is back the search goes on.
