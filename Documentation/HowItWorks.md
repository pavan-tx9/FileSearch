# How it works

For those who want to change it, or want to know what they put into their app.

## The parts

All of it is C, in one unit: `finder.c` includes the others, each of which builds on those before.

| File | What is in it |
|---|---|
| `core.h` | Memory, threads, tables of numbers, text and time |
| `list.h` | The paths, as a tree |
| `letters.h`, `letters_data.h` | Letters without case and accents |
| `read.h` | Reads folders: everything, or a few |
| `follow.h` | Finds out what changed |
| `save.h` | Puts the list on the disk, and gets it from there |
| `standing.h` | How likely it is that somebody wants a file at all |
| `table.h` | The index: every name, and every place in them |
| `words.h` | What was typed |
| `search.h` | What fits best |
| `marks.h` | What to highlight |
| `finder.c` | What `finder.h` promises, and the one thread that looks after it all |

`FileSearch.swift` only passes things on.

## The list

Each file has a name and the number of the folder it is in, so that a thousand files in one folder don't each repeat where that is. Each different name is there once: a computer with a million files has far fewer names.

Only one thread changes the list, and only by adding to its end and crossing out. So any number of searches can go on in what was there when they started, without waiting for anything.

## The index

All names are put one after the other in one text, without case and accents. The index is a list of every place in it where a word starts, or is worth finding, sorted by what is written there. So everything that has a word in it is one stretch of that list, found by halving. For each stretch, the cheapest names in it are known without looking at the others.

That is why typing one letter is as fast as typing ten, and why more files hardly make a search slower.

## A search

1. What was typed is split into words and signs.
2. For each word, the stretch of places is looked up. The names are taken from the likeliest on, until no other can be among the best any more.
3. With several words, the rarest one is looked for first, and the others are only checked there and in the folders above.
4. If that finds little that fits, it goes on with typos, a few letters of each word, and letters in order. Each step only tries what could still beat what was found.
5. Folders that fit are put before what is in them, if that is what was most likely meant.

Each search has a limit of work, so that even the strangest input ends in a few tenths of a second. If it was reached, `more` is true.

[Searching](Searching.md) says how it decides what comes first.

## Up to date

| | |
|---|---|
| **On a Mac** | macOS notes which folders changed, for as long as the app runs. Only those are read again. |
| **On Linux, and after a pause** | Whatever is added to a folder, removed or renamed changes the date of the folder. So looking at the dates of all folders is enough, which takes a small part of the time of reading them. |
| **At once** | If the app says what it did, with `touched` |

This happens about two seconds after someone types, and less and less often while nobody does. While nobody searches, nothing happens at all, and what changed is found when the next search begins.

What is written into an existing file doesn't change its folder. So the sizes and dates of the first 50 hits are looked up after each search. macOS tells of the others. On Linux they are right after six hours at the latest, when everything is read again.

## In memory

| State | What is there |
|---|---|
| `resting` | Next to nothing |
| `loading` | The saved list is read and the index is made from it. That takes about 50 ms for 200,000 files. |
| `reading` | Everything is read on several threads. What is there so far is searched already. |
| `ready` | The list and the index |

## On the disk

In the folder given as `store`:

- `list` has everything that is needed to start again, packed: about 18 bytes for each file. It is written after everything was read, and at the end of a search if it is older than 15 minutes.
- `opened` has the last 2,000 paths that were opened, with the time, as text.

A new file is written next to the old one and then takes its place, so a crash or a full disk leaves the old one. Each part has a checksum. If something isn't as it was written, is from another version, or is for other folders, it isn't used, and everything is read again. Nothing in there can make the library read outside of its own memory or name a path outside of `root`: the tests try that with damaged and forged files.
