/*
 * libmy-guard-exe.so (1.8.0): a program that my-guard closed (the real
 * binary behind a guarded script: Chromium's chromium.bin) finds its own
 * files and starts its own helper processes.
 *
 * my-guard moves such a program into the folder .my-guard next to its
 * files: /usr/lib/chromium/.my-guard/chromium.bin, and leaves a file at
 * its old place that nobody may start (Permission denied). Only
 * my-guard-exec may open .my-guard; the program runs from the file it
 * opened (/proc/self/fd/N), and the kernel names it by its real place
 * (/proc/self/exe). A program that looks for its own files next to itself
 * (Chromium: resources.pak, locales/, icudtl.dat, its V8 snapshots, the
 * libraries it opens) would look into .my-guard, which its user can't
 * open; one that starts itself again by that name (Chromium's zygote, GPU
 * and utility processes) would fail.
 *
 * This library is linked into the program (install-tree: patchelf
 * --add-needed puts it first, so these functions are the ones the program
 * calls) and does two things, only while the program runs from .my-guard:
 *   - readlink("/proc/self/exe") answers its public place, without the
 *     folder: /usr/lib/chromium/chromium.bin. Its files are next to it.
 *   - starting that place (execv, execvp, execve, posix_spawn) starts
 *     /proc/self/exe instead: the same program, which the kernel lets it
 *     start again without opening .my-guard (the file is 0755, the folder
 *     isn't needed for /proc/self/exe).
 * Everything else goes to the C library unchanged. It gives no rights: the
 * program still can't open .my-guard, and it starts only itself.
 */
#define _GNU_SOURCE
#undef _FORTIFY_SOURCE                 /* (its inline readlink() would clash with ours) */
#include <dlfcn.h>
#include <spawn.h>
#include <string.h>
#include <unistd.h>

#define PRIV "/.my-guard/"
#define SELF "/proc/self/exe"
#define DELETED " (deleted)"          /* (the kernel adds it once the file is replaced) */

typedef ssize_t (*readlink_fn)(const char *, char *, size_t);
typedef ssize_t (*readlinkat_fn)(int, const char *, char *, size_t);
typedef ssize_t (*readlink_chk_fn)(const char *, char *, size_t, size_t);
typedef ssize_t (*readlinkat_chk_fn)(int, const char *, char *, size_t, size_t);
typedef int (*execv_fn)(const char *, char *const[]);
typedef int (*execve_fn)(const char *, char *const[], char *const[]);
typedef int (*spawn_fn)(pid_t *, const char *, const posix_spawn_file_actions_t *,
			const posix_spawnattr_t *, char *const[], char *const[]);

static readlink_fn next_readlink;
static readlinkat_fn next_readlinkat;
static readlink_chk_fn next_readlink_chk;
static readlinkat_chk_fn next_readlinkat_chk;
static execv_fn next_execv, next_execvp;
static execve_fn next_execve;
static spawn_fn next_spawn, next_spawnp;

static int ready;

/* The C library's functions, looked up once when the program loads (not
 * later: a child between fork and exec must not take the loader's lock).
 * LOAD: for a library whose constructor runs before ours and calls one. */
#define LOAD() do { if (!ready) init(); } while (0)
__attribute__((constructor)) static void init(void)
{
	ready = 1;
	next_readlink = (readlink_fn)dlsym(RTLD_NEXT, "readlink");
	next_readlinkat = (readlinkat_fn)dlsym(RTLD_NEXT, "readlinkat");
	next_readlink_chk = (readlink_chk_fn)dlsym(RTLD_NEXT, "__readlink_chk");
	next_readlinkat_chk = (readlinkat_chk_fn)dlsym(RTLD_NEXT, "__readlinkat_chk");
	next_execv = (execv_fn)dlsym(RTLD_NEXT, "execv");
	next_execvp = (execv_fn)dlsym(RTLD_NEXT, "execvp");
	next_execve = (execve_fn)dlsym(RTLD_NEXT, "execve");
	next_spawn = (spawn_fn)dlsym(RTLD_NEXT, "posix_spawn");
	next_spawnp = (spawn_fn)dlsym(RTLD_NEXT, "posix_spawnp");
}

/* Is PATH this process's own /proc/.../exe? (its number in digits, no
 * printf: this also runs between fork and exec) */
static int self_exe(const char *path)
{
	char num[24], *p = num + sizeof num;
	unsigned long n = (unsigned long)getpid();

	if (!path || strncmp(path, "/proc/", 6) != 0)
		return 0;
	path += 6;
	if (!strcmp(path, "self/exe") || !strcmp(path, "thread-self/exe"))
		return 1;
	*--p = '\0';
	do
		*--p = (char)('0' + n % 10);
	while ((n /= 10));
	return !strncmp(path, p, strlen(p)) && !strcmp(path + strlen(p), "/exe");
}

/* BUF (N bytes, not terminated): ".../FOLDER/.my-guard/NAME" becomes
 * ".../FOLDER/NAME" (the last folder only; " (deleted)" may follow) */
static ssize_t public_path(char *buf, ssize_t n)
{
	size_t k = sizeof PRIV - 1;

	for (ssize_t i = n - (ssize_t)k; i >= 0; i--) {
		if (memcmp(buf + i, PRIV, k) != 0)
			continue;
		if (memchr(buf + i + k, '/', (size_t)(n - i) - k))
			return n;                            /* (not the last folder) */
		memmove(buf + i + 1, buf + i + k, (size_t)(n - i) - k);
		return n - (ssize_t)(k - 1);
	}
	return n;
}

/* PATH, or /proc/self/exe when PATH is this program's public place (and it
 * runs from .my-guard) */
static const char *exe_path(const char *path)
{
	char buf[4096];
	ssize_t n, m;
	size_t d = sizeof DELETED - 1;

	if (!path || path[0] != '/')
		return path;
	n = next_readlink(SELF, buf, sizeof buf - 1);
	if (n <= 0 || n >= (ssize_t)sizeof buf - 1)
		return path;
	m = public_path(buf, n);
	if (m == n)
		return path;                             /* (not from .my-guard) */
	buf[m] = '\0';
	if ((size_t)m > d && !strcmp(buf + m - d, DELETED))
		buf[m - d] = '\0';
	return strcmp(path, buf) ? path : SELF;
}

ssize_t readlink(const char *path, char *buf, size_t size)
{
	ssize_t n;

	LOAD();
	n = next_readlink(path, buf, size);
	return n > 0 && self_exe(path) ? public_path(buf, n) : n;
}

ssize_t readlinkat(int dirfd, const char *path, char *buf, size_t size)
{
	ssize_t n;

	LOAD();
	n = next_readlinkat(dirfd, path, buf, size);
	return n > 0 && self_exe(path) ? public_path(buf, n) : n;
}

/* (the same, as programs built with _FORTIFY_SOURCE call them) */
ssize_t __readlink_chk(const char *path, char *buf, size_t size, size_t buflen)
{
	ssize_t n;

	LOAD();
	n = next_readlink_chk(path, buf, size, buflen);
	return n > 0 && self_exe(path) ? public_path(buf, n) : n;
}

ssize_t __readlinkat_chk(int dirfd, const char *path, char *buf, size_t size, size_t buflen)
{
	ssize_t n;

	LOAD();
	n = next_readlinkat_chk(dirfd, path, buf, size, buflen);
	return n > 0 && self_exe(path) ? public_path(buf, n) : n;
}

int execv(const char *path, char *const argv[])
{
	LOAD();
	return next_execv(exe_path(path), argv);
}

int execvp(const char *file, char *const argv[])
{
	LOAD();
	return next_execvp(exe_path(file), argv);
}

int execve(const char *path, char *const argv[], char *const envp[])
{
	LOAD();
	return next_execve(exe_path(path), argv, envp);
}

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
		const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	LOAD();
	return next_spawn(pid, exe_path(path), fa, attr, argv, envp);
}

int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
		 const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	LOAD();
	return next_spawnp(pid, exe_path(file), fa, attr, argv, envp);
}
