/*
 * my-secure-key (1.19.0): the key only the system gets (a Secure Attention
 * Key, like Ctrl+Alt+Del on Windows).
 *
 *     my-secure-key              started at boot by /etc/init.d/S47securekey
 *     my-secure-key --dry-run    (the tests) reads steps on standard input
 *                                and prints KEY when it would react:
 *                                "DEVICE CODE VALUE" (an event of a key),
 *                                "WAIT MS", "SLEPT" (the computer slept)
 *
 * A program of the session can draw a copy of the permissions' password
 * screen (my-perms-prompt) and so get the password typed into it. The real
 * screen therefore takes no password before the user has pressed
 * Ctrl+Alt+Del on it, and pressed anywhere else the same keys bring up a
 * screen of the system's own that says no password was asked for. So on a
 * copy the keys always take the user away from it.
 *
 * Why no program of the session can stop, fake or remap the keys: this
 * program reads the keyboards themselves (/dev/input/event*, the kernel's
 * key codes), not through an X server. Keyboard maps (setxkbmap, xmodmap)
 * and keyboard grabs only exist in the X server; keys made with XTEST never
 * leave it; /dev/input is for root and the group "input" (nobody is in it),
 * so no other program can take a keyboard for itself (EVIOCGRAB), change
 * its key codes or write keys into it, and /dev/uinput (keyboards made by a
 * program) is root's. A faked press would gain nothing anyway: it can only
 * bring up the real screen.
 *
 * What counts:
 *   Ctrl+Alt+Del   either Ctrl, either Alt, Del also on the number pad
 *   Ctrl+Alt+End   the same, for a virtual machine whose host keeps
 *                  Ctrl+Alt+Del for itself (Remote Desktop uses it too)
 *   both mouse buttons held for 3 seconds, or the power button pressed
 *                  briefly: without a keyboard, or for who can't press three
 *                  keys at once (the on-screen keyboard's keys are XTEST's)
 *
 * It is no key logger. The kernel is asked to hand over only the keys
 * above (EVIOCSMASK): the others never reach this program, a keyboard
 * where that fails isn't read. It remembers which of Ctrl, Alt and the two
 * mouse buttons are down, nothing else, and writes nothing about keys.
 *
 * Two processes, so the one that reads the keyboards has hardly any rights:
 *   the reader   a user number of its own (READER_UID, no account), the
 *                group "input", no capabilities, /dev/input as its whole
 *                file system, no network, few system calls (seccomp). All
 *                it can say is one byte: "pressed".
 *   the main one root's: tells the password screen that is open (it is
 *                connected to SOCK, in a folder only root can enter), or
 *                starts "my-perms-prompt --key" when there is none.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/input.h>
#include <linux/seccomp.h>
#include <linux/vt.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RUN         "/run/my-secure-key"      /* root's (0700) */
#define SOCK        RUN "/sock"
#define PROMPT      "/usr/libexec/my-perms-prompt"
#define PROMPT_LOG  "/var/log/my-perms-prompt.log"
#define READER_UID  65531    /* no account (my-perms-prompt's keyboard: 65530) */
#define DEVS        64       /* input devices read at most */
#define CLIENTS     4
#define BUTTONS_MS  3000     /* both mouse buttons held for so long */
#define SCREEN_S    600      /* the longest the screen may stay (it ends
                                itself after 2 minutes without a key) */
#define PENDING_MS  5000     /* a password screen that is just starting */
#define EXIT_BUSY   9        /* my-perms-prompt --key: another one is open */

#define BITS(n)        (((n) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))
#define SET_BIT(b, a)  ((a)[(b) / (8 * sizeof(long))] |= 1UL << ((b) % (8 * sizeof(long))))
#define TEST_BIT(b, a) (((a)[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

/* --- What counts as the key ------------------------------------------------ */

enum { CTRL_L = 1, CTRL_R = 2, ALT_L = 4, ALT_R = 8, BTN_L = 16, BTN_R = 32 };

/* The only keys asked for; HELD: what is remembered of them */
static const struct { int code, held; } keys[] = {
	{ KEY_LEFTCTRL, CTRL_L }, { KEY_RIGHTCTRL, CTRL_R },
	{ KEY_LEFTALT, ALT_L }, { KEY_RIGHTALT, ALT_R },
	{ BTN_LEFT, BTN_L }, { BTN_RIGHT, BTN_R },
	{ KEY_DELETE, 0 }, { KEY_KPDOT, 0 }, { KEY_END, 0 }, { KEY_POWER, 0 },
};
#define NKEYS (sizeof keys / sizeof keys[0])

static struct dev {
	int fd;
	unsigned held;
	long long both;          /* since when both buttons are down (0: not) */
} devs[DEVS];
static int slept;                /* the computer slept since the last press */

/* A key of device D went down (VALUE 1) or up (0; 2: it repeats). 1: that
 * was the key. */
static int key_event(struct dev *d, int code, int value, long long now)
{
	unsigned held = 0;

	if (value != 0 && value != 1)
		return 0;
	for (size_t i = 0; i < NKEYS; i++)
		if (keys[i].code == code)
			d->held = value ? d->held | keys[i].held : d->held & ~keys[i].held;
	if ((d->held & (BTN_L | BTN_R)) != (BTN_L | BTN_R))
		d->both = 0;
	else if (!d->both)
		d->both = now;
	if (!value)
		return 0;
	for (int i = 0; i < DEVS; i++)       /* (Ctrl on one keyboard, Del on another) */
		held |= devs[i].held;
	if (code == KEY_DELETE || code == KEY_KPDOT || code == KEY_END)
		return (held & (CTRL_L | CTRL_R)) && (held & (ALT_L | ALT_R));
	if (code == KEY_POWER) {
		/* (the press that woke the computer up may arrive here) */
		int woke = slept;

		slept = 0;
		return !woke;
	}
	return 0;
}

/* Both buttons held long enough? Once until one is let go. */
static int buttons_held(long long now)
{
	int yes = 0;

	for (int i = 0; i < DEVS; i++)
		if (devs[i].both > 0 && now - devs[i].both >= BUTTONS_MS) {
			devs[i].both = -1;
			yes = 1;
		}
	return yes;
}

static int dry_run(void)
{
	char line[128];
	long long now = 1000;
	int d, code, value, ms;

	while (fgets(line, sizeof line, stdin)) {
		int yes = 0;

		if (sscanf(line, "WAIT %d", &ms) == 1)
			now += ms;
		else if (!strncmp(line, "SLEPT", 5))
			slept = 1;
		else if (sscanf(line, "%d %d %d", &d, &code, &value) == 3 && d >= 0 && d < DEVS)
			yes = key_event(&devs[d], code, value, now);
		if (yes | buttons_held(now))
			printf("KEY\n");
	}
	return 0;
}

/* --- The reader -------------------------------------------------------------- */

static long long clock_ms(clockid_t id)
{
	struct timespec t;

	clock_gettime(id, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* What of the keys that count is down now on a device (when it is opened,
 * and when events were lost) */
static void read_state(struct dev *d)
{
	unsigned long down[BITS(KEY_CNT)] = { 0 };

	d->held = 0;
	d->both = 0;
	if (ioctl(d->fd, EVIOCGKEY(sizeof down), down) >= 0)
		for (size_t i = 0; i < NKEYS; i++)
			if (TEST_BIT(keys[i].code, down))
				d->held |= keys[i].held;
	memset(down, 0, sizeof down);
	__asm__ volatile("" : : "r"(down) : "memory");       /* (really cleared) */
}

/* From now on the kernel hands over only the keys that count */
static int only_our_keys(int fd)
{
	unsigned long types[BITS(EV_CNT)] = { 0 }, codes[BITS(KEY_CNT)] = { 0 };
	struct input_mask m = { .type = EV_SYN, .codes_size = sizeof types,
	                        .codes_ptr = (unsigned long)types };

	SET_BIT(EV_KEY, types);
	for (size_t i = 0; i < NKEYS; i++)
		SET_BIT(keys[i].code, codes);
	if (ioctl(fd, EVIOCSMASK, &m) != 0)
		return 0;
	m.type = EV_KEY;
	m.codes_size = sizeof codes;
	m.codes_ptr = (unsigned long)codes;
	return ioctl(fd, EVIOCSMASK, &m) == 0;
}

/* Opens the devices eventN that have a key that counts and aren't open yet
 * (/dev/input is the root folder here) */
static void find_devices(void)
{
	DIR *dir = opendir("/");
	struct dirent *e;

	while (dir && (e = readdir(dir))) {
		unsigned long has[BITS(KEY_CNT)] = { 0 };
		int n, fd, wanted = 0;
		char end;

		if (sscanf(e->d_name, "event%d%c", &n, &end) != 1 || n < 0 || n >= DEVS || devs[n].fd >= 0)
			continue;
		fd = openat(dirfd(dir), e->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
		if (fd < 0)
			continue;                /* (not ready: udevd sets its group, we hear of it) */
		if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof has), has) >= 0)
			for (size_t i = 0; i < NKEYS; i++)
				wanted |= TEST_BIT(keys[i].code, has);
		if (!wanted || !only_our_keys(fd)) {
			close(fd);
			continue;
		}
		devs[n].fd = fd;
		read_state(&devs[n]);
	}
	if (dir)
		closedir(dir);
}

/* The system calls the reader needs; any other one fails (EPERM) */
static int few_syscalls(void)
{
	static const int allowed[] = {
		SYS_read, SYS_write, SYS_poll, SYS_ppoll, SYS_openat, SYS_close, SYS_ioctl,
		SYS_getdents64, SYS_fstat, SYS_newfstatat, SYS_fcntl, SYS_lseek, SYS_clock_gettime,
		SYS_brk, SYS_mmap, SYS_munmap, SYS_rt_sigreturn, SYS_restart_syscall,
		SYS_exit, SYS_exit_group,
	};
	enum { N = sizeof allowed / sizeof allowed[0] };
	struct sock_filter f[N + 6];
	struct sock_fprog prog = { N + 6, f };
	int n = 0;

	f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
	f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0);
	f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
	f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
	for (int i = 0; i < N; i++)
		f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (unsigned)allowed[i],
		                                      (unsigned char)(N - i), 0);
	f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
	f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
	return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) == 0;
}

/* Gives everything up that reading /dev/input doesn't need. Returns the
 * watch for devices that come (inotify), -1: it failed. */
static int drop_rights(gid_t input)
{
	static const struct { int res; rlim_t max; } lim[] = {
		{ RLIMIT_NPROC, 0 }, { RLIMIT_FSIZE, 0 }, { RLIMIT_CORE, 0 }, { RLIMIT_NOFILE, DEVS + 16 },
	};
	int watch;

	if (unshare(CLONE_NEWNET | CLONE_NEWIPC) != 0 || chdir("/dev/input") != 0 || chroot(".") != 0 ||
	    setgroups(1, &input) != 0 || setresgid(READER_UID, READER_UID, READER_UID) != 0 ||
	    setresuid(READER_UID, READER_UID, READER_UID) != 0 ||
	    prctl(PR_SET_PDEATHSIG, SIGKILL) != 0)       /* (a new user number clears it) */
		return -1;
	watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (watch < 0 || inotify_add_watch(watch, "/", IN_CREATE | IN_ATTRIB | IN_MOVED_TO) < 0)
		return -1;
	for (size_t i = 0; i < sizeof lim / sizeof lim[0]; i++) {
		struct rlimit r = { lim[i].max, lim[i].max };

		if (setrlimit(lim[i].res, &r) != 0)
			return -1;
	}
	if (prctl(PR_SET_DUMPABLE, 0) != 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || !few_syscalls())
		return -1;
	return watch;
}

/* Never returns; OUT gets a byte for each press */
static void reader(int out, gid_t input)
{
	long long asleep = clock_ms(CLOCK_BOOTTIME) - clock_ms(CLOCK_MONOTONIC);
	int watch = drop_rights(input);

	if (watch < 0) {
		fprintf(stderr, "my-secure-key: can't give up root's rights: %s\n", strerror(errno));
		_exit(1);
	}
	for (int i = 0; i < DEVS; i++)
		devs[i].fd = -1;
	find_devices();
	for (;;) {
		struct pollfd p[DEVS + 1];
		int wait = -1, pressed = 0;
		long long now, t;

		now = clock_ms(CLOCK_MONOTONIC);
		for (int i = 0; i < DEVS; i++) {
			p[i] = (struct pollfd){ devs[i].fd, POLLIN, 0 };
			if (devs[i].both > 0) {
				int left = (int)(devs[i].both + BUTTONS_MS - now);

				left = left < 1 ? 1 : left;
				wait = wait < 0 || left < wait ? left : wait;
			}
		}
		p[DEVS] = (struct pollfd){ watch, POLLIN, 0 };
		if (poll(p, DEVS + 1, wait) < 0 && errno != EINTR)
			_exit(1);
		now = clock_ms(CLOCK_MONOTONIC);
		t = clock_ms(CLOCK_BOOTTIME) - now;
		if (t - asleep > 1000)
			slept = 1;               /* (the boot time clock runs on in sleep) */
		asleep = t;
		for (int i = 0; i < DEVS; i++) {
			struct input_event ev;
			ssize_t r = 0;

			if (devs[i].fd < 0 || !p[i].revents)
				continue;
			while ((r = read(devs[i].fd, &ev, sizeof ev)) == sizeof ev)
				if (ev.type == EV_KEY)
					pressed |= key_event(&devs[i], ev.code, ev.value, now);
				else if (ev.type == EV_SYN && ev.code == SYN_DROPPED)
					read_state(&devs[i]);
			if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) {
				close(devs[i].fd);           /* pulled out */
				devs[i] = (struct dev){ .fd = -1 };
			}
		}
		pressed |= buttons_held(now);
		if (p[DEVS].revents) {
			char buf[4096] __attribute__((aligned(8)));

			while (read(watch, buf, sizeof buf) > 0)
				;
			find_devices();
		}
		if (pressed && write(out, "K", 1) != 1)
			_exit(1);
	}
}

/* --- The main one --------------------------------------------------------------- */

static int clients[CLIENTS];
static pid_t screen_pid;
static time_t screen_since;
static int screen_vt;                    /* the console shown before the screen */
static long long pending_until;          /* pressed, a password screen is starting */

static void tell_clients(void)
{
	for (int i = 0; i < CLIENTS; i++)
		if (clients[i] >= 0 && send(clients[i], "K\n", 2, MSG_NOSIGNAL | MSG_DONTWAIT) != 2) {
			close(clients[i]);
			clients[i] = -1;
		}
}

static int have_client(void)
{
	for (int i = 0; i < CLIENTS; i++)
		if (clients[i] >= 0)
			return 1;
	return 0;
}

/* The console shown now, 0 if unknown */
static int vt_active(int tty)
{
	struct vt_stat st;

	return ioctl(tty, VT_GETSTATE, &st) == 0 ? st.v_active : 0;
}

static void start_screen(void)
{
	int tty = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);

	screen_vt = tty >= 0 ? vt_active(tty) : 0;
	if (tty >= 0)
		close(tty);
	screen_since = time(NULL);
	screen_pid = fork();
	if (screen_pid == 0) {
		char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", NULL };
		int log = open(PROMPT_LOG, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);

		setsid();
		signal(SIGTERM, SIG_DFL);
		if (log >= 0)
			dup2(log, 2);
		execle(PROMPT, "my-perms-prompt", "--key", (char *)NULL, envp);
		_exit(127);
	}
}

/* The screen ended (ST: how); one that crashed may have left the consoles
 * locked and its own shown */
static void screen_ended(int st)
{
	screen_pid = 0;
	if (WIFEXITED(st) && WEXITSTATUS(st) == EXIT_BUSY) {
		if (have_client())
			tell_clients();
		else
			pending_until = clock_ms(CLOCK_MONOTONIC) + PENDING_MS;
	} else if (WIFSIGNALED(st)) {
		int tty = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);

		if (tty < 0)
			return;
		ioctl(tty, VT_UNLOCKSWITCH, 0);
		/* (its X server ends with it, but takes a moment, and lets the
		 * console go only then: asked again until it did) */
		for (int i = 0; i < 100 && screen_vt > 0 && vt_active(tty) != screen_vt; i++) {
			ioctl(tty, VT_ACTIVATE, screen_vt);
			usleep(100000);
		}
		close(tty);
	}
}

static int listen_sock(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = SOCK };
	struct stat st;
	int s;

	if ((mkdir(RUN, 0700) != 0 && errno != EEXIST) || lstat(RUN, &st) != 0 || !S_ISDIR(st.st_mode) ||
	    st.st_uid != 0 || (st.st_mode & 077))
		return -1;
	unlink(SOCK);
	s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (s >= 0 && (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, CLIENTS) != 0)) {
		close(s);
		return -1;
	}
	return s;
}

int main(int argc, char **argv)
{
	struct group *gr;
	FILE *f;
	pid_t pid, me = getpid();
	int p[2], s, st;

	if (argc == 2 && !strcmp(argv[1], "--dry-run"))
		return dry_run();
	if (argc != 1 || getuid() != 0) {
		fprintf(stderr, "my-secure-key: started at boot by /etc/init.d/S47securekey\n");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	gr = getgrnam("input");
	s = listen_sock();
	if (!gr || s < 0 || pipe2(p, O_CLOEXEC) != 0) {
		fprintf(stderr, "my-secure-key: can't start: %s\n", gr ? strerror(errno) : "no group input");
		return 1;
	}
	/* a program that eats all memory must not end the key */
	if ((f = fopen("/proc/self/oom_score_adj", "w"))) {
		fputs("-1000", f);
		fclose(f);
	}
	pid = fork();
	if (pid == 0) {
		prctl(PR_SET_PDEATHSIG, SIGKILL);
		if (getppid() != me)
			_exit(1);
		close(p[0]);
		close(s);
		reader(p[1], gr->gr_gid);
	}
	close(p[1]);
	if (pid < 0)
		return 1;
	for (int i = 0; i < CLIENTS; i++)
		clients[i] = -1;
	for (;;) {
		struct pollfd fds[CLIENTS + 2] = { { p[0], POLLIN, 0 }, { s, POLLIN, 0 } };
		char c[16];

		for (int i = 0; i < CLIENTS; i++)
			fds[i + 2] = (struct pollfd){ clients[i], POLLIN, 0 };
		if (poll(fds, CLIENTS + 2, screen_pid > 0 ? 200 : -1) < 0 && errno != EINTR)
			return 1;
		if (screen_pid > 0 && waitpid(screen_pid, &st, WNOHANG) == screen_pid)
			screen_ended(st);
		else if (screen_pid > 0 && time(NULL) - screen_since > SCREEN_S)
			kill(screen_pid, SIGKILL);
		for (int i = 0; i < CLIENTS; i++)        /* a password screen ended */
			if (clients[i] >= 0 && fds[i + 2].revents && read(clients[i], c, sizeof c) <= 0) {
				close(clients[i]);
				clients[i] = -1;
			}
		if (fds[1].revents) {
			int fd = accept4(s, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK), i;

			for (i = 0; fd >= 0 && i < CLIENTS && clients[i] >= 0; i++)
				;
			if (fd >= 0 && i < CLIENTS) {
				clients[i] = fd;
				/* pressed just before it connected (a screen that is
				 * running now waits for the lock this one has) */
				if (screen_pid > 0 || clock_ms(CLOCK_MONOTONIC) < pending_until)
					tell_clients();
				pending_until = 0;
			} else if (fd >= 0)
				close(fd);
		}
		if (fds[0].revents) {
			if (read(p[0], c, sizeof c) <= 0)
				return 1;                /* the reader is gone: my-keepalive starts both again */
			if (have_client())
				tell_clients();
			else if (screen_pid <= 0)
				start_screen();
		}
	}
}
