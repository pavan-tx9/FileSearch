# Searching

What people can type, and what comes first. Take from this whatever the help pages of an app need.

## What can be typed

| Typed | Finds |
|---|---|
| `invoice berlin` | What has both, in any order. A word may be in the name or in a folder above. |
| `inv ber` | The same: the start of a word is enough |
| `vsc`, `gchrome` | First letters, or a few letters of each word |
| `mainwindow` | `MainWindow.swift`, `main-window.css`, `main window.txt` |
| `invocie` | The same as `invoice`. One typo from 4 letters on, two from 8 on. |
| `cafe`, `CAFÉ` | Both `cafe` and `Café`: capitals and accents make no difference |
| `photo`, `video`, `excel` … | Also `.jpg`, `.mp4`, `.xlsx` and what else is one |
| `src/main` | `main` in a folder `src` |
| `~/Documents` | In the home folder |
| `'word` | Exactly this, with no guessing. `'word'` as a word of its own. |
| `^/etc`, `.pdf$` | The path starts or ends with it |
| `!draft` | Leaves out what has this. `!'word`, `!^/etc` and `!.pdf$` work too. |
| `mov \| mp4` | Either |
| `final\ cut` | One word with a space in it |

Signs can go together: `'budget .xlsx$ !archive`.

A word with a sign is taken as it is. All others are first looked for as they were typed, and only if little fits, with typos or as a few letters. Numbers are never guessed: `2024` doesn't find `2025`.

Of more than 24 words, or more than 4,096 bytes, the first ones count.

## What comes first

Everything has a price, and what costs least comes first. Part of the price is how well it fits:

- A name that starts with the word costs least. The start of a later word costs more, and the middle of a word much more.
- A word that is only in a folder above costs more than one in the name.
- Typos, other words for the same thing, and missing letters cost much more. They only win if nothing else is there.

The other part is what kind of thing it is, whatever was typed:

- **Where it is.** What is in the home folder comes before what belongs to the system. Dependencies, caches and build output (`node_modules`, `.git`, `DerivedData`, …) come last. Hidden folders, archives, backups and tests are in between.
- **Apps, and the folders everyone uses.** Applications, Desktop, Documents, Downloads and so on count as if they were used all the time.
- **How old it is.** What was changed today comes before what was changed years ago.
- **What was opened.** This counts most, and half as much each two weeks. What is near to it gains a little, too.
- **Many of the same.** Hundreds of `index.js` don't fill the list: each one with the same name costs a little more than the one before.

And two rules about folders:

- A folder that is called what was typed comes before what is in it.
- If a folder has all the words, and many things in it have them too, the folder comes first. With a single file in a folder of the same name, such as a film, the file does.

All prices are in [`standing.h`](../Sources/CFinder/standing.h). They were found by trying thousands of questions with known answers: see [Contributing](../CONTRIBUTING.md) before changing one.
