# C guide

[`finder.h`](../Sources/CFinder/include/finder.h) says everything there is to know about each function. This is how they go together.

## Build

Only `finder.c` is compiled. The `.h` files next to it are parts of it, and an app includes only `include/finder.h`.

```sh
cc -O2 -c -ISources/CFinder/include Sources/CFinder/finder.c     # then link with
                                                                 # -framework CoreServices   on a Mac
                                                                 # -lpthread -lm             on Linux
```

Use `-std=gnu11` or later. Plain `-std=c11` leaves out what it needs.

In an Xcode project without packages, drag `Sources/CFinder` in, let only `finder.c` be compiled, and include `finder.h` in the bridging header.

### CMake

```cmake
add_subdirectory(FileSearch)            # or FetchContent, or find_package(finder) after an install
target_link_libraries(my_app PRIVATE finder::finder)
```

`-DBUILD_SHARED_LIBS=ON` makes a shared library.

## From start to end

```c
finder *f = finder_new(&(finder_options){.store = store, .changed = changed, .context = app});
```

One for as long as the app runs. All zeros are fine for the rest of the options: the whole computer, and a minute in memory after the last search. With no `store` nothing is saved, and everything is read again after each pause.

```c
finder_begin(f);    /* the search field appears: the list is loaded and kept up to date */
finder_end(f);      /* it is gone */
finder_free(f);     /* the app ends */
```

`changed` is called from a thread of the library whenever a search may give something else, or the state is another one. Pass it on to the main thread and search again there. Don't stay long in it, and don't call `finder_free`.

## One search

```c
finder_results *r = finder_search(f, typed, NULL, 200);
size_t n;
const finder_hit *hit = finder_results_hits(r, &n);
...
finder_results_free(r);
```

It never waits for the list. Until something is there, there are 0 hits, and `changed` is called when there is something. What it returns belongs to the caller, with all paths in it, and stays as it is until it is freed, whatever happens to the finder.

`marks` are the bytes of `path` to highlight, in order and not touching. `path + name_start` is the name.

### Stop one that isn't needed any more

```c
int32_t stop = 0;
finder_filter filter = {.stop = &stop};
/* on a thread of its own */  finder_results *r = finder_search(f, typed, &filter, 200);
/* when the next key comes */ finder_stop(&stop);
```

`stop` has to stay where it is until the search is done. Results of a stopped search still have to be freed.

### Filters

`below`, `kind`, `min_size` and `unchanged_since` leave things out whatever was typed. All zeros leave out nothing.

## Threads

Every function may be called from any thread at any time, except `finder_free`: nothing else may use that finder during or after it. Any number of searches can go on at the same time.

`finder_free` waits until what is being read or written is done. `finder_search` waits for the disk only if `below` isn't written the way the list has it, for example through a link. `finder_new` doesn't wait: folders are looked up on the thread of the library.

## Errors

- `finder_new` returns NULL if a path doesn't start with `/` or is longer than 4,095 bytes, or there is no thread or memory for it.
- NULL is fine wherever a pointer is taken, and does nothing.
- If `root` isn't there, the state is `FINDER_FAILED`, and it is looked for again while someone searches.
- If the saved list is damaged or from another version, everything is read again.
- If there is no memory left in the middle of something, the program ends, as it does in Swift.

## Other languages

The functions take and return only pointers, numbers and plain structs, so whatever can call C can call this.

- **C++**: include the header as it is. `finder.c` has to be compiled as C.
- **Rust**: compile `finder.c` in `build.rs` with the `cc` crate, and have `bindgen` read `finder.h`. On a Mac, add `cargo:rustc-link-lib=framework=CoreServices`.

  ```rust
  cc::Build::new()
      .file("FileSearch/Sources/CFinder/finder.c")
      .include("FileSearch/Sources/CFinder/include")
      .std("gnu11")
      .opt_level(2)
      .compile("finder");
  ```
- **Go, Zig, Python and others**: build the shared library with CMake, or link the compiled `finder.o`.

`changed` comes from another thread. In languages with a runtime of their own, only have it wake something up.
