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
 * Exit codes: 0 = saved, 2 = wrong password, 3 = needs the password
 * ("tighten" only), 1 = other error.
 */
#define _GNU_SOURCE
#include <crypt.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <shadow.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PERMS_DIR
#define PERMS_DIR "/var/lib/my-distro/permissions"   /* (the tests build it with another one) */
#endif
#define MAX_PROGS 256
#define MAX_INPUT (64 * 1024)
/* tests/t_permissions.sh builds it without root: -DTEST_HASH='"$6$..."'
 * (the password's hash instead of /etc/shadow's) and -DOWNER=UID (who owns
 * the folder and the files instead of root; no setuid) */
#ifndef OWNER
#define OWNER 0
#endif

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

/* A folder of root's that only root may change (made if missing); not a link */
static int root_dir(const char *path)
{
	struct stat st;

	if (mkdir(path, 0755) < 0 && errno != EEXIST)
		return 0;
	return lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == OWNER &&
	       !(st.st_mode & 022);
}

int main(int argc, char **argv)
{
	static struct entry old[MAX_PROGS], new[MAX_PROGS];
	char pass[256] = "", path[512], tmp[540], *text, *oldtext = NULL, parent[512], *slash;
	const char *cmd = argc > 1 ? argv[1] : "", *who = NULL;
	struct passwd *pw;
	struct stat st;
	int nold = 0, nnew, fd, dfd, ok;
	FILE *f;

	if (argc == 4 && !strcmp(argv[2], "--user"))
		who = argv[3];
	if ((strcmp(cmd, "set") && strcmp(cmd, "tighten")) || (argc != 2 && !who)) {
		fprintf(stderr, "usage: my-perms tighten|set [--user NAME]   (the list on standard input;\n"
		                "       for set your password first, on a line of its own)\n");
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
	if (!strcmp(cmd, "set") && getuid() != 0 && !password_ok(pw, pass)) {
		memset(pass, 0, sizeof pass);
		sleep(2);                        /* slows down guessing */
		fprintf(stderr, "my-perms: wrong password\n");
		return 2;
	}
	memset(pass, 0, sizeof pass);
	nnew = parse(text, new);
	if (nnew < 0)
		return fail("too many programs");

	if (OWNER == 0 && (setgid(0) != 0 || setuid(0) != 0))
		return fail("not installed setuid root");
	umask(022);
	snprintf(parent, sizeof parent, "%s", PERMS_DIR);
	slash = strrchr(parent, '/');
	if (slash && slash != parent) {
		*slash = '\0';
		mkdir(parent, 0755);             /* /var/lib/my-distro (not there before the first login) */
	}
	if (!root_dir(PERMS_DIR))
		return fail(PERMS_DIR " is missing or not root's");
	/* one change at a time: Settings saves at every click */
	dfd = open(PERMS_DIR, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dfd < 0 || flock(dfd, LOCK_EX) < 0)
		return fail(strerror(errno));
	snprintf(path, sizeof path, "%s/%s", PERMS_DIR, pw->pw_name);

	/* what it says now (none: every program has everything) */
	fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd >= 0) {
		if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (f = fdopen(fd, "r"))) {
			oldtext = read_all(f);
			fclose(f);
		} else
			close(fd);
		if (!oldtext)
			return fail("the saved list can't be read");
		nold = parse(oldtext, old);
		if (nold < 0)
			nold = 0;
	} else if (errno != ENOENT)
		return fail("the saved list can't be read");

	if (!strcmp(cmd, "tighten") && gives_back(old, nold, new, nnew)) {
		fprintf(stderr, "my-perms: that gives a program a permission back: it needs your password (my-perms set)\n");
		return 3;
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
