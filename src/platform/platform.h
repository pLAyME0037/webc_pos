/* ---- webc's platform gate ----------------------------------------------
 *
 * One header owns every OS-specific declaration webc uses, so a port is a
 * matter of editing this file instead of grepping the whole tree:
 *
 *   Linux, macOS   POSIX sockets, poll(), fcntl(), errno
 *   Windows        Winsock2 (WSAPoll/ioctlsocket/closesocket/WSAGetLastError)
 *
 * An OS we do not carry code for stops the build at the #error below --
 * never a silent miscompile. Windows is not CPU-checked: everything here
 * is plain C, so any Windows CPU works. (The coroutine library has its own
 * per-architecture gate; see third_party/coroutine/coroutine.c.)
 *
 * fd size: webc keeps sockets in `int`. Windows HANDLEs are small multiples
 * of 4 taken from a table, so truncation would need ~2^31 live handles;
 * the alternative (widening every fd to SOCKET) would ripple through the
 * coroutine API and Serve_Context for no practical gain.
 */
#ifndef WEBC_PLATFORM_H_
#define WEBC_PLATFORM_H_

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  define WEBC_WINDOWS 1
#elif defined(__linux__) || defined(__APPLE__) || defined(__unix__)
#  define WEBC_POSIX 1
#else
#  error "webc: unsupported OS (need Linux, macOS or Windows)"
#endif

#ifdef WEBC_WINDOWS
/* winsock2.h must precede windows.h, which would otherwise pull in the
 * winsock1 declarations and make the two clash. */
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  include <direct.h>
/* mingw ships a POSIX-flavoured unistd.h (access, unlink, sleep, getpid),
 * which report.c and friends already rely on. */
#  include <unistd.h>
#else
#  include <sys/types.h>
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <poll.h>
#  include <unistd.h>
#  include <fcntl.h>
#  include <signal.h>
#  include <sys/stat.h>
#endif

#include <time.h>

/* SOCKET is unsigned on Windows, so INVALID_SOCKET does not compare < 0
 * and `if (fd < 0)` would never fire there. Every "did this socket call
 * fail" test goes through this one value (-1 on both sides: on Windows it
 * is (int)INVALID_SOCKET). */
#ifdef WEBC_WINDOWS
#  define WEBC_BAD_SOCK ((int) INVALID_SOCKET)
/* BSD names Windows does not spell out. */
#  ifndef SHUT_WR
#    define SHUT_WR SD_SEND
#  endif
#  ifndef POLLIN
#    define POLLIN POLLRDNORM
#  endif
#else
#  define WEBC_BAD_SOCK (-1)
#endif

/* mkdir(2) takes a permission mode on POSIX and no mode on Windows; the
 * mode is meaningless there (the OS decides), so it is dropped rather
 * than approximated. */
static inline int we_mkdir(const char *path, int mode)
{
#ifdef WEBC_WINDOWS
    (void) mode;
    return mkdir(path);
#else
    return mkdir(path, mode);
#endif
}

/* Reentrant time conversion: POSIX spells these *_r, Windows spells them
 * *_s with the arguments the other way round -- and mingw only exposes
 * them behind a feature macro it does not turn on by default. timegm()
 * has no Windows name at all; it is _mkgmtime(). */
#ifdef WEBC_WINDOWS
static inline struct tm *we_localtime_r(const time_t *time_, struct tm *out)
{
    return localtime_s(out, time_) == 0 ? out : NULL;
}
static inline struct tm *we_gmtime_r(const time_t *time_, struct tm *out)
{
    return gmtime_s(out, time_) == 0 ? out : NULL;
}
#  define localtime_r(time_, out_) we_localtime_r((time_), (out_))
#  define gmtime_r(time_, out_)    we_gmtime_r((time_), (out_))
#  define timegm(tm_)             _mkgmtime(tm_)
#endif

/* Start the network layer. Winsock needs an explicit WSAStartup() before
 * the first socket call; POSIX has nothing to do. Returns 0 on success. */
static inline int we_net_init(void)
{
#ifdef WEBC_WINDOWS
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return -1;
    return 0;
#else
    return 0;
#endif
}

/* Sockets are not file descriptors on Windows: close()/fcntl() do not
 * apply to them, and non-blocking is an ioctlsocket() away. */
static inline int we_close_socket(int fd)
{
#ifdef WEBC_WINDOWS
    return closesocket((SOCKET) fd);
#else
    return close(fd);
#endif
}

static inline int we_set_nonblocking(int fd)
{
#ifdef WEBC_WINDOWS
    u_long nb = 1;
    return ioctlsocket((SOCKET) fd, FIONBIO, &nb) == 0 ? 0 : -1;
#else
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif
}

/* send()/recv() take size_t on POSIX and int on Windows; the flags
 * argument exists on both. */
static inline ssize_t we_send(int fd, const void *buf, size_t len)
{
#ifdef WEBC_WINDOWS
    int n = len > (size_t) INT_MAX ? INT_MAX : (int) len;
    return (ssize_t) send((SOCKET) fd, (const char *) buf, n, 0);
#else
    return send(fd, buf, len, 0);
#endif
}

static inline ssize_t we_recv(int fd, void *buf, size_t len)
{
#ifdef WEBC_WINDOWS
    int n = len > (size_t) INT_MAX ? INT_MAX : (int) len;
    return (ssize_t) recv((SOCKET) fd, (char *) buf, n, 0);
#else
    return recv(fd, buf, len, 0);
#endif
}

/* poll(): same shape, different name and struct. WSAPoll() takes
 * WSAPOLLFD, which is the same layout as struct pollfd. */
#ifdef WEBC_WINDOWS
typedef WSAPOLLFD We_PollFD;
#else
typedef struct pollfd We_PollFD;
#endif

static inline int we_poll(We_PollFD *fds, size_t count, int timeout)
{
#ifdef WEBC_WINDOWS
    return WSAPoll(fds, (ULONG) count, timeout);
#else
    return poll(fds, (nfds_t) count, timeout);
#endif
}

/* Socket errors arrive through errno on POSIX and WSAGetLastError() on
 * Windows, and the two disagree on the code for "would block" -- so every
 * socket failure path reads the error through one pair of accessors
 * instead of touching errno directly. */
static inline int we_sock_err(void)
{
#ifdef WEBC_WINDOWS
    return WSAGetLastError();
#else
    return errno;
#endif
}

static inline bool we_would_block(int err)
{
#ifdef WEBC_WINDOWS
    return err == WSAEWOULDBLOCK || err == WSAEINTR;
#else
    return err == EAGAIN || err == EWOULDBLOCK;
#endif
}

static inline const char *we_sock_strerror(int err)
{
#ifdef WEBC_WINDOWS
    static char buf[256];
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM
                             | FORMAT_MESSAGE_IGNORE_INSERTS,
                             NULL, (DWORD) err, 0, buf, sizeof(buf), NULL);
    if (n == 0) {
        snprintf(buf, sizeof(buf), "winsock error %d", err);
        return buf;
    }
    while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n'
                     || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    return buf;
#else
    return strerror(err);
#endif
}

/* SIGPIPE is a POSIX concept: a write to a reset connection kills the
 * process unless it is ignored. Windows reports the same condition as a
 * WSAECONNRESET error from send() instead, so there is nothing to ignore. */
static inline void we_ignore_sigpipe(void)
{
#ifndef WEBC_WINDOWS
    signal(SIGPIPE, SIG_IGN);
#endif
}

#endif /* WEBC_PLATFORM_H_ */
