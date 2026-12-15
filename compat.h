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
#ifndef usleep
#define usleep(us) Sleep((DWORD)(((us) + 999) / 1000))
#endif
#endif // _WIN32

#endif // COMPAT_H
