/*
 * GCC 11's static libstdc++ consults this glibc marker when selecting its
 * atomic reference-count fast path. ArkOS's Eoan glibc predates the symbol.
 * Keep the marker false so libstdc++ always uses the thread-safe path.
 */
#include <features.h>

#if !__GLIBC_PREREQ(2, 32)
char __libc_single_threaded = 0;
#endif
