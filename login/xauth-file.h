/*
 * xauth-file.h (1.18.0): the X authority files of my-login's X servers.
 *
 * Until 1.17.0 the X servers of the login screen (:0, and :1 to :3 for
 * Switch user) ran without -auth: any program on the computer, of any
 * account, could connect to any display and read the screen, or read and
 * type keys. Now each X server gets a random MIT-MAGIC-COOKIE-1 of its own:
 *
 *   - /run/my-login/xauth-N: the server's file (root's, 0600). login-screen
 *     makes it with "my-login --new-auth :N" before it starts the server
 *     with "-auth FILE"; my-login itself, my-setup and setxkbmap (root) use
 *     it, and so do root's programs that show a window on a session's
 *     display (my-admin).
 *   - ~/.Xauthority of the user whose session runs on :N (theirs, 0600; in
 *     /run/user/UID/Xauthority when the home folder can't be written, or
 *     another program holds the file's lock):
 *     my-login writes it as the user, after it dropped root, and sets
 *     XAUTHORITY to it. It is also where Xlib looks without XAUTHORITY, so
 *     "su NAME -c 'DISPLAY=:0 ...'" still works for root.
 *   - /run/my-login/xauth-N-kbd: the login screen's on-screen keyboard's
 *     (an account of its own, 0600).
 *
 * The X server reads its file when it starts (and when it resets), and the
 * X server has no request to change a cookie: so a cookie lasts as long as
 * its server, and login-screen starts a new X server (a new cookie) for
 * every session. Someone who logged out can't keep the cookie and watch the
 * next session.
 *
 * (1.19.0) ~/.Xauthority may hold cookies of other displays too ("ssh -X"
 * makes some): xauth_merge() keeps them and replaces only this display's.
 * Until 1.18.0 a login wrote the file anew.
 *
 * A file of root's holds one record (FamilyWild: any address, the
 * display's number, the name, the 16 bytes); see Xau's AuWriteAuth. Everything here is
 * defensive: odd files are not used.
 */
#ifndef XAUTH_FILE_H
#define XAUTH_FILE_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define XAUTH_DIR    "/run/my-login"
#define XAUTH_NAME   "MIT-MAGIC-COOKIE-1"
#define XAUTH_LEN    16                 /* the cookie's bytes */
#define XAUTH_MAX    4096               /* a file bigger than this is not read */
#define XAUTH_NOBODY ((uid_t)-1)        /* xauth_write: owner as it is made */
#define XAUTH_HOME_MAX 65536            /* (1.19.0) ~/.Xauthority: at most this is kept */
#define XAUTH_LOCK_MS  2000             /* xauth's lock: waited for this long */
#define XAUTH_LOCK_OLD 600              /* seconds: a lock this old is a leftover (as xauth) */

/* 16 random bytes; 1: done */
static inline int xauth_new_cookie(unsigned char *cookie)
{
	size_t got = 0;

	while (got < XAUTH_LEN) {
		ssize_t r = getrandom(cookie + got, XAUTH_LEN - got, 0);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return 0;
		got += (size_t)r;
	}
	return 1;
}

static inline void xauth_put16(unsigned char *b, size_t *n, size_t v)
{
	b[(*n)++] = (unsigned char)(v >> 8);
	b[(*n)++] = (unsigned char)v;
}

/* The record for display DISPLAY_NO with COOKIE into B (64 bytes are
 * enough); its length */
static inline size_t xauth_record(unsigned char *b, int display_no, const unsigned char *cookie)
{
	char num[12];
	size_t n = 0, k;

	snprintf(num, sizeof num, "%d", display_no);
	k = strlen(num);
	xauth_put16(b, &n, 0xffff);                 /* FamilyWild */
	xauth_put16(b, &n, 0);                      /* no address */
	xauth_put16(b, &n, k);
	memcpy(b + n, num, k);
	n += k;
	xauth_put16(b, &n, sizeof XAUTH_NAME - 1);
	memcpy(b + n, XAUTH_NAME, sizeof XAUTH_NAME - 1);
	n += sizeof XAUTH_NAME - 1;
	xauth_put16(b, &n, XAUTH_LEN);
	memcpy(b + n, cookie, XAUTH_LEN);
	return n + XAUTH_LEN;
}

/* All N bytes of B to FD; 1: done */
static inline int xauth_put(int fd, const unsigned char *b, size_t n)
{
	while (n > 0) {
		ssize_t w = write(fd, b, n);

		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return 0;
		b += w;
		n -= (size_t)w;
	}
	return 1;
}

/*
 * PATH with the N bytes of B (records), mode MODE, OWNER's (XAUTH_NOBODY:
 * whoever makes it). Written to PATH.new (made anew: never through a link,
 * never a file someone else made) and renamed over PATH, so a reader sees
 * the old file or the new one. 1: done
 */
static inline int xauth_store(const char *path, const unsigned char *b, size_t n, uid_t owner,
                              gid_t group, mode_t mode)
{
	char tmp[4096];
	int fd, ok;

	if ((size_t)snprintf(tmp, sizeof tmp, "%s.new", path) >= sizeof tmp)
		return 0;
	if (unlink(tmp) != 0 && errno != ENOENT)
		return 0;
	fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return 0;
	ok = xauth_put(fd, b, n) &&
	     (owner == XAUTH_NOBODY || fchown(fd, owner, group) == 0) &&
	     fchmod(fd, mode) == 0;
	if (close(fd) != 0)
		ok = 0;
	if (ok && rename(tmp, path) != 0)
		ok = 0;
	if (!ok)
		unlink(tmp);
	return ok;
}

/* PATH with display DISPLAY_NO's record (COOKIE) only; see xauth_store() */
static inline int xauth_write(const char *path, int display_no, const unsigned char *cookie,
                              uid_t owner, gid_t group, mode_t mode)
{
	unsigned char rec[64];
	size_t n = xauth_record(rec, display_no, cookie);
	int ok = xauth_store(path, rec, n, owner, group, mode);

	memset(rec, 0, sizeof rec);
	return ok;
}

static inline int xauth_get16(const unsigned char *b, size_t len, size_t *at, size_t *v)
{
	if (*at + 2 > len)
		return 0;
	*v = (size_t)b[*at] << 8 | b[*at + 1];
	*at += 2;
	return 1;
}

/* Display DISPLAY_NO's MIT-MAGIC-COOKIE-1 from the file PATH into COOKIE
 * (a regular file of at most XAUTH_MAX bytes, not a link); 1: found */
static inline int xauth_read(const char *path, int display_no, unsigned char *cookie)
{
	unsigned char b[XAUTH_MAX];
	char num[12];
	size_t len = 0, at = 0, k, v;
	struct stat st;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC), found = 0;

	if (fd < 0)
		return 0;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > XAUTH_MAX) {
		close(fd);
		return 0;
	}
	for (;;) {
		ssize_t r = read(fd, b + len, sizeof b - len);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		len += (size_t)r;
	}
	close(fd);
	snprintf(num, sizeof num, "%d", display_no);
	k = strlen(num);
	while (at < len && !found) {
		size_t num_at, name_at, data_at, num_len, name_len, data_len;

		if (!xauth_get16(b, len, &at, &v) ||                 /* family */
		    !xauth_get16(b, len, &at, &v) || at + v > len)   /* address */
			break;
		at += v;
		if (!xauth_get16(b, len, &at, &num_len) || at + num_len > len)
			break;
		num_at = at;
		at += num_len;
		if (!xauth_get16(b, len, &at, &name_len) || at + name_len > len)
			break;
		name_at = at;
		at += name_len;
		if (!xauth_get16(b, len, &at, &data_len) || at + data_len > len)
			break;
		data_at = at;
		at += data_len;
		if (num_len == k && !memcmp(b + num_at, num, k) &&
		    name_len == sizeof XAUTH_NAME - 1 && !memcmp(b + name_at, XAUTH_NAME, name_len) &&
		    data_len == XAUTH_LEN) {
			memcpy(cookie, b + data_at, XAUTH_LEN);
			found = 1;
		}
	}
	memset(b, 0, sizeof b);
	return found;
}

/*
 * (1.19.0) The user's file with this display's cookie, its other entries
 * kept. Called with the user's own rights only; what is in the file (and in
 * their home folder) is theirs, so it is read as untrusted: only a regular
 * file of their own, not through a link, at most XAUTH_HOME_MAX bytes,
 * never waiting for a pipe. Whole records are copied as they are; at the
 * first one that is cut off, or without a file that can be used, the rest
 * is left out: a broken file never keeps anybody from logging in.
 */

/* The record at *AT of B (LEN bytes): the places and lengths of its fields
 * (address, number, name, data) and its family; *AT after it. 0: none */
struct xauth_rec { size_t family, at[4], len[4]; };

static inline int xauth_next(const unsigned char *b, size_t len, size_t *at, struct xauth_rec *r)
{
	size_t p = *at;

	if (!xauth_get16(b, len, &p, &r->family))
		return 0;
	for (int i = 0; i < 4; i++) {
		if (!xauth_get16(b, len, &p, &r->len[i]) || r->len[i] > len - p)
			return 0;
		r->at[i] = p;
		p += r->len[i];
	}
	*at = p;
	return 1;
}

/* Would a program on this computer (HOST) take record R for display NUM?
 * As libXau looks: the address is any (FamilyWild) or this computer's
 * (FamilyLocal), the number NUM or none (any). "ssh -X"'s entries have
 * other numbers (10 and up), those of other computers other addresses. */
static inline int xauth_is_ours(const unsigned char *b, const struct xauth_rec *r, const char *host,
                                const char *num)
{
	if (r->family != 0xffff &&
	    !(r->family == 256 && r->len[0] == strlen(host) && !memcmp(b + r->at[0], host, r->len[0])))
		return 0;
	return !r->len[1] || (r->len[1] == strlen(num) && !memcmp(b + r->at[1], num, r->len[1]));
}

/* PATH's other entries into B (MAX bytes); their length */
static inline size_t xauth_others(const char *path, int display_no, unsigned char *b, size_t max)
{
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
	size_t len = 0, at = 0, kept = 0, from = 0;
	char host[256] = "", num[12];
	struct xauth_rec r;
	struct stat st;

	if (fd < 0)
		return 0;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
	    st.st_size > (off_t)max) {
		close(fd);
		return 0;
	}
	while (len < max) {
		ssize_t n = read(fd, b + len, max - len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		len += (size_t)n;
	}
	close(fd);
	if (gethostname(host, sizeof host - 1) != 0)
		host[0] = '\0';
	snprintf(num, sizeof num, "%d", display_no);
	while (at < len && xauth_next(b, len, &at, &r)) {
		if (!xauth_is_ours(b, &r, host, num)) {
			memmove(b + kept, b + from, at - from);
			kept += at - from;
		}
		from = at;
	}
	return kept;
}

/* xauth's lock on PATH (XauLockAuth's files PATH-c and its link PATH-l).
 * 1: it is ours; 0: someone else has it, for longer than XAUTH_LOCK_MS;
 * -1: no locks can be made here. One older than XAUTH_LOCK_OLD, or from
 * before the computer started, is a leftover and taken away. */
static inline int xauth_lock(const char *path, char *c, char *l, size_t len)
{
	struct timespec up, pause = { 0, 100 * 1000000L };
	time_t now = time(NULL);
	struct stat st;

	if ((size_t)snprintf(c, len, "%s-c", path) >= len ||
	    (size_t)snprintf(l, len, "%s-l", path) >= len)
		return -1;
	if (clock_gettime(CLOCK_BOOTTIME, &up) != 0)
		up.tv_sec = XAUTH_LOCK_OLD;
	if ((lstat(c, &st) == 0 || lstat(l, &st) == 0) &&
	    (now - st.st_ctime > XAUTH_LOCK_OLD || now - st.st_ctime > up.tv_sec + 1 ||
	     st.st_ctime - now > XAUTH_LOCK_OLD)) {
		unlink(c);
		unlink(l);
	}
	for (int ms = 0;; ms += 100) {
		int fd = open(c, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);

		if (fd >= 0) {
			close(fd);
			if (link(c, l) == 0)
				return 1;
			if (errno != EEXIST) {           /* (a disk without links) */
				unlink(c);
				return -1;
			}
			unlink(c);
		} else if (errno != EEXIST) {
			return -1;
		}
		if (ms >= XAUTH_LOCK_MS)
			return 0;
		nanosleep(&pause, NULL);
	}
}

/* PATH (~/.Xauthority) with display DISPLAY_NO's COOKIE and its other
 * entries, 0600, under xauth's lock. 0: it can't be written, or another
 * program holds the lock (nothing is changed then). */
static inline int xauth_merge(const char *path, int display_no, const unsigned char *cookie)
{
	unsigned char *b = malloc(XAUTH_HOME_MAX + 64);
	char c[4096], l[4096];
	int lock, ok;
	size_t n;

	if (!b)
		return xauth_write(path, display_no, cookie, XAUTH_NOBODY, 0, 0600);
	lock = xauth_lock(path, c, l, sizeof c);
	if (lock == 0) {
		free(b);
		return 0;
	}
	n = xauth_others(path, display_no, b, XAUTH_HOME_MAX);
	/* ours last: it is for any address, those before it for their own */
	n += xauth_record(b + n, display_no, cookie);
	ok = xauth_store(path, b, n, XAUTH_NOBODY, 0, 0600);
	if (lock > 0) {
		unlink(c);
		unlink(l);
	}
	memset(b, 0, XAUTH_HOME_MAX + 64);
	free(b);
	return ok;
}

/* The server's file for display :N into BUF */
static inline void xauth_server_path(char *buf, size_t len, int display_no)
{
	snprintf(buf, len, "%s/xauth-%d", XAUTH_DIR, display_no);
}

#endif
