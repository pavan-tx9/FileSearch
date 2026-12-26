# Troubleshooting

**Nothing is found at all.**
Look at `status.state`. If it is `resting`, `begin` wasn't called. If it is `loading` or `reading`, there is nothing yet: set `changed`, and search again when it is called. If it is `failed`, `root` isn't there or can't be read.

**Desktop, Documents or Downloads are missing.**
The app needs permission, and has to say so: see [Permissions](Permissions.md). `status.leftOut` has those that are missing.

**Something else is missing.**
It may be on another disk, behind a link, in the Trash, in one of the places that need Full Disk Access, or in one that is [never read](Permissions.md#what-is-never-read). It isn't there either if its path is longer than 4,095 bytes.

**A new file isn't found at once.**
It takes about two seconds after someone types. If the app itself made the file, call `touched` with its folder.

**The size of a file is an old one.**
Sizes of files that were written to in place are looked up for the first 50 hits, and `changed` is called if one is different. On Linux, others may take up to six hours.

**The wrong one comes first.**
Call `opened` for what users open, which makes the biggest difference. If it still seems wrong, please open an issue with what was typed, what came first, and what should have. Made-up names are fine.

**The window stutters.**
Search with `results`, which is on another thread, and cancel the search before. Showing hundreds of rows with icons takes far longer than finding them.

**It uses much memory.**
It depends on how many files there are: see [Performance](Performance.md). Make `hold` shorter to give it back sooner, or search only a part of the computer with `root`.

**The first search after each start is slow.**
The list may not be saved. Check that `store` is a folder the app may write to, and always the same one.

**`finder.c` doesn't compile.**
Only `finder.c` may be compiled, as C, with `-std=gnu11` or later.

**Can two apps use the same `store`?**
No. Each finder needs its own.

**Does it work on iOS or Windows?**
No. On iOS an app can't see other files, and on Windows nobody has made it work yet.
