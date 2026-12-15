// Small cross-platform compatibility shims so the Linux sources also
// build with MinGW/Qt on Windows. On Linux this header is a no-op.
#ifndef COMPAT_H
#define COMPAT_H

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstring>

// POSIX helpers that MinGW does not provide
#ifndef bzero
#define bzero(p, n) memset((p), 0, (n))
#endif

// Dedicated microsecond-sleep shim. We do NOT macro-define usleep itself:
// MinGW headers may still prototype usleep(), and a `usleep` macro would
// rewrite that prototype into `int Sleep(...)`, clashing with windows.h.
#define COMPAT_USLEEP(us) Sleep((DWORD)(((us) + 999) / 1000))

#else // !_WIN32
#include <unistd.h>
#define COMPAT_USLEEP(us) usleep(us)
#endif // _WIN32

#endif // COMPAT_H
