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
 *     /run/user/UID/Xauthority when the home folder can't be written):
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
 * A file holds one record (FamilyWild: any address, the display's number,
 * the name, the 16 bytes); see Xau's AuWriteAuth. Everything here is
 * defensive: odd files are not used.
 */
#ifndef XAUTH_FILE_H
#define XAUTH_FILE_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define XAUTH_DIR    "/run/my-login"
#define XAUTH_NAME   "MIT-MAGIC-COOKIE-1"
#define XAUTH_LEN    16                 /* the cookie's bytes */
#define XAUTH_MAX    4096               /* a file bigger than this is not read */
#define XAUTH_NOBODY ((uid_t)-1)        /* xauth_write: owner as it is made */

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

/*
 * PATH with display DISPLAY_NO's record (COOKIE), mode MODE, OWNER's
 * (XAUTH_NOBODY: whoever makes it). Written to PATH.new (made anew: never
 * through a link, never a file someone else made) and renamed over PATH,
 * so a reader sees the old file or the new one. 1: done
 */
static inline int xauth_write(const char *path, int display_no, const unsigned char *cookie,
                              uid_t owner, gid_t group, mode_t mode)
{
	unsigned char rec[64];
	char tmp[4096];
	size_t n = xauth_record(rec, display_no, cookie);
	int fd, ok;

	if ((size_t)snprintf(tmp, sizeof tmp, "%s.new", path) >= sizeof tmp)
		return 0;
	if (unlink(tmp) != 0 && errno != ENOENT)
		return 0;
	fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return 0;
	ok = write(fd, rec, n) == (ssize_t)n &&
	     (owner == XAUTH_NOBODY || fchown(fd, owner, group) == 0) &&
	     fchmod(fd, mode) == 0;
	memset(rec, 0, sizeof rec);
	if (close(fd) != 0)
		ok = 0;
	if (ok && rename(tmp, path) != 0)
		ok = 0;
	if (!ok)
		unlink(tmp);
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

/* The server's file for display :N into BUF */
static inline void xauth_server_path(char *buf, size_t len, int display_no)
{
	snprintf(buf, len, "%s/xauth-%d", XAUTH_DIR, display_no);
}

#endif
