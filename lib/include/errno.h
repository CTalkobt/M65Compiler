/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* errno.h — Error number definitions for cc45 / MEGA65
 *
 * errno is a global int at a fixed location, set by library functions
 * on error (strtol, malloc, etc.).
 *
 * _errnoc is the CBM/MEGA65 kernal status byte at $90 (ST).
 * It reflects the status of the most recent kernal I/O operation
 * (serial bus, tape, RS-232). Library routines that wrap kernal
 * calls may propagate _errnoc into errno.
 */

#pragma once

extern int errno;
extern char _errnoc;
/* The last KERNAL error of <cbm.h>'s cbm_load / cbm_save / cbm_k_load
 * (0: none), as cc65's */
extern unsigned char _oserror;

/* Standard error codes */
#define ERANGE  1   /* Result out of range (strtol, strtoul, strtof, math functions) */
#define ENOMEM  2   /* Not enough memory (malloc failure) */
#define EINVAL  3   /* Invalid argument */

/* Math functions: EDOM for an argument with no result (sqrt/log of a
   negative number, pow of a negative base to a fraction, fmod by 0),
   ERANGE for a result beyond the float range (exp, pow, log(0), strtof) */
#define EDOM    4   /* Math argument out of domain */
#define ESPIPE  5   /* Illegal seek: fseek on a stream written sequentially */
/* remove() / rename(): the drive's answer (#763) */
#define ENOENT  6   /* No such file (62 FILE NOT FOUND) */
#define EEXIST  7   /* File exists (63 FILE EXISTS) */
#define EACCES  8   /* Permission denied (26 WRITE PROTECT ON) */
#define EIO     9   /* I/O error (another drive error, or no drive) */
/* <net.h>'s sockets (#855) */
#define EAGAIN       10  /* Resource temporarily unavailable: a non-blocking socket has nothing yet */
#define EWOULDBLOCK  EAGAIN
#define ETIMEDOUT    11  /* Timed out (no answer: ARP, DHCP, DNS, a blocking recv) */
#define EHOSTUNREACH 12  /* No route to host (no address configured, no gateway) */
#define EADDRINUSE   13  /* Address (port) already in use */
#define EMFILE       14  /* Too many sockets open (NET_MAX_SOCKETS) */
#define EBADF        15  /* Not a socket */
#define EMSGSIZE     16  /* Message too long for a frame */
#define ENOTCONN     17  /* Socket not connected (send / recv without connect) */
#define EPROTONOSUPPORT 18  /* Protocol not supported (not UDP or TCP) */
#define EAFNOSUPPORT 19  /* Address family not supported (not AF_INET) */
#define EDESTADDRREQ 20  /* Destination address required */
#define ECONNREFUSED 21  /* Connection refused (a RST answered the SYN) */
#define ECONNRESET   22  /* Connection reset by the peer */
#define EINPROGRESS  23  /* A non-blocking connect is under way */
#define EISCONN      24  /* Socket already connected */
#define EOPNOTSUPP   25  /* Operation not supported (listen / accept on UDP) */
#define EPROTO       26  /* Protocol error: a TLS alert, or a message not as the protocol says */
#define EBADMSG      27  /* Bad message: a TLS record that fails its authentication */
#define ENOPROTOOPT  28  /* Protocol not available: setsockopt's option or level not known */
#define ENOSPC       29  /* No space left: inet_ntop's buffer too small for the text */
