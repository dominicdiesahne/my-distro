/*
 * my-guard-exec (1.7.0): starts a program behind one of my-guard's guards,
 * with the permissions you gave it (Settings, Permissions).
 *
 *     my-guard-exec GUARD [ARGS]                    (my-run runs this)
 *     my-guard-exec --sandbox[=OPTS] GUARD [ARGS]   (my-sandbox runs this;
 *                                       OPTS: no-net, home or no-net,home)
 *
 * my-guard (usr/sbin/my-guard) puts each program of the Start menu into a
 * folder next to its guard: /usr/bin/.my-guard/mpv behind /usr/bin/mpv.
 * That folder belongs to root and the group my-guard, mode 0710: only that
 * group may go into it. The program itself (0711) may be started by anyone
 * but read by nobody, so it can't be copied either. Nobody is in the
 * group. This program is "setgid my-guard" (mode 2755): it runs with the
 * group, opens the program (a file descriptor, not a path), gives the group
 * up for good and only then starts it, by that descriptor
 * (/proc/self/fd/N):
 *   - no line for it in your permissions file: the program itself, with
 *     the guard's path as its name (argv[0])
 *   - a line that takes something from it, or --sandbox: my-run --guarded
 *     N [--sandbox[=OPTS]] GUARD ARGS, which starts it in its sandbox
 *     (bubblewrap puts it at the guard's place there)
 * The program never runs with the group, nor does anything it starts.
 *
 * Started directly, /usr/bin/.my-guard/mpv says "Permission denied".
 *
 * It accepts nothing else: GUARD must be a file of root's that nobody else
 * may change, in a folder that has a .my-guard folder of root's and the
 * group my-guard which others can't open (only my-guard makes those). The
 * permissions file is read after the group is given up, so it is read
 * with your rights only. The kernel starts a setgid program in "secure
 * mode": glibc ignores LD_PRELOAD, LD_LIBRARY_PATH and the like for it and
 * takes them out of the environment.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MY_RUN
#define MY_RUN "/usr/bin/my-run"     /* (the tests build it with another one) */
#endif
#define PRIV ".my-guard"
#define PERMS "/.config/my-distro/permissions"

static void fail(const char *guard, const char *why)
{
	fprintf(stderr, "my-guard-exec: %s: %s\n", guard, why);
	exit(126);
}

/* Does the permissions file have a line that takes something from NAME?
 * Read like my-run reads it: the first line whose first word is NAME;
 * camera and microphone other than yes, home other than full (the first
 * of each; empty means the default). Words are split at spaces and tabs,
 * so it never finds less than my-run. */
static int restricted(const char *file, const char *name)
{
	static const char *keys[] = { "camera=", "microphone=", "home=" };
	static const char *dflt[] = { "yes", "yes", "full" };
	char *line = NULL, *w, *save;
	size_t size = 0, k;
	int seen[3] = { 0, 0, 0 }, r = 0, i;
	FILE *f = fopen(file, "r");

	if (!f)
		return 0;
	while (getline(&line, &size, f) >= 0) {
		w = strtok_r(line, " \t\n", &save);
		if (!w || strcmp(w, name) != 0)
			continue;
		while ((w = strtok_r(NULL, " \t\n", &save)))
			for (i = 0; i < 3; i++) {
				k = strlen(keys[i]);
				if (!seen[i] && !strncmp(w, keys[i], k)) {
					seen[i] = 1;
					if (w[k] && strcmp(w + k, dflt[i]) != 0)
						r = 1;
				}
			}
		break;
	}
	free(line);
	fclose(f);
	return r;
}

int main(int argc, char **argv)
{
	static const char *opts_ok[] = { "--sandbox", "--sandbox=no-net", "--sandbox=home",
					 "--sandbox=no-net,home", NULL };
	const char *opts = NULL, *guard, *name, *home;
	char dir[PATH_MAX], self[32], num[16], conf[PATH_MAX];
	struct stat st;
	struct passwd *pw;
	int i = 1, n, fd, dfd, pfd, sandbox;
	gid_t g;
	size_t len;
	char **av;

	/* stdin, stdout and stderr open, so no file of ours becomes one */
	while ((fd = open("/dev/null", O_RDWR)) >= 0 && fd < 3)
		;
	if (fd > 2)
		close(fd);

	if (argc > 1 && !strncmp(argv[1], "--sandbox", 9)) {
		for (n = 0; opts_ok[n] && strcmp(argv[1], opts_ok[n]); n++)
			;
		if (!opts_ok[n])
			argc = 0;                    /* (usage) */
		opts = argv[1];
		i = 2;
	}
	if (i >= argc) {
		fprintf(stderr, "usage: my-guard-exec [--sandbox[=no-net|home|no-net,home]] GUARD [ARGS]\n");
		return 2;
	}
	guard = argv[i];

	/* The guard: /FOLDER/NAME, a file of root's that only root may change */
	name = strrchr(guard, '/');
	if (guard[0] != '/' || strlen(guard) >= sizeof dir || !name[1] || name[1] == '.')
		fail(guard, "not a guard (a full path to one is needed)");
	len = (size_t)(name - guard);
	name++;
	memcpy(dir, guard, len);
	strcpy(dir + len, len ? "" : "/");
	dfd = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
	if (dfd < 0 || fstatat(dfd, name, &st, AT_SYMLINK_NOFOLLOW) < 0 ||
	    !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022))
		fail(guard, "not a guard");

	/* Its folder .my-guard: root's and the group's, closed to others */
	pfd = openat(dfd, PRIV, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (pfd < 0 || fstat(pfd, &st) < 0 || st.st_uid != 0 || st.st_gid != getegid() ||
	    (st.st_mode & 07))
		fail(guard, "no guarded program here (or my-guard-exec is not setgid my-guard)");

	/* The program (a link there leads to its file): only a path, no reading */
	fd = openat(pfd, name, O_PATH | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
	    (st.st_mode & 022))
		fail(guard, "its program is missing (or others may change it)");
	close(pfd);
	close(dfd);

	/* The group, for good (real, effective and saved): from here on only
	 * your own rights */
	g = getgid();
	if (setresgid(g, g, g) != 0 || getegid() != g)
		fail(guard, "can't give up the group my-guard");

	/* Your permissions file (in your home folder of /etc/passwd, so HOME
	 * pointing elsewhere doesn't change it) */
	pw = getpwuid(getuid());
	home = pw && pw->pw_dir[0] ? pw->pw_dir : getenv("HOME");
	conf[0] = '\0';
	if (home && snprintf(conf, sizeof conf, "%s%s", home, PERMS) >= (int)sizeof conf)
		conf[0] = '\0';
	sandbox = opts || (conf[0] && restricted(conf, name));

	/* A script's interpreter reads it through /proc/self/fd/N, my-run hands
	 * the program to bubblewrap that way: then N stays open across exec */
	if (sandbox || (st.st_mode & S_IROTH)) {
		n = fcntl(fd, F_GETFD);
		if (n < 0 || fcntl(fd, F_SETFD, n & ~FD_CLOEXEC) < 0)
			fail(guard, strerror(errno));
	}
	snprintf(self, sizeof self, "/proc/self/fd/%d", fd);
	if (!sandbox) {
		argv[i] = (char *)guard;             /* its name: the guard's path */
		execv(self, argv + i);
		fail(guard, strerror(errno));
	}

	/* my-run --guarded N [--sandbox[=OPTS]] GUARD ARGS */
	av = calloc((size_t)argc + 4, sizeof *av);
	if (!av)
		fail(guard, "out of memory");
	snprintf(num, sizeof num, "%d", fd);
	n = 0;
	av[n++] = MY_RUN;
	av[n++] = "--guarded";
	av[n++] = num;
	if (opts)
		av[n++] = (char *)opts;
	for (; i < argc; i++)
		av[n++] = argv[i];
	av[n] = NULL;
	if (conf[0])
		setenv("MY_GUARD_CONF", conf, 1);    /* (the same file for my-run) */
	else
		unsetenv("MY_GUARD_CONF");
	execv(MY_RUN, av);
	fail(guard, strerror(errno));
	return 126;
}
