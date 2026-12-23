/*
 * my-perms (1.10.0): changes your app permissions (Settings, Permissions).
 *
 *     my-perms tighten [--user NAME]   standard input: the new list. Saved
 *                                      only if it takes permissions away
 *                                      and gives none back (exit 3 if it
 *                                      would give one back)
 *     my-perms set [--user NAME]       standard input: your password (the
 *                                      first line), then the new list
 *                                      (exit 2: wrong password)
 *     my-perms ask                     (1.14.0) standard input: the new list.
 *                                      If it gives a permission back, your
 *                                      password is asked on a screen of its
 *                                      own (my-perms-prompt), checked here
 *                                      and the list saved
 *
 * The list has a line per program that lacks a permission, as my-run reads
 * it:  PROGRAM camera=yes|no microphone=yes|no home=full|read|downloads|none
 * It lives in /var/lib/my-distro/permissions/USER, root's (0644): everyone
 * may read it (my-run and my-guard-exec read it with your rights), only
 * this program changes it. Until 1.9.0 it was ~/.config/my-distro/
 * permissions, so any program running as you could give itself back what
 * you took from it; now that needs your password, which a program doesn't
 * know. Taking a permission away needs none (a program can only limit
 * itself and the others more that way): the Settings app tries "tighten"
 * first and asks for the password only when "tighten" says 3.
 *
 * "Less" means, per program: camera and microphone yes > no, the home folder
 * full > read > downloads > none (downloads and none give the program a
 * folder of its own instead of your home folder, ~/.local/share/my-sandbox/
 * PROGRAM, which only it uses). A program without a line has everything.
 *
 * Installed setuid root (like my-checkpass). It checks the password of the
 * user who started it (getuid), never anyone else's, and changes only that
 * user's list; --user NAME is for root only (root needs no password). The
 * new list comes in on standard input and is written out again line by line
 * from what it understood, so nothing else ends up in the file: comments and
 * lines with odd program names are left out, values it doesn't know count
 * as my-run counted them (camera and microphone: anything but yes is no;
 * the home folder: anything but read, downloads or none is full), lines
 * that take nothing away are left out, and of two lines for one program
 * the first counts (as in my-run). The update (installed-fixups) and
 * "my-run --sync" bring an old ~/.config/my-distro/permissions here once;
 * a first list for a user only takes away, so that is "tighten" too.
 *
 * (1.11.0) Wrong passwords in a row make the next try wait: one check at a
 * time per user (a lock), and after the Nth wrong one in a row no password
 * of that user is checked for 2^N seconds (2, 4, 8, 16, 32, then 60 at
 * most); the right one starts again from 0. The count is in FAIL_DIR/USER
 * (root's, the folder 0700): "COUNT UNTIL" (UNTIL in milliseconds since
 * 1970, when the next check may come). A try is counted as wrong before
 * the password is checked and set back only when it was right, so stopping
 * my-perms during a check (kill) gains nothing; a wrong one still takes 2
 * seconds, with the lock held, so tries started side by side wait for each
 * other and then find the wait. A file that makes no sense counts as 0,
 * and a wait is never longer than 60 seconds from now (the clock went
 * back), so the count can't lock anyone out for good. Root needs no
 * password and so isn't counted.
 *
 * (1.14.0) "ask": the password on a screen of its own. Until 1.13.0 the
 * Settings app asked for it in a window of the session (X11), where other
 * programs can see the keys (XInput 2 raw events, XQueryKeymap, RECORD;
 * README, Limitations). Now Settings only says what it wants to change:
 * "ask" works out what the new list gives back (the saved list against
 * the new one, here, as root), becomes root altogether (so the user's
 * programs can't stop it, change its limits or read it), moves itself out
 * of the user's control group (they could freeze it) and starts
 * PROMPT (my-perms-prompt) with what is given back and who asked (the
 * program that started my-perms). The prompt runs an X server of its own
 * on a console of its own (another VT: the session's X server then gets no
 * keys at all), shows what is given back and sends the password it is
 * typed back here over a socket: "P PASSWORD"; this program checks it like
 * "set" (the same count of wrong passwords and waits) and answers
 * "R CODE [SECONDS]", so a wrong one can be typed again there. "C" =
 * cancelled (Escape, 2 minutes without a key, the console left). The list
 * is saved only if the saved one still gives back the same as shown (it
 * may have changed meanwhile: then nothing is saved). One screen at a
 * time, and the next one only PROMPT_PAUSE seconds after (so a program
 * can't keep the screen up). The console the session was on comes back
 * when the prompt ends, also when it crashed (here, if the prompt's
 * console is still shown). A list that only takes away is saved as with
 * "tighten"; root needs no password ("set"). PROMPT_OFF (root's, made by
 * hand or by the tests) switches the screen off: exit 5, and the Settings
 * app then asks in its window as before (with a warning in red, spoken).
 * (1.19.0) Only then: a screen that can't be shown is exit 8, and nothing
 * is asked, so that a password asked for without Ctrl+Alt+Del
 * (my-secure-key, my-perms-prompt) is never the system's.
 *
 * Exit codes: 0 = saved, 2 = wrong password, 3 = needs the password
 * ("tighten" only), 4 = (1.11.0) too many wrong passwords in a row: not
 * checked, try again in the seconds it says (or another check took too
 * long), 1 = other error; (1.14.0, "ask") 5 = the password screen is
 * switched off, 6 = cancelled there, 7 = another password screen is open (or
 * one just ended), 8 = (1.19.0) it can't be shown.
 */
#define _GNU_SOURCE
#include <crypt.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/vt.h>
#include <poll.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef PERMS_DIR
#define PERMS_DIR "/var/lib/my-distro/permissions"   /* (the tests build it with another one) */
#endif
#ifndef FAIL_DIR
#define FAIL_DIR "/var/lib/my-distro/perms-fail"     /* (1.11.0; the same) */
#endif
#define MAX_PROGS 256
#define MAX_INPUT (64 * 1024)
/* tests/t_permissions.sh builds it without root: -DTEST_HASH='"$6$..."'
 * (the password's hash instead of /etc/shadow's) and -DOWNER=UID (who owns
 * the folder and the files instead of root; no setuid) */
#ifndef OWNER
#define OWNER 0
#endif
/* The waits' unit in milliseconds. The tests build it with a shorter one
 * (-DUNIT_MS=100) so they don't take minutes; only in their build without
 * root (the environment of a setuid program is the caller's, so nothing
 * there may shorten a wait) */
#ifndef UNIT_MS
#define UNIT_MS 1000
#endif
#if OWNER == 0 && UNIT_MS != 1000
#error "UNIT_MS is for the tests' build (-DOWNER) only"
#endif
#define WRONG_WAIT 2     /* units a wrong password takes, the lock held */
#define MAX_WAIT 60      /* units: the longest wait after wrong passwords */
#define LOCK_WAIT 10     /* units to wait for another check to end */
#define REC 32           /* bytes of the count's file: "%10d %20lld\n" */

/* (1.14.0) "ask": the password screen (the tests build it with a fake one
 * and folders of their own) */
#ifndef PROMPT
#define PROMPT "/usr/libexec/my-perms-prompt"
#endif
#ifndef PROMPT_OFF
#define PROMPT_OFF "/etc/my-distro/perms-prompt-off"
#endif
#ifndef PROMPT_RUN
#define PROMPT_RUN "/run/my-perms-prompt"       /* root's (0700): "lock" */
#endif
#define PROMPT_LIMIT 600 /* seconds: the longest a screen may stay (it ends
                            itself after 2 minutes without a key) */
#define PROMPT_START 60  /* seconds for it to show up ("S") */
#define PROMPT_PAUSE 3   /* seconds after a screen before the next one */
#define DESC_MAX (MAX_PROGS * 3 * 96)

struct entry {
	char prog[64];
	int camera, mic, home;       /* 1 = yes / 0 = no; home: 3 full, 2 read, 1 downloads, 0 none */
};
static const char *home_names[] = { "none", "downloads", "read", "full" };

/* A program's name as Settings and my-run use it (the basename of its
 * command): letters, digits and . _ + -, not starting with . or - */
static int valid_prog(const char *s)
{
	size_t n = strlen(s);

	if (n == 0 || n >= sizeof ((struct entry *)0)->prog || s[0] == '.' || s[0] == '-')
		return 0;
	for (; *s; s++)
		if (!isalnum((unsigned char)*s) && !strchr("._+-", *s))
			return 0;
	return 1;
}

/* The list in TEXT (changed: cut into words), as my-run reads it. Returns
 * the number of programs, -1 if there are too many. */
static int parse(char *text, struct entry *e)
{
	static const char *keys[] = { "camera=", "microphone=", "home=" };
	char *line, *next, *w, *save;
	int n = 0;

	for (line = text; line; line = next) {
		int seen[3] = { 0, 0, 0 }, dup = 0;
		struct entry x;

		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		w = strtok_r(line, " \t\r", &save);
		if (!w || w[0] == '#' || !valid_prog(w))
			continue;
		snprintf(x.prog, sizeof x.prog, "%s", w);
		x.camera = x.mic = 1;
		x.home = 3;
		while ((w = strtok_r(NULL, " \t\r", &save)))
			for (int i = 0; i < 3; i++) {
				size_t k = strlen(keys[i]);
				const char *v = w + k;

				if (seen[i] || strncmp(w, keys[i], k))
					continue;
				seen[i] = 1;
				if (!*v)
					continue;                    /* (empty: the default) */
				if (i == 0)
					x.camera = !strcmp(v, "yes");
				else if (i == 1)
					x.mic = !strcmp(v, "yes");
				else if (!strcmp(v, "read"))
					x.home = 2;
				else if (!strcmp(v, "downloads"))
					x.home = 1;
				else if (!strcmp(v, "none"))
					x.home = 0;
			}
		for (int j = 0; j < n; j++)
			dup |= !strcmp(e[j].prog, x.prog);
		if (dup)
			continue;                            /* the first line counts */
		if (n >= MAX_PROGS)
			return -1;
		e[n++] = x;
	}
	return n;
}

static const struct entry *find(const struct entry *e, int n, const char *prog)
{
	for (int i = 0; i < n; i++)
		if (!strcmp(e[i].prog, prog))
			return &e[i];
	return NULL;
}

/* Does NEW give any program something OLD took from it? */
static int gives_back(const struct entry *old, int nold, const struct entry *new, int nnew)
{
	static const struct entry all = { "", 1, 1, 3 };

	for (int i = 0; i < nold; i++) {
		const struct entry *o = &old[i], *x = find(new, nnew, o->prog);

		if (!x)
			x = &all;
		if (x->camera > o->camera || x->mic > o->mic || x->home > o->home)
			return 1;
	}
	return 0;                /* (programs only NEW names: only taken from) */
}

/* (1.14.0) What NEW gives back, as the password screen shows it: a line
 * each, "G PROGRAM camera", "G PROGRAM microphone", "G PROGRAM home=LEVEL"
 * (what the home folder becomes). Returns the number of lines. */
static int describe(const struct entry *old, int nold, const struct entry *new, int nnew,
                    char *buf, size_t len)
{
	static const struct entry all = { "", 1, 1, 3 };
	size_t used = 0;
	int n = 0;

	buf[0] = '\0';
	for (int i = 0; i < nold; i++) {
		const struct entry *o = &old[i], *x = find(new, nnew, o->prog);

		if (!x)
			x = &all;
		if (x->camera > o->camera)
			used += snprintf(buf + used, len - used, "G %s camera\n", o->prog), n++;
		if (used < len && x->mic > o->mic)
			used += snprintf(buf + used, len - used, "G %s microphone\n", o->prog), n++;
		if (used < len && x->home > o->home)
			used += snprintf(buf + used, len - used, "G %s home=%s\n", o->prog,
			                 home_names[x->home]), n++;
		if (used >= len)
			break;                       /* (can't be: DESC_MAX is enough) */
	}
	return n;
}

/* The rest of standard input (at most MAX_INPUT bytes), or NULL */
static char *read_all(FILE *in)
{
	char *buf = malloc(MAX_INPUT + 1);
	size_t len = 0, r;

	if (!buf)
		return NULL;
	while (len < MAX_INPUT && (r = fread(buf + len, 1, MAX_INPUT - len, in)) > 0)
		len += r;
	if (len >= MAX_INPUT && fgetc(in) != EOF) {
		free(buf);
		return NULL;
	}
	buf[len] = '\0';
	return buf;
}

/* The user's own password (as my-checkpass checks it) */
static int password_ok(const struct passwd *pw, const char *typed)
{
#ifdef TEST_HASH
	const char *hash = pw ? TEST_HASH : NULL;
#else
	struct spwd *sp = getspnam(pw->pw_name);
	const char *hash = sp ? sp->sp_pwdp : pw->pw_passwd;
#endif
	char *h;

	if (!hash || hash[0] == '!' || hash[0] == '*')
		return 0;                       /* locked */
	if (hash[0] == '\0')
		return 1;                       /* no password set */
	h = crypt(typed, hash);
	return h && strcmp(h, hash) == 0;
}

static int fail(const char *why)
{
	fprintf(stderr, "my-perms: %s\n", why);
	return 1;
}

/* A folder of root's that only root may change (made if missing, with the
 * folder above it); not a link. MODE: what the others may do at most
 * (0755: look in; 0700: nothing). */
static int root_dir(const char *path, mode_t mode)
{
	char parent[512], *slash;
	struct stat st;

	snprintf(parent, sizeof parent, "%s", path);
	slash = strrchr(parent, '/');
	if (slash && slash != parent) {
		*slash = '\0';
		mkdir(parent, 0755);             /* /var/lib/my-distro (not there before the first login) */
	}
	if (mkdir(path, mode) < 0 && errno != EEXIST)
		return 0;
	return lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == OWNER &&
	       !(st.st_mode & 0777 & ~mode);
}

/* --- 1.11.0: wrong passwords in a row (see the top) ------------------------ */

static long long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_REALTIME, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void wait_ms(long long ms)
{
	struct timespec t = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000 };

	while (nanosleep(&t, &t) < 0 && errno == EINTR)
		;
}

/* The wait after the Nth wrong password in a row, in units */
static long long wait_after(int n)
{
	long long w = WRONG_WAIT;

	while (--n > 0 && w < MAX_WAIT)
		w *= 2;
	return w < MAX_WAIT ? w : MAX_WAIT;
}

/* The count's file of user NAME, locked: one check at a time. -1: it
 * can't be (the folder or the file isn't root's, a link, ...); -2: another
 * check holds it longer than LOCK_WAIT. */
static int count_open(const char *name)
{
	char path[600];
	struct stat st;
	int fd;

	if (!root_dir(FAIL_DIR, 0700))
		return -1;
	snprintf(path, sizeof path, "%s/%s", FAIL_DIR, name);
	fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_NOCTTY | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_uid != OWNER) {
		close(fd);
		return -1;
	}
	/* (not a blocking flock: a check stopped with SIGSTOP holds the lock) */
	for (int i = 0; flock(fd, LOCK_EX | LOCK_NB) < 0; i++) {
		if (errno != EWOULDBLOCK || i >= LOCK_WAIT * 10) {
			int busy = errno == EWOULDBLOCK;

			close(fd);
			return busy ? -2 : -1;
		}
		wait_ms(UNIT_MS / 10);
	}
	return fd;
}

/* What it says: the count (0 to 100) and UNTIL; nonsense counts as 0 */
static void count_read(int fd, int *count, long long *until)
{
	char buf[REC + 1], *end, *end2;
	ssize_t r = pread(fd, buf, REC, 0);
	long long c, u;

	*count = 0;
	*until = 0;
	if (r <= 0)
		return;
	buf[r] = '\0';
	c = strtoll(buf, &end, 10);
	u = strtoll(end, &end2, 10);
	if (end == buf || end2 == end || c < 0 || u < 0 || (*end2 && *end2 != '\n'))
		return;
	*count = c > 100 ? 100 : (int)c;
	*until = u;
}

static int count_write(int fd, int count, long long until)
{
	char buf[64];

	return snprintf(buf, sizeof buf, "%10d %20lld\n", count, until) == REC &&
	       pwrite(fd, buf, REC, 0) == REC;
}

/* "set" by a user: is TYPED the password? 0 = yes, else the exit code
 * (2: wrong, 4: not checked now, *WAIT_S: try again in so many seconds;
 * 1: an error) */
static int check_password(const struct passwd *pw, const char *typed, long long *wait_s)
{
	struct rlimit big = { RLIM_INFINITY, RLIM_INFINITY };
	long long now, until;
	int count, fd;

	*wait_s = 0;
	/* the limits are the caller's: no file size limit may keep the count
	 * from being saved (in the tests' build, without root, as it may) */
	if (setrlimit(RLIMIT_FSIZE, &big) != 0 && OWNER == 0)
		return fail("can't lift the file size limit");
	fd = count_open(pw->pw_name);
	if (fd == -2) {
		fprintf(stderr, "my-perms: another password check is still running: try again later\n");
		*wait_s = LOCK_WAIT;
		return 4;
	}
	if (fd < 0)
		return fail("can't count wrong passwords (" FAIL_DIR ")");
	count_read(fd, &count, &until);
	now = now_ms();
	if (until > now + MAX_WAIT * UNIT_MS)
		until = now + MAX_WAIT * UNIT_MS;    /* (the clock went back) */
	if (until > now) {
		*wait_s = (until - now + UNIT_MS - 1) / UNIT_MS;
		fprintf(stderr, "my-perms: too many wrong passwords: try again in %lld s\n", *wait_s);
		close(fd);
		return 4;
	}
	/* counted as wrong before the check: stopping it gains nothing */
	if (!count_write(fd, count + 1, now + wait_after(count + 1) * UNIT_MS)) {
		close(fd);
		return fail("can't count wrong passwords");
	}
	if (!password_ok(pw, typed)) {
		wait_ms(WRONG_WAIT * UNIT_MS);   /* the lock held: the next one waits */
		fprintf(stderr, "my-perms: wrong password\n");
		close(fd);                       /* ("ask" checks again in the same process) */
		return 2;
	}
	count_write(fd, 0, 0);
	close(fd);
	return 0;
}

/* --- 1.14.0: "ask", the password on a screen of its own (see the top) ------- */

/* The console shown now (N of ttyN), 0 if unknown */
static int vt_active(void)
{
	char buf[16] = "";
	FILE *f = fopen("/sys/class/tty/tty0/active", "r");
	int vt = 0;

	if (f) {
		if (fgets(buf, sizeof buf, f))
			sscanf(buf, "tty%d", &vt);
		fclose(f);
	}
	return vt;
}

static void vt_show(int vt)
{
	int fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);

	if (fd >= 0) {
		if (ioctl(fd, VT_ACTIVATE, vt) != 0) {
			/* (nothing more to try) */
		}
		close(fd);
	}
}

/* (1.19.0) The password screen locks the switching between consoles */
static void vt_unlock(void)
{
	int fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);

	if (fd >= 0) {
		if (ioctl(fd, VT_UNLOCKSWITCH, 0) != 0) {
			/* (nothing more to try) */
		}
		close(fd);
	}
}

/* Who asked: the program that started my-perms (a hint only: a program
 * can also start my-perms from a copy of the Settings app) */
static void asker(char *buf, size_t len)
{
	char link[64];
	ssize_t n;

	snprintf(link, sizeof link, "/proc/%d/exe", (int)getppid());
	n = readlink(link, buf, len - 1);
	buf[n > 0 ? n : 0] = '\0';
	for (char *p = buf; *p; p++)
		if ((unsigned char)*p < 0x20 || *p == 0x7f)
			*p = '?';
	if (!buf[0])
		snprintf(buf, len, "?");
}

/* A line from FD (without the "\n") by DEADLINE (ms): 1, 0 at its end or
 * after the deadline */
static int read_line(int fd, char *buf, size_t len, long long deadline)
{
	size_t n = 0;

	for (;;) {
		struct pollfd p = { fd, POLLIN, 0 };
		long long left = deadline - now_ms();
		char c;
		ssize_t r;

		if (left <= 0)
			return 0;
		r = poll(&p, 1, left > 1000 ? 1000 : (int)left);
		if (r < 0 && errno != EINTR)
			return 0;
		if (r <= 0)
			continue;
		r = read(fd, &c, 1);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return 0;
		if (c == '\n') {
			buf[n] = '\0';
			return 1;
		}
		if (n + 1 < len)
			buf[n++] = c;
	}
}

static void write_all(int fd, const char *s)
{
	size_t len = strlen(s);

	while (len > 0) {
		ssize_t w = write(fd, s, len);

		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return;
		s += w;
		len -= (size_t)w;
	}
}

/* Root altogether, with root's limits, out of the user's control group:
 * the user's programs can't stop, slow down, freeze or read this program
 * and the screen any more (only in the build for root) */
static int become_root(void)
{
	static const struct { int res; rlim_t soft, hard; } lim[] = {
		{ RLIMIT_AS, RLIM_INFINITY, RLIM_INFINITY }, { RLIMIT_DATA, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_FSIZE, RLIM_INFINITY, RLIM_INFINITY }, { RLIMIT_NPROC, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_CPU, RLIM_INFINITY, RLIM_INFINITY }, { RLIMIT_RSS, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_MEMLOCK, 8 << 20, 8 << 20 }, { RLIMIT_STACK, 8 << 20, RLIM_INFINITY },
		{ RLIMIT_NOFILE, 1024, 4096 }, { RLIMIT_CORE, 0, 0 },
	};
	FILE *f;

	if (OWNER != 0)
		return 1;
	if (setgroups(0, NULL) != 0 || setresgid(0, 0, 0) != 0 || setresuid(0, 0, 0) != 0)
		return 0;
	for (size_t i = 0; i < sizeof lim / sizeof lim[0]; i++) {
		struct rlimit r = { lim[i].soft, lim[i].hard };

		setrlimit(lim[i].res, &r);
	}
	if (setpriority(PRIO_PROCESS, 0, 0) != 0) {
		/* (as it was) */
	}
	if ((f = fopen("/sys/fs/cgroup/cgroup.procs", "w"))) {   /* (the top: root's) */
		fprintf(f, "%d\n", (int)getpid());
		fclose(f);
	}
	return 1;
}

/* One screen at a time, PROMPT_PAUSE seconds apart: the lock's file
 * (locked), -1: busy (exit 7), -2: an error */
static int prompt_lock(void)
{
	char buf[32] = "";
	long long until;
	int fd;

	if (!root_dir(PROMPT_RUN, 0700))
		return -2;
	fd = open(PROMPT_RUN "/lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_NOCTTY | O_CLOEXEC, 0600);
	if (fd < 0)
		return -2;
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		close(fd);
		return -1;
	}
	if (pread(fd, buf, sizeof buf - 1, 0) > 0 && (until = atoll(buf)) > now_ms() &&
	    until < now_ms() + (PROMPT_PAUSE + 1) * 1000LL) {
		close(fd);
		return -1;
	}
	return fd;
}

static void prompt_unlock(int fd)
{
	char buf[32];
	int n = snprintf(buf, sizeof buf, "%20lld\n", now_ms() + PROMPT_PAUSE * 1000LL);

	if (pwrite(fd, buf, n, 0) != n) {
		/* (no pause then) */
	}
	close(fd);
}

/* Shows the password screen for what DESC gives back and checks what is
 * typed there. 0 = the right password, else the exit code (5 to 8, 1). */
static int ask(const struct passwd *pw, const char *desc)
{
	char who[256], line[512], reply[64];
	long long deadline, wait_s;
	int sv[2], lock, shown = 0, right = 0, orig_vt, prompt_vt = 0, st;
	pid_t pid;
	void (*old_pipe)(int);

	if (access(PROMPT_OFF, F_OK) == 0) {
		fprintf(stderr, "my-perms: the password screen is switched off (" PROMPT_OFF ")\n");
		return 5;
	}
	asker(who, sizeof who);
	if (!become_root())
		return fail("not installed setuid root");
	lock = prompt_lock();
	if (lock == -1) {
		fprintf(stderr, "my-perms: another password screen is open: try again in a moment\n");
		return 7;
	}
	if (lock < 0)
		return fail("can't lock " PROMPT_RUN);
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
		prompt_unlock(lock);
		return fail(strerror(errno));
	}
	orig_vt = vt_active();
	pid = fork();
	if (pid == 0) {
		/* a clean start: nothing of the caller's environment, its own
		 * session (no terminal, its own process group, which is stopped
		 * as a whole), the socket on 3 */
		char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", NULL };
		int s = fcntl(sv[1], F_DUPFD, 10), null = open("/dev/null", O_RDWR);

		setsid();
		if (s < 0 || null < 0 || dup2(null, 0) < 0 || dup2(null, 1) < 0 || dup2(s, 3) != 3)
			_exit(5);
		for (int i = 4; i < 4096; i++)        /* (nothing the caller left open) */
			close(i);
		if (OWNER == 0) {
			int log = open("/var/log/my-perms-prompt.log",
			               O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);

			if (log >= 0)
				dup2(log, 2);
		}
		umask(022);
		execle(PROMPT, "my-perms-prompt", "--user", pw->pw_name, (char *)NULL, envp);
		_exit(5);
	}
	close(sv[1]);
	if (pid < 0) {
		close(sv[0]);
		prompt_unlock(lock);
		return fail(strerror(errno));
	}
	old_pipe = signal(SIGPIPE, SIG_IGN);
	/* what it is to show: the lines, who asked, an empty line */
	write_all(sv[0], desc);
	snprintf(line, sizeof line, "A %s\n\n", who);
	write_all(sv[0], line);

	deadline = now_ms() + PROMPT_START * 1000LL;
	while (!right && read_line(sv[0], line, sizeof line, deadline)) {
		if (!strncmp(line, "V ", 2))
			prompt_vt = atoi(line + 2);           /* its console */
		else if (!strcmp(line, "S")) {
			shown = 1;                            /* it is on the screen */
			deadline = now_ms() + PROMPT_LIMIT * 1000LL;
		} else if (shown && !strncmp(line, "P ", 2)) {
			int r = check_password(pw, line + 2, &wait_s);

			snprintf(reply, sizeof reply, "R %d %lld\n", r, wait_s);
			write_all(sv[0], reply);
			right = r == 0;
		} else if (!strcmp(line, "C"))
			break;                                /* cancelled */
		memset(line, 0, sizeof line);
	}
	memset(line, 0, sizeof line);
	/* the right password: it ends by itself when it reads the reply;
	 * otherwise (cancelled, gone, too long) it is told to end now */
	for (int i = 0; i < (right ? 200 : 0) && waitpid(pid, &st, WNOHANG) == 0; i++)
		wait_ms(50);
	close(sv[0]);
	kill(-pid, SIGTERM);
	for (int i = 0; i < 100 && waitpid(pid, &st, WNOHANG) == 0; i++)
		wait_ms(50);
	if (waitpid(pid, &st, WNOHANG) == 0) {
		kill(-pid, SIGKILL);
		waitpid(pid, &st, 0);
	}
	/* the session's console back, if the prompt left its own shown (it
	 * crashed, or was stopped before it could switch back; 1.19.0: and the
	 * consoles locked) */
	if (prompt_vt > 0)
		vt_unlock();
	/* (1.19.0: again until it is there: its X server, which ends with it,
	 * may take a moment to let the console go) */
	for (int i = 0; i < 100 && prompt_vt > 0 && orig_vt > 0 && orig_vt != prompt_vt &&
	     vt_active() == prompt_vt; i++) {
		vt_show(orig_vt);
		wait_ms(100);
	}
	signal(SIGPIPE, old_pipe);
	prompt_unlock(lock);
	if (right)
		return 0;
	return shown ? 6 : 8;
}

/* The list saved at PATH into OLD: the number of programs (0: none saved,
 * every program has everything), -1: it can't be read */
static int read_saved(const char *path, struct entry *old)
{
	char *oldtext = NULL;
	struct stat st;
	FILE *f;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC), n;

	if (fd < 0)
		return errno == ENOENT ? 0 : -1;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (f = fdopen(fd, "r"))) {
		oldtext = read_all(f);
		fclose(f);
	} else
		close(fd);
	if (!oldtext)
		return -1;
	n = parse(oldtext, old);
	free(oldtext);
	return n < 0 ? 0 : n;
}

int main(int argc, char **argv)
{
	static struct entry old[MAX_PROGS], new[MAX_PROGS];
	static char shown[DESC_MAX], now[DESC_MAX];
	char pass[256] = "", path[512], tmp[540], *text;
	const char *cmd = argc > 1 ? argv[1] : "", *who = NULL;
	struct passwd *pw;
	int nold = 0, nnew, fd, dfd, ok, asked = 0;
	FILE *f;

	if (argc == 4 && !strcmp(argv[2], "--user"))
		who = argv[3];
	if ((strcmp(cmd, "set") && strcmp(cmd, "tighten") && strcmp(cmd, "ask")) ||
	    (argc != 2 && !who)) {
		fprintf(stderr, "usage: my-perms tighten|set|ask [--user NAME]   (the list on standard input;\n"
		                "       for set your password first, on a line of its own; ask asks\n"
		                "       for it on a screen of its own)\n");
		return 1;
	}
	if (who && getuid() != 0)
		return fail("only root may change another user's permissions");
	pw = who ? getpwnam(who) : getpwuid(getuid());
	if (!pw || !pw->pw_name[0] || strchr(pw->pw_name, '/') || pw->pw_name[0] == '.')
		return fail("no such user");

	if (!strcmp(cmd, "set")) {
		if (!fgets(pass, sizeof pass, stdin))
			pass[0] = '\0';
		pass[strcspn(pass, "\n")] = '\0';
	}
	text = read_all(stdin);
	if (!text)
		return fail("the list is too long");
	umask(022);
	if (!strcmp(cmd, "set") && getuid() != 0) {
		/* (root's group already: what it makes is root's alone) */
		long long wait_s;
		int r = OWNER == 0 && setgid(0) != 0 ? fail("not installed setuid root")
		                                     : check_password(pw, pass, &wait_s);

		memset(pass, 0, sizeof pass);
		if (r != 0)
			return r;
	}
	memset(pass, 0, sizeof pass);
	nnew = parse(text, new);
	if (nnew < 0)
		return fail("too many programs");
	snprintf(path, sizeof path, "%s/%s", PERMS_DIR, pw->pw_name);

	/* (1.14.0) ask: what it gives back, on the password screen (nothing
	 * given back: saved as with tighten; root: as with set) */
	if (!strcmp(cmd, "ask") && getuid() != 0) {
		nold = read_saved(path, old);
		if (nold < 0)
			return fail("the saved list can't be read");
		if (describe(old, nold, new, nnew, shown, sizeof shown) == 0)
			cmd = "tighten";
		else {
			int r = ask(pw, shown);

			if (r != 0)
				return r;
			asked = 1;
		}
	}

	if (OWNER == 0 && (setgid(0) != 0 || setuid(0) != 0))
		return fail("not installed setuid root");
	if (!root_dir(PERMS_DIR, 0755))
		return fail(PERMS_DIR " is missing or not root's");
	/* one change at a time: Settings saves at every click */
	dfd = open(PERMS_DIR, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dfd < 0 || flock(dfd, LOCK_EX) < 0)
		return fail(strerror(errno));

	/* what it says now (none: every program has everything) */
	nold = read_saved(path, old);
	if (nold < 0)
		return fail("the saved list can't be read");

	if (!strcmp(cmd, "tighten") && gives_back(old, nold, new, nnew)) {
		fprintf(stderr, "my-perms: that gives a program a permission back: it needs your password (my-perms set)\n");
		return 3;
	}
	/* (1.14.0) the password was for what the screen showed: if the saved
	 * list changed meanwhile so that the new one gives back something
	 * else, nothing is saved */
	if (asked && (describe(old, nold, new, nnew, now, sizeof now), strcmp(now, shown))) {
		fprintf(stderr, "my-perms: the saved list changed while the password was asked: nothing saved, try again\n");
		return 1;
	}

	snprintf(tmp, sizeof tmp, "%s/.%s.%d", PERMS_DIR, pw->pw_name, (int)getpid());
	unlink(tmp);
	fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0 || !(f = fdopen(fd, "w")))
		return fail(strerror(errno));
	fprintf(f, "# App permissions of %s (Settings, Permissions; my-run applies them).\n"
	           "# Changed only through my-perms: giving a permission back needs the password.\n"
	           "# PROGRAM camera=yes|no microphone=yes|no home=full|read|downloads|none\n",
	        pw->pw_name);
	for (int i = 0; i < nnew; i++)
		if (!new[i].camera || !new[i].mic || new[i].home != 3)   /* (lines that take nothing: left out) */
			fprintf(f, "%s camera=%s microphone=%s home=%s\n", new[i].prog,
			        new[i].camera ? "yes" : "no", new[i].mic ? "yes" : "no",
			        home_names[new[i].home]);
	ok = fflush(f) == 0 && fchmod(fd, 0644) == 0 &&
	     fchown(fd, OWNER, OWNER == 0 ? 0 : (gid_t)-1) == 0 && fsync(fd) == 0;
	ok &= fclose(f) == 0;
	if (!ok || rename(tmp, path) != 0) {
		unlink(tmp);
		return fail("can't save the list");
	}
	close(dfd);
	return 0;
}
