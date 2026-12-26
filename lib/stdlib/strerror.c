/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* strerror.c — Return string description of error number */

#include <errno.h>

char *strerror(int errnum) {
    switch (errnum) {
        case 0:      return "Success";
        case ERANGE: return "Result out of range";
        case ENOMEM: return "Out of memory";
        case EINVAL: return "Invalid argument";
        case EDOM:   return "Math domain error";
        case ESPIPE: return "Illegal seek";
        case ENOENT: return "No such file or directory";
        case EEXIST: return "File exists";
        case EACCES: return "Permission denied";
        case EIO:    return "Input/output error";
        case EAGAIN: return "Resource temporarily unavailable";
        case ETIMEDOUT: return "Connection timed out";
        case EHOSTUNREACH: return "No route to host";
        case EADDRINUSE: return "Address already in use";
        case EMFILE: return "Too many open sockets";
        case EBADF:  return "Bad socket";
        case EMSGSIZE: return "Message too long";
        case ENOTCONN: return "Socket is not connected";
        case EPROTONOSUPPORT: return "Protocol not supported";
        case EAFNOSUPPORT: return "Address family not supported";
        case EDESTADDRREQ: return "Destination address required";
        case ECONNREFUSED: return "Connection refused";
        case ECONNRESET: return "Connection reset by peer";
        case EINPROGRESS: return "Operation in progress";
        case EISCONN: return "Socket is already connected";
        case EOPNOTSUPP: return "Operation not supported";
        case EPROTO: return "Protocol error";
        case EBADMSG: return "Bad message";
        case ENOPROTOOPT: return "Protocol not available";
        case ENOSPC: return "No space left";
        default:     return "Unknown error";
    }
}
