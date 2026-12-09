/*
 * my-power: lets a normal user reboot, power off or suspend the machine, and
 * safely remove USB sticks.
 *
 *     my-power reboot
 *     my-power poweroff
 *     my-power suspend          sleep until a key, the mouse or the lid wakes it
 *     my-power eject /media/X   write everything to the drive, then unmount it
 *     my-power brightness up|down   the screen's backlight, in steps of 10 %
 *     my-power hibernate [--check]  save the memory to the swap file, switch off
 *     my-power mount-share [--smb1] //SERVER/SHARE[/FOLDER] [USER]   a Windows share (or one folder of it) in /media
 *                               (password on standard input; my-share;
 *                               --smb1: a server that speaks only SMB 1)
 *     my-power switch-user      a second login screen on another console,
 *                               for another user (Start menu, Switch user)
 *     my-power libs PID         (1.16.0) the toolkit libraries one of your own
 *                               programs loaded, for the screen reader
 *
 * Only root may send signals to init (PID 1), suspend the machine or unmount
 * drives, so this program is installed "setuid root" (mode 4755): it always
 * runs with root rights, no matter who starts it. That's why it does exactly
 * these things and accepts nothing else. Our init (init/init.c) reboots on
 * SIGTERM and powers off on SIGUSR2.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int is_mounted(const char *dir);

/* longest folder path (bytes) mounted on its own; settings/my-share-path.h */
#define SHARE_PATH_MAX 150

/* Puts the machine to sleep: "mem" (suspend to RAM) if it can, else
 * "freeze" (the kernel's own lighter sleep). Returns after waking up. */
static int suspend(void)
{
	char states[128] = "";
	const char *how;
	FILE *f = fopen("/sys/power/state", "r");

	if (f) {
		if (!fgets(states, sizeof states, f))
			states[0] = '\0';
		fclose(f);
	}
	how = strstr(states, "mem") ? "mem" : strstr(states, "freeze") ? "freeze" : NULL;
	if (!how) {
		fprintf(stderr, "my-power: this computer can't sleep\n");
		return 1;
	}
	sync();                          /* in case it never wakes up again */
	f = fopen("/sys/power/state", "w");
	if (!f || fputs(how, f) < 0 || fclose(f) != 0) {
		perror("my-power: suspend");
		return 1;
	}
	return 0;
}

/* First line of a file in buf ("" if it can't be read) */
static void read_line(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (f) {
		if (!fgets(buf, len, f))
			buf[0] = '\0';
		fclose(f);
	}
	buf[strcspn(buf, "\n")] = '\0';
}

/*
 * Hibernate: the kernel writes the memory into the swap file (/swapfile,
 * made by my-install) and switches off; the next start continues from there.
 * It needs the kernel to know where the swap file is (/sys/power/resume,
 * set from the kernel line or by the initramfs) and the file to be on.
 * Returns after waking up again. check_only: only say whether it would work.
 */
static int hibernate(int check_only)
{
	char states[128], dev[32], swaps[4096] = "";
	FILE *f = fopen("/proc/swaps", "r");

	if (f) {
		size_t n = fread(swaps, 1, sizeof swaps - 1, f);

		swaps[n] = '\0';
		fclose(f);
	}
	read_line("/sys/power/state", states, sizeof states);
	read_line("/sys/power/resume", dev, sizeof dev);
	/* 0.9.7: started with Secure Boot, the kernel locks itself down, and
	 * that switches off hibernation (a memory image on the disk could be
	 * changed while the computer is off, and Linux can't check it) */
	{
		char lock[128];

		read_line("/sys/kernel/security/lockdown", lock, sizeof lock);
		if (!strstr(states, "disk") && (strstr(lock, "[integrity]") ||
		                                 strstr(lock, "[confidentiality]"))) {
			fprintf(stderr, "Hibernate is not possible while Secure Boot is on "
			        "(the kernel's lockdown forbids it). Suspend still works.\n");
			return 1;
		}
	}
	if (!strstr(states, "disk")) {
		fprintf(stderr, "This computer can't hibernate (the kernel doesn't offer it).\n");
		return 1;
	}
	if (!strstr(swaps, "/swapfile") || !dev[0] || strcmp(dev, "0:0") == 0) {
		fprintf(stderr, "Hibernating needs the swap file of an installed system "
		        "(my-install makes it).\n");
		return 1;
	}
	if (check_only) {
		printf("Hibernate is possible.\n");
		return 0;
	}
	sync();
	f = fopen("/sys/power/state", "w");
	if (!f || fputs("disk", f) < 0 || fclose(f) != 0) {
		perror("my-power: hibernate (not enough room in the swap file?)");
		return 1;
	}
	return 0;
}

/*
 * A Windows (SMB) share, mounted for the user who runs this: the files
 * belong to them, nobody else can open the folder. The password comes on
 * standard input (one line), never on the command line, and goes to
 * mount.cifs in its PASSWD variable. The share appears as
 * /media/SERVER-SHARE; "my-power eject" unmounts it again.
 *
 * 1.13.0: //SERVER/SHARE/sub/dir mounts only that folder (mount.cifs sets
 * the prefix path) at /media/SERVER-SHARE~sub~dir. It prints the mount
 * point; if the server refused the folder (a file, one that isn't there)
 * it tries the folder above, then the whole share, and a second line says
 * what is left of the path inside the mount.
 *
 *     my-power mount-share [--smb1] //SERVER/SHARE[/FOLDER] [USER]
 *
 * 1.16.0: --smb1 mounts with vers=1.0, for an old server that speaks nothing
 * newer (Network share asks list-shares first and says so in its window).
 * Without it mount.cifs speaks SMB 2.1 or newer, as before.
 */
static int safe_name(const char *s, const char *extra)
{
	if (!*s || strlen(s) > 64 || *s == '-' || *s == '.')
		return 0;
	for (; *s; s++)
		if (!(*s >= 'a' && *s <= 'z') && !(*s >= 'A' && *s <= 'Z') &&
		    !(*s >= '0' && *s <= '9') && !strchr(extra, *s))
			return 0;
	return 1;
}

/* 1.13.0: a folder name inside the share: valid UTF-8, no control
 * characters, none of , " ' \ : * ? < > | ~ (commas and quotes would go to
 * mount.cifs's options, ~ separates the names in the mount point's name),
 * not "." or "..". The same rule as settings/my-share-path.h. */
static int folder_name_ok(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	if (!*s || strcmp(s, ".") == 0 || strcmp(s, "..") == 0)
		return 0;
	while (*p) {
		int more = 0;

		if (*p < 0x20 || *p == 0x7f || strchr(",\"'\\:*?<>|~", *p))
			return 0;
		if (*p >= 0xc2 && *p <= 0xdf)
			more = 1;
		else if (*p >= 0xe0 && *p <= 0xef)
			more = 2;
		else if (*p >= 0xf0 && *p <= 0xf4)
			more = 3;
		else if (*p >= 0x80)
			return 0;
		p++;
		while (more--)
			if ((*p++ & 0xc0) != 0x80)
				return 0;
	}
	return 1;
}

/* \040 and the like in /proc/mounts, in place */
static void unescape_mount(char *s)
{
	char *o = s;

	for (; *s; s++)
		if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' &&
		    s[3] >= '0' && s[3] <= '7') {
			*o++ = (char)(((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0'));
			s += 3;
		} else
			*o++ = *s;
	*o = '\0';
}

/* What /proc/mounts says is mounted at dir: 0 nothing; 1 something, with
 * eff = its source as //server/share[/folder] (the folder from the source or
 * from the option prefixpath=), or "" if the source is no //... */
static int mount_effective(const char *dir, char *eff, size_t n)
{
	char line[4096], dev[PATH_MAX], mnt[PATH_MAX], type[64], opts[2048];
	FILE *f = fopen("/proc/mounts", "r");
	int found = 0;

	eff[0] = '\0';
	while (f && !found && fgets(line, sizeof line, f))
		if (sscanf(line, "%4095s %4095s %63s %2047s", dev, mnt, type, opts) == 4 &&
		    strcmp(mnt, dir) == 0) {
			char *share_end, *pp;

			found = 1;
			unescape_mount(dev);
			if (strncmp(dev, "//", 2) != 0)
				break;
			snprintf(eff, n, "%s", dev);
			/* //server/share without a folder: the option prefixpath= has it */
			share_end = strchr(dev + 2, '/');
			if (share_end && !strchr(share_end + 1, '/') && (pp = strstr(opts, "prefixpath="))) {
				char *end = strchr(pp, ',');

				if (end)
					*end = '\0';
				unescape_mount(pp + 11);
				for (char *c = pp + 11; *c; c++)
					if (*c == '\\')
						*c = '/';
				if (pp[11])
					snprintf(eff + strlen(eff), n - strlen(eff), "/%s", pp + 11);
			}
		}
	if (f)
		fclose(f);
	return found;
}

/* 1.15.0: the mount point of //server/share[/sub/dir]:
 * /media/server-share~sub~dir. A space, $ and % become %20, %24 and %25
 * (LEGACY: as before 1.15.0, a space and $ became _, nothing else did).
 * Returns 0 if it doesn't fit in a file name (250 bytes, leaving room for
 * -2). The same rule as share_mount_name in settings/my-share-path.h. */
#define MOUNT_NAME_MAX 250
static int mount_name(const char *unc, int legacy, char *out, size_t n)
{
	const char *slash = strchr(unc + 2, '/');
	size_t len = 7;

	if (!slash || n < 8)
		return 0;
	memcpy(out, "/media/", 7);
	for (const char *c = unc + 2; *c; c++) {
		char e[4] = { *c, 0, 0, 0 };
		size_t k = 1;

		if (*c == '/')
			e[0] = c == slash ? '-' : '~';
		else if (legacy && (*c == ' ' || *c == '$'))
			e[0] = '_';
		else if (!legacy && (*c == ' ' || *c == '$' || *c == '%')) {
			snprintf(e, sizeof e, "%%%02X", (unsigned char)*c);
			k = 3;
		}
		if (len - 7 + k > MOUNT_NAME_MAX || len + k >= n)
			return 0;
		memcpy(out + len, e, k);
		len += k;
	}
	out[len] = '\0';
	return 1;
}

/* One try: mounts UNC (//server/share or //server/share/sub/dir) at a folder
 * in /media, put in DIR: /media/SERVER-SHARE~sub~dir. Returns 0 (mounted, or
 * the same one mounted already), 1 if it failed, with *errnum the number in
 * mount.cifs's "mount error(N)" (0 if none) and its text in err. */
static int mount_one(const char *unc, const char *opts, const char *pass, uid_t uid, gid_t gid,
                     char *dir, size_t dirsize, int *errnum, char *err, size_t errsize)
{
	char base[PATH_MAX], legacy[PATH_MAX], eff[PATH_MAX];
	int fds[2], st, tries, n = 0;
	pid_t pid;

	*errnum = 0;
	err[0] = '\0';
	/* 1.15.0: different names never get the same mount name (a space, $
	 * and % are %20, %24, %25), so there is no -2 for "a b" and "a_b".
	 * The -2, -3, ... stays for anything else that sits at the name. */
	if (!mount_name(unc, 0, base, sizeof base)) {
		snprintf(err, errsize, "The share's or folder's name is too long.\n");
		*errnum = 22;                   /* so the folder above is tried */
		return 1;
	}
	/* mounted before 1.15.0 under the old name (space and $ as _)? use it */
	if (mount_name(unc, 1, legacy, sizeof legacy) && strcmp(legacy, base) != 0 &&
	    mount_effective(legacy, eff, sizeof eff) && eff[0] && strcasecmp(eff, unc) == 0) {
		snprintf(dir, dirsize, "%s", legacy);
		return 0;
	}
	for (tries = 1; tries <= 9; tries++) {
		if (tries == 1)
			snprintf(dir, dirsize, "%s", base);
		else
			snprintf(dir, dirsize, "%s-%d", base, tries);
		if (!mount_effective(dir, eff, sizeof eff))
			break;
		if (!eff[0] || strcasecmp(eff, unc) == 0)
			return 0;                       /* the same, mounted already */
	}
	if (tries > 9) {
		snprintf(err, errsize, "Too many mounts of folders with the same name.\n");
		return 1;
	}
	mkdir("/media", 0755);
	if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
		snprintf(err, errsize, "my-power: mount-share: %s\n", strerror(errno));
		return 1;
	}
	if (chown(dir, uid, gid) != 0)
		perror("my-power: mount-share");
	if (pipe(fds) != 0) {
		rmdir(dir);
		return 1;
	}
	pid = fork();
	if (pid == 0) {
		char *envp[] = { NULL, "PATH=/usr/sbin:/usr/bin:/sbin:/bin", NULL };
		char pw_env[300];

		close(fds[0]);
		dup2(fds[1], 2);                        /* mount.cifs's complaints come here */
		close(fds[1]);
		snprintf(pw_env, sizeof pw_env, "PASSWD=%s", pass);
		envp[0] = pw_env;
		if (setuid(0) != 0)
			_exit(1);
		execle("/usr/sbin/mount.cifs", "mount.cifs", unc, dir, "-o", opts,
		       (char *)NULL, envp);
		/* 1.16.0: cifs-utils installs it in /sbin (the image has no /usr/sbin/mount.cifs) */
		execle("/sbin/mount.cifs", "mount.cifs", unc, dir, "-o", opts,
		       (char *)NULL, envp);
		fprintf(stderr, "my-power: mount.cifs: %s\n", strerror(errno));
		_exit(127);
	}
	close(fds[1]);
	if (pid > 0) {
		ssize_t r;
		char drop[256];

		while (n < (int)errsize - 1 && (r = read(fds[0], err + n, errsize - 1 - n)) > 0)
			n += r;
		err[n] = '\0';
		while (read(fds[0], drop, sizeof drop) > 0)
			;                               /* (the rest is dropped) */
	}
	close(fds[0]);
	if (pid < 0 || waitpid(pid, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		const char *e = strstr(err, "mount error(");

		if (e)
			*errnum = atoi(e + 12);
		rmdir(dir);
		return 1;
	}
	return 0;
}

/* mount.cifs's options: the files belong to the user; "guest" when there is
 * no user name; 1.16.0: vers=1.0 for a server that speaks only SMB 1 */
static void mount_opts(char *opts, size_t n, uid_t uid, gid_t gid, const char *user, int smb1)
{
	snprintf(opts, n, "uid=%u,gid=%u,file_mode=0600,dir_mode=0700,"
	         "nosuid,nodev,noexec,%s%s%s", (unsigned)uid, (unsigned)gid,
	         user && *user ? "username=" : "guest", user && *user ? user : "",
	         smb1 ? ",vers=1.0" : "");
}

static int mount_share(const char *unc, const char *user, int smb1)
{
	char server[80], share[80], path[SHARE_PATH_MAX + 2] = "", opts[256], pass[256] = "";
	char *segs[SHARE_PATH_MAX], copy[SHARE_PATH_MAX + 2];
	char target[PATH_MAX], dir[PATH_MAX], err[1024] = "";
	const char *slash, *slash2;
	int nseg = 0, rc = 1, tries[3], ntries = 0;
	uid_t uid = getuid();
	gid_t gid = getgid();

	/* //server/share, or (1.13.0) //server/share/sub/dir: that folder alone
	 * is mounted. Server and share: letters, digits and . _ - $ only; the
	 * folders: folder_name_ok, none empty. */
	if (strncmp(unc, "//", 2) != 0 || !(slash = strchr(unc + 2, '/')) ||
	    slash - unc - 2 >= (int)sizeof server) {
		fprintf(stderr, "my-power: the share is written //SERVER/SHARE\n");
		return 2;
	}
	snprintf(server, sizeof server, "%.*s", (int)(slash - unc - 2), unc + 2);
	slash2 = strchr(slash + 1, '/');
	snprintf(share, sizeof share, "%.*s", slash2 ? (int)(slash2 - slash - 1) : (int)sizeof share,
	         slash + 1);
	if (slash2) {
		if (strlen(slash2 + 1) > SHARE_PATH_MAX) {
			fprintf(stderr, "my-power: the folder's path is too long\n");
			return 2;
		}
		snprintf(path, sizeof path, "%s", slash2 + 1);
	}
	if (!safe_name(server, ".-_") || !safe_name(share, ".-_$ ") ||
	    (user && !safe_name(user, ".-_@\\"))) {
		fprintf(stderr, "my-power: unusual characters in the share's or user's name\n");
		return 2;
	}
	snprintf(copy, sizeof copy, "%s", path);
	for (char *p = copy; slash2 && p; ) {
		char *next = strchr(p, '/');

		if (next)
			*next = '\0';
		if (!folder_name_ok(p) || nseg >= SHARE_PATH_MAX) {
			fprintf(stderr, "my-power: unusual characters in the folder's name\n");
			return 2;
		}
		segs[nseg++] = p;
		p = next ? next + 1 : NULL;
	}
	if (!fgets(pass, sizeof pass, stdin))
		pass[0] = '\0';
	pass[strcspn(pass, "\n")] = '\0';

	mount_opts(opts, sizeof opts, uid, gid, user, smb1);

	/* the folder; if the server refuses it (a link to a file, a folder that
	 * isn't there, a server that can't do prefix paths): the folder above,
	 * then the whole share; the caller opens what is left inside */
	tries[ntries++] = nseg;
	if (nseg >= 2)
		tries[ntries++] = nseg - 1;
	if (nseg >= 1)
		tries[ntries++] = 0;
	for (int t = 0; t < ntries && rc; t++) {
		int k = tries[t], errnum = 0;

		snprintf(target, sizeof target, "//%s/%s", server, share);
		for (int i = 0; i < k; i++)
			snprintf(target + strlen(target), sizeof target - strlen(target), "/%s", segs[i]);
		rc = mount_one(target, opts, pass, uid, gid, dir, sizeof dir, &errnum, err, sizeof err);
		if (rc == 0) {
			printf("%s\n", dir);
			if (k < nseg) {                 /* what is left of the folder, inside the mount */
				for (int i = k; i < nseg; i++)
					printf("%s%s", i > k ? "/" : "", segs[i]);
				printf("\n");
			}
		} else if (errnum != 2 && errnum != 20 && errnum != 22 && errnum != 5 && errnum != 121) {
			/* ENOENT, ENOTDIR, EINVAL, EIO and EREMOTEIO: try the folder above;
			 * anything else (wrong password, server away) won't change */
			break;
		}
	}
	memset(pass, 0, sizeof pass);
	if (rc != 0) {
		if (err[0])
			fputs(err, stderr);
		fprintf(stderr, "The share could not be opened (wrong name or password, "
		        "or the server can't be reached).\n");
		return 1;
	}
	return 0;
}

/*
 * Fast user switching: the first desktop runs on display :0, console 7.
 * "Switch user" shows a second login screen on display :1 (console 8), up
 * to :3 (console 10); the first session stays as it is, locked. my-login
 * writes /run/my-login/N while display :N shows its login screen
 * ("waiting") or a session (the user's name). A display that waits is
 * reused; otherwise /usr/lib/my-distro/second-login starts a new X server
 * with my-login on the next free console. Ctrl+Alt+F7 goes back to the
 * first desktop, F8 to the second, ...
 */
static int show_console(int vt)
{
	char cmd[16];
	pid_t pid = fork();
	int st;

	snprintf(cmd, sizeof cmd, "%d", vt);
	if (pid == 0) {
		char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", NULL };

		if (setuid(0) != 0)
			_exit(1);
		execle("/usr/bin/chvt", "chvt", cmd, (char *)NULL, envp);
		_exit(127);
	}
	return pid > 0 && waitpid(pid, &st, 0) > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 1;
}

static int switch_user(void)
{
	char path[64], state[64], lock[64];

	for (int n = 1; n <= 3; n++) {
		snprintf(path, sizeof path, "/run/my-login/%d", n);
		read_line(path, state, sizeof state);
		if (strcmp(state, "waiting") == 0)
			return show_console(7 + n);          /* a login screen is there */
	}
	for (int n = 1; n <= 3; n++) {
		snprintf(lock, sizeof lock, "/tmp/.X%d-lock", n);
		snprintf(path, sizeof path, "/run/my-login/%d", n);
		if (access(lock, F_OK) == 0 || access(path, F_OK) == 0)
			continue;                             /* in use */
		pid_t pid = fork();

		if (pid == 0) {
			char d[8], vt[8];
			char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "LANG=C.UTF-8", NULL };
			int fd = open("/dev/null", O_RDWR);

			snprintf(d, sizeof d, ":%d", n);
			snprintf(vt, sizeof vt, "vt%d", 7 + n);
			if (setgid(0) != 0 || setuid(0) != 0)
				_exit(1);
			setsid();                             /* not part of the user's session */
			if (fd >= 0) {
				dup2(fd, 0);
				dup2(fd, 1);
				dup2(fd, 2);
			}
			execle("/usr/lib/my-distro/second-login", "second-login", d, vt,
			       (char *)NULL, envp);
			_exit(127);
		}
		return pid > 0 ? 0 : 1;
	}
	fprintf(stderr, "my-power: there are already 4 desktops\n");
	return 1;
}

/* Is dir a mount point in /proc/mounts? (spaces there are written \040) */
static int is_mounted(const char *dir)
{
	char line[PATH_MAX * 2 + 64], dev[PATH_MAX], mnt[PATH_MAX];
	FILE *f = fopen("/proc/mounts", "r");
	int found = 0;

	while (f && !found && fgets(line, sizeof line, f))
		if (sscanf(line, "%4095s %4095s", dev, mnt) == 2 && strcmp(mnt, dir) == 0)
			found = 1;
	if (f)
		fclose(f);
	return found;
}

/* Unmounts a drive in /media: only a folder directly in /media, nothing else
 * (not the system disk). sync first, so nothing is lost when it's pulled out. */
static int eject(const char *path)
{
	char dir[PATH_MAX];

	if (!realpath(path, dir) || strncmp(dir, "/media/", 7) != 0 ||
	    dir[7] == '\0' || strchr(dir + 7, '/')) {
		fprintf(stderr, "my-power: only drives in /media can be ejected\n");
		return 1;
	}
	if (!is_mounted(dir)) {
		fprintf(stderr, "my-power: %s is not a drive\n", dir);
		return 1;
	}
	sync();
	if (umount(dir) != 0) {
		if (errno == EBUSY)
			fprintf(stderr, "A program still uses a file on it: close it and try again.\n");
		else
			perror("my-power: eject");
		return 1;
	}
	rmdir(dir);
	return 0;
}

static long read_number(const char *dir, const char *file)
{
	char path[PATH_MAX];
	long v = -1;
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, file);
	if ((f = fopen(path, "r"))) {
		if (fscanf(f, "%ld", &v) != 1)
			v = -1;
		fclose(f);
	}
	return v;
}

/*
 * The screen's backlight: /sys/class/backlight has one folder per way to set
 * it. A laptop can have two (e.g. acpi_video0 from the firmware and
 * intel_backlight from the graphics driver); the kernel's own advice is to
 * prefer "firmware", then "platform", then "raw". Prints the new value in %.
 */
static int brightness(const char *how)
{
	static const char *types[] = { "firmware", "platform", "raw" };
	char best[PATH_MAX] = "", path[PATH_MAX], type[32];
	int best_rank = 99;
	long max, now, step;
	DIR *d = opendir("/sys/class/backlight");
	struct dirent *e;
	FILE *f;

	if (strcmp(how, "up") != 0 && strcmp(how, "down") != 0) {
		fprintf(stderr, "usage: my-power brightness up|down\n");
		return 2;
	}
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof path, "/sys/class/backlight/%s/type", e->d_name);
		type[0] = '\0';
		if ((f = fopen(path, "r"))) {
			if (!fgets(type, sizeof type, f))
				type[0] = '\0';
			fclose(f);
		}
		type[strcspn(type, "\n")] = '\0';
		for (int r = 0; r < 3; r++)
			if (strcmp(type, types[r]) == 0 && r < best_rank) {
				best_rank = r;
				snprintf(best, sizeof best, "/sys/class/backlight/%s", e->d_name);
			}
	}
	if (d)
		closedir(d);
	if (!best[0]) {
		fprintf(stderr, "my-power: this screen's brightness can't be changed\n");
		return 1;
	}
	max = read_number(best, "max_brightness");
	now = read_number(best, "brightness");
	if (max <= 0 || now < 0)
		return 1;
	step = max / 10 > 0 ? max / 10 : 1;
	now += strcmp(how, "up") == 0 ? step : -step;
	now = now > max ? max : now < step / 2 + 1 ? step / 2 + 1 : now;   /* never black */
	snprintf(path, sizeof path, "%s/brightness", best);
	if (!(f = fopen(path, "w")) || fprintf(f, "%ld\n", now) < 0 || fclose(f) != 0) {
		perror("my-power: brightness");
		return 1;
	}
	printf("%ld\n", now * 100 / max);
	return 0;
}

/*
 * (1.16.0) my-power libs PID: which toolkit libraries the caller's own
 * process PID has loaded, for the screen reader (panel/my-reader.c,
 * talks_at_spi). A program my-guard guards can't be read by its user, nor
 * its /proc/PID/maps or /proc/PID/fd (the kernel makes it "not dumpable"),
 * so until now the reader went by my-guard's list of what a program names
 * on disk; the libraries a running program really loaded (also those it
 * opened by a name it put together itself) are the better answer.
 * Only for a process whose user and group ids (real, effective, saved, file
 * system) are all the caller's real ones: no setuid or setgid program, no
 * other user's. Read through one open /proc/PID, so a PID used again in
 * between gives nothing. It prints only names from a fixed list, one per
 * line with a "/" in front ("/libgtk-3.so.0"; never folders or addresses),
 * and "pty" if the process holds a terminal's master side (/dev/ptmx: a
 * terminal runs in it). Exit 0, 1 (not the caller's process, gone), 2. */
static const char *const toolkit_libs[] = {
	"libgtk-", "libgdk-", "libatk-bridge", "libatspi.so", "libatk-wrapper.so",
	"libQt5Gui.so", "libQt6Gui.so", "libvte", "libqtermwidget", "libelementary.so",
	"libSDL", "libtk8", "libfltk", "libXm.so", "libXaw", "libawt_xawt.so", "libX11.so",
};

/* All four ids on the status line FIELD ("Uid:") equal ID? */
static int ids_all(const char *status, const char *field, unsigned int id)
{
	const char *p = strstr(status, field);
	unsigned int v[4];

	if (!p || (p != status && p[-1] != '\n'))
		return 0;
	if (sscanf(p + strlen(field), "%u %u %u %u", &v[0], &v[1], &v[2], &v[3]) != 4)
		return 0;
	return v[0] == id && v[1] == id && v[2] == id && v[3] == id;
}

static int libs(const char *arg)
{
	char status[4096], line[PATH_MAX + 256], seen[2048] = "|", key[80];
	int dir, fd, pty = 0;
	ssize_t n;
	FILE *f;
	DIR *fds;
	struct dirent *de;
	long pid;
	char *end;

	pid = strtol(arg, &end, 10);
	if (!*arg || *end || pid <= 0 || pid > 4194304) {
		fprintf(stderr, "my-power: libs needs a process number\n");
		return 2;
	}
	snprintf(line, sizeof line, "/proc/%ld", pid);
	if ((dir = open(line, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0)
		return 1;
	if ((fd = openat(dir, "status", O_RDONLY | O_CLOEXEC)) < 0) {
		close(dir);
		return 1;
	}
	n = read(fd, status, sizeof status - 1);
	close(fd);
	status[n > 0 ? n : 0] = '\0';
	if (!ids_all(status, "Uid:", (unsigned int)getuid()) || !ids_all(status, "Gid:", (unsigned int)getgid())) {
		close(dir);
		return 1;
	}
	if ((fd = openat(dir, "maps", O_RDONLY | O_CLOEXEC)) < 0 || !(f = fdopen(fd, "r"))) {
		if (fd >= 0)
			close(fd);
		close(dir);
		return 1;
	}
	while (fgets(line, sizeof line, f)) {
		char *path = strchr(line, '/'), *base;
		size_t i, len;

		if (!path)
			continue;
		path[strcspn(path, "\n")] = '\0';
		base = strrchr(path, '/') + 1;
		len = strlen(base);
		if (!len || len > 64 || strspn(base, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-") != len)
			continue;
		for (i = 0; i < sizeof toolkit_libs / sizeof *toolkit_libs; i++)
			if (!strncmp(base, toolkit_libs[i], strlen(toolkit_libs[i])))
				break;
		if (i == sizeof toolkit_libs / sizeof *toolkit_libs)
			continue;
		/* (once each) */
		snprintf(key, sizeof key, "|%s|", base);
		if (strstr(seen, key) || strlen(seen) + len + 2 >= sizeof seen)
			continue;
		strcat(seen, base);
		strcat(seen, "|");
		printf("/%s\n", base);
	}
	fclose(f);
	if ((fd = openat(dir, "fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0 && (fds = fdopendir(fd))) {
		while (!pty && (de = readdir(fds))) {
			char target[64];

			if (de->d_name[0] == '.')
				continue;
			if ((n = readlinkat(fd, de->d_name, target, sizeof target - 1)) <= 0)
				continue;
			target[n] = '\0';
			pty = !strcmp(target, "/dev/ptmx") || !strcmp(target, "/dev/pts/ptmx");
		}
		closedir(fds);
	} else if (fd >= 0) {
		close(fd);
	}
	close(dir);
	if (pty)
		printf("pty\n");
	return 0;
}

int main(int argc, char **argv)
{
	int sig;

	if (argc == 2 && strcmp(argv[1], "reboot") == 0)
		sig = SIGTERM;
	else if (argc == 2 && strcmp(argv[1], "poweroff") == 0)
		sig = SIGUSR2;
	else if (argc == 2 && strcmp(argv[1], "suspend") == 0)
		return suspend();
	else if (argc == 3 && strcmp(argv[1], "eject") == 0)
		return eject(argv[2]);
	else if (argc == 3 && strcmp(argv[1], "brightness") == 0)
		return brightness(argv[2]);
	else if (argc >= 2 && argc <= 3 && strcmp(argv[1], "hibernate") == 0)
		return hibernate(argc == 3 && strcmp(argv[2], "--check") == 0);
	else if (argc >= 3 && strcmp(argv[1], "mount-share") == 0 &&
	         (argc - !strcmp(argv[2], "--smb1") == 3 || argc - !strcmp(argv[2], "--smb1") == 4)) {
		int smb1 = !strcmp(argv[2], "--smb1");

		return mount_share(argv[2 + smb1], argc - smb1 == 4 ? argv[3 + smb1] : NULL, smb1);
	}
	else if (argc == 2 && strcmp(argv[1], "switch-user") == 0)
		return switch_user();
	else if (argc == 3 && strcmp(argv[1], "libs") == 0)
		return libs(argv[2]);
	else {
		fprintf(stderr, "usage: my-power reboot|poweroff|suspend|hibernate [--check]|"
		        "eject /media/NAME|brightness up|down|mount-share [--smb1] //SERVER/SHARE[/FOLDER] [USER]|"
		        "switch-user|libs PID\n");
		return 2;
	}
	if (kill(1, sig) != 0) {
		perror("my-power");
		return 1;
	}
	return 0;
}
