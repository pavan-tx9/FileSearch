# Permissions

This is about macOS. On Linux, whatever the user may read is found.

## Nothing is asked in the middle of a search

macOS asks its user before an app may read Desktop, Documents or Downloads, and the app stands still until there is an answer. So these are left out until the app says that it may read them:

```swift
let search = try FileSearch(allowed: [.desktop, .documents, .downloads])   // the user said yes before
search.allow(.documents)                                                   // the user just did
search.status.leftOut                                                      // those that are still missing
```

macOS has no function to ask. It asks when an app first reads one of the folders, so do that at a good moment, for example behind a button "Search my documents too", and off the main thread:

```swift
let documents = URL.documentsDirectory
Task.detached {
    guard (try? FileManager.default.contentsOfDirectory(atPath: documents.path)) != nil else { return }   // no
    search.allow(.documents)
}
```

Save what was allowed, and pass it as `allowed` the next time. If the user takes it back later in System Settings, those folders just aren't found any more.

An app says why it asks with `NSDesktopFolderUsageDescription`, `NSDocumentsFolderUsageDescription` and `NSDownloadsFolderUsageDescription` in its `Info.plist`.

## Full Disk Access

With it, everything is read, and `allowed` isn't needed. The user turns it on in System Settings > Privacy & Security > Full Disk Access, and the app has to be started again. This opens the right page:

```swift
NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles")!)
```

A program in a terminal has the permissions of the terminal.

Without it, some places are always left out, because macOS would ask about each of them, or just says no:

- iCloud Drive and other clouds (`~/Library/Mobile Documents`, `~/Library/CloudStorage`)
- the libraries of Photos, Music and TV
- the data of other apps (`~/Library/Containers`), calendars, reminders and contacts

To search one of them without Full Disk Access, make another `FileSearch` with that folder as its `root`.

## In the sandbox

An app from the App Store can't search the whole computer. It can search folders that the user chose in an open panel:

```swift
guard folder.startAccessingSecurityScopedResource() else { return }   // from a saved bookmark, after a restart
let search = try FileSearch(root: folder)
```

Keep the access for as long as the search is there. The list is saved in the container of the app without any change.

## What is never read

| | |
|---|---|
| On a Mac | `/System/Library` and other parts of the system itself, `/private/var`, `/Volumes`, the Trash |
| On Linux | `/proc`, `/sys`, `/dev`, `/run`, the Trash |
| Everywhere | Other disks and servers, and what is behind links. The links themselves are found. Nor is anything whose path is longer than the system can open: 1,023 bytes on a Mac, and 4,095 on Linux. |

If one of these is the `root`, or the `root` is in one, it is searched.

## Privacy

Everything stays on the computer. The library never uses the network. What it saves, in files only the user may read, is a list of names, sizes and dates, and the paths that were given to `opened`. To forget them, delete the folder given as `store` while no `FileSearch` is using it.
