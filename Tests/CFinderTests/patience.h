/* The checker of threads now and then stops all of them for seconds on a Mac, to look up the name of a function. */
#if defined __SANITIZE_THREAD__
enum { PATIENCE = 8 };
#elif defined __has_feature
#if __has_feature(thread_sanitizer)
enum { PATIENCE = 8 };
#else
enum { PATIENCE = 1 };
#endif
#else
enum { PATIENCE = 1 };
#endif
