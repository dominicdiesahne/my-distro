# my-distro

A small Linux distribution built from source, with its own init system,
desktop pieces and two features most desktops don't have: **system-wide undo**
for every file change and **AI semantic file search** that finds files by
meaning. It boots as a live ISO in a VM and can install itself onto a disk.

Most of the parts that make it *this* distro are written in plain C and kept
short and commented, so you can read how an OS fits together: `init` (PID 1),
the taskbar, the login screen, the file history daemon and the search indexer.

![Desktop with taskbar, Start menu and app icons](docs/screenshots/desktop.png)

| Login screen | Semantic search |
|---|---|
| ![Login screen](docs/screenshots/login.png) | ![Search files](docs/screenshots/search.png) |
| **File history (undo)** | **Web browser** |
| ![File history](docs/screenshots/history.png) | ![Chromium](docs/screenshots/browser.png) |
| **Settings** | **Clock and calendar** |
| ![Settings app](docs/screenshots/settings.png) | ![Clock app](docs/screenshots/clock.png) |
| **Another theme, taskbar on top, analog clock** | **Calendar (click the clock)** |
| ![Violet theme](docs/screenshots/themes.png) | ![Calendar](docs/screenshots/calendar.png) |
| **First-boot setup** | **Users and system** |
| ![Setup](docs/screenshots/setup.png) | ![Users and system](docs/screenshots/users.png) |

![LazyVim IDE with file explorer and syntax highlighting](docs/screenshots/ide.png)

## Features

- **Own init in C** (`init/init.c`) as PID 1: mounts filesystems, runs the boot
  scripts, starts a login on the console, reaps zombies, reboots/powers off.
- **First-boot setup** (`settings/my-setup.c`): before the first login it
  asks for the keyboard layout, your name, user name and password, the
  computer's name and a color theme, and creates your account.
- **Users and system** (same program, Start menu or Settings): add and
  remove users, change passwords, the computer name and the keyboard layout.
  It asks for the root password; `login/my-admin.c` checks it.
- **System updates** (`my-update`): every new release on GitHub shows up as
  an *Update to …* button in the taskbar of installed systems. One click (and
  the root password) downloads it, checks its signature and installs it;
  your files, users and settings stay. See [System updates](#system-updates).
- **Software app and package manager** (`settings/my-software.c`, `my-pkg`):
  install and remove about 35 more programs without a new image: a PDF
  viewer, an image viewer, a second web browser, Vim, tmux, Ruby,
  PHP, Perl, Node.js, a C compiler, Docker, a virus scanner, Samba, games
  and more, by category or search, with what each needs.
  They appear in the Start menu, stay after system updates (in the version
  for the new system) and go with a factory reset. See [Software](#software).
- **Graphical login** (`login/my-login.c`): checks passwords against
  `/etc/shadow`, drops root rights and starts your desktop as you.
  (1.18.0) Each X server has a random cookie of its own (`-auth`), and each
  session a new X server: other accounts on the computer can't open your
  display (read the screen, read or type keys), not even after they were
  logged in on it themselves.
- **Taskbar** (`panel/my-panel.c`): Start menu with icons, a button per window
  with the app's icon, and a clock (digital or a small analog face) that opens
  a calendar when you click it.
- **Settings app** (`settings/my-settings.c`): six color themes or your own
  accent color, wallpaper, clock style and format, taskbar position and size.
  Changes apply at once to the taskbar, window borders, wallpaper, terminal
  and the login screen.
- **Clock app** (`settings/my-clock.c`): a big analog or digital clock.
- **IDE:** Neovim with [LazyVim](https://www.lazyvim.org/) (*Code editor* in
  the Start menu, or `my-ide [file]`). Plugins and syntax parsers for 32
  languages come preinstalled, so it works without internet. git, ripgrep
  and fd included.
- **System-wide undo** (`history/`): every file that any program changes is
  saved as a version (kernel *fanotify*). Undo from a window or with `my-undo`.
- **Semantic file search** (`search/`): an embedding model (all-MiniLM-L6-v2 via
  llama.cpp) indexes your files by meaning. *"customer agreement for training
  subscription"* finds a note about a client signing up for a gym membership,
  without a single shared word.
- **Desktop:** Xorg, Openbox, PCManFM file manager with desktop icons,
  Chromium web browser (1.6.0; Debian 13's build, see below), xterm, nano,
  htop, calculator, generated wallpapers.
  Right-click in a Files window, *Create New…* makes text, Markdown, shell, Python, C, HTML,
  CSS, JavaScript, JSON, CSV, Lua, Makefile and config files from templates
  (`~/Templates`).
- **Python 3** with pip, so `.py` scripts run (`python3 file.py`).
- **Live ISO** for BIOS and UEFI, from a CD or a USB stick; tested in
  VirtualBox and QEMU. Drivers for real PCs: Intel and AMD graphics,
  Realtek and Intel network cards, Wi-Fi, laptop touchpads.
- **Wi-Fi** (`settings/my-wifi.c`): bars in the taskbar show the signal; a
  click lists the networks around, asks for the password and connects
  (wpa_supplicant underneath; started by a udev rule when an adapter appears).
  Networks with a user name and password (eduroam, WPA2/WPA3 Enterprise:
  PEAP or TTLS, with the server's certificate checked against its domain),
  networks that log in with certificates (EAP-TLS: identity, CA certificate,
  client certificate, private key and its password) and hidden networks
  (*Other network…*) work too. The certificate files you choose are copied
  by `login/my-wificert.c` (setuid root, for `netdev`) to
  `/etc/my-distro/wifi-certs`, where only root can read them, and the
  network block gets `eap=TLS`, `ca_cert`, `client_cert`, `private_key` and
  `private_key_passwd` pointing there.
- **VPN** (`settings/my-vpn.c`, Start menu *VPN*): import a WireGuard config
  file (`.conf`) or an OpenVPN file (`.ovpn`) from your VPN service or
  router, then connect and disconnect; the window shows the status and the
  traffic. An OpenVPN file that asks for a user name (`auth-user-pass`) makes
  the window ask for it and the password (kept root-only; `auth-user-pass
  FILE` fills them in from that file). Certificates and keys can be inside
  the `.ovpn` file (`<ca>`, `<cert>`, `<key>`, `<tls-crypt>`...) or files
  next to it (`ca ca.crt`, `tls-auth ta.key 1`...): the window reads those as
  the user and puts them in as blocks, so the root part never opens a file
  for you. A private key with a password asks for it once (kept root-only as
  `NAME.pass`, given to openvpn with `--askpass`), so reconnecting after a
  network change needs nothing. A certificate file `.p12` (`pkcs12
  client.p12`, or put inside the config as a `<pkcs12>` block) asks for its
  password once; `openssl pkcs12` takes the
  certificate, the key and the CA out of it and they go in as blocks.
  Tunnels (`dev tun`) and bridges (`dev tap`) both work; a bridge whose
  server hands out no address gets one by DHCP over the VPN.
  `login/my-vpnctl.c` does the root part (for members of
  `netdev`, like Wi-Fi) and never runs commands from the file (`PostUp` & co,
  OpenVPN's `up`, `down`, `plugin`, `script-security`... are left out). The
  DNS servers of the VPN (WireGuard `DNS`, OpenVPN's pushed
  `dhcp-option DNS`) are used while it is connected. When the network
  changes (another Wi-Fi, a cable) a connected VPN connects again by itself
  (the DHCP client's hook runs `vpn reconnect` on a new lease).
- **Installer** (`my-install`): copies the live system onto a hard disk with
  GRUB for BIOS and UEFI, so your files and settings survive a reboot. On a
  disk with Windows or another Linux it can install **next to it** (1.4.0):
  into the free space of a GPT disk, with its start files in
  `EFI/my-distro` on the shared EFI partition, an entry in the firmware's
  boot list (`efibootmgr`) and the other systems in its boot menu. 1.5.0:
  on BIOS PCs too (MBR or GPT disks; GRUB in the disk's first sector starts
  Windows from its partition and another Linux through its own menu), and
  when there isn't enough free space it **makes an NTFS or ext4 partition
  smaller** for it (`ntfsresize`, `resize2fs`; only its end moves). 1.8.0:
  also on an MBR disk with four primary partitions (the last one becomes a
  logical partition; nothing moves; 1.9.0: the other Linux's device names
  for it get the new number too; 1.14.0: also in its `resume` settings;
  1.15.0: and its initramfs is made again, in a chroot of that system;
  1.16.0: also when that system is encrypted or in LVM (it asks for its
  passphrase) or keeps its initramfs on the EFI partition). (1.16.0) A
  btrfs over several disks can be made smaller too.
- **Sound** (PipeWire with WirePlumber): a speaker in the taskbar shows the
  volume. Scroll on it for louder/quieter, click to mute, right-click for
  the **Sound** window (`settings/my-sound.c`): which output plays
  (speakers, headphones, HDMI, Bluetooth), the microphone, and every program
  that plays with its own volume and output. The volume keys work too
  (`my-volume up|down|mute`). ALSA and PulseAudio programs play through
  PipeWire. Drivers for the sound chips of most PCs (Intel HD Audio with
  Realtek, Conexant, Cirrus, IDT, VIA codecs, HDMI) and USB headsets.
- **Notifications** (`settings/my-notifyd.c`): small boxes in the corner
  next to the taskbar, in the colors of your theme. Any program can send one
  over the standard freedesktop D-Bus interface; from a script:
  `my-notify "Title" "Text"` (also called `notify-send`).
- **USB sticks and SD cards** open by themselves in `/media/NAME`, with a
  notification: FAT, exFAT, NTFS (Windows), ext4, CDs/DVDs. To remove one
  safely: right-click its folder, *Eject* (or Start menu, *Eject USB stick*,
  or `my-eject`). Internal disks are never opened by themselves.
- **Screenshots** (`panel/my-screenshot.c`): Print = whole screen,
  Alt+Print = the window in front, Shift+Print = drag an area; or Start
  menu, *Screenshot*. They go to `~/Pictures`.
- **Firewall** (nftables): nobody can connect to this computer from outside;
  everything you start (web, updates) works as before. Rules in
  `/etc/nftables.conf`, your own in `/etc/nftables.d/`.
- **Time from the internet**: the clock sets itself (BusyBox `ntpd`,
  `pool.ntp.org`) and keeps the hardware clock right too.
- **sudo**: administrators run commands as root with their own password.
  The account from the setup is one (when it shares its password with root);
  *Users and system* makes others administrators.
- **Laptops**: the battery's charge in the taskbar (a warning below 10 %),
  *Suspend* in the Start menu. Closing the lid locks the screen and puts the
  laptop to sleep (`login/my-lidd.c`, settings in `/etc/my-distro/power.conf`);
  the brightness keys work.
- **Screen lock** (`login/my-lock.c`): Super+L, Start menu *Lock screen*,
  before sleeping, and after 10 minutes without use (Settings, *Screen
  lock*). Notifications wait until you unlock. (1.15.0) Passwords with
  ä ö ü ß € work on it and on the login screen (see
  [Passwords with any character](#keyboard-shortcuts)).
- **Display settings** (Settings, *Display*): resolution, a second screen
  (extend to any side, mirror, only one), size of text and icons. A
  countdown brings the old settings back if the screen goes black.
- **Media player**: mpv plays videos and music (double-click a file, or Start
  menu *Media player*), with on-screen controls.
- **Time zone** in the setup and in *Users and system*.
- **More memory**: compressed swap in RAM (zram, zstd), so a 2 GB computer
  doesn't run out when the search model and a browser are open.
- **Parts restart themselves** (`my-keepalive`): if the taskbar,
  notifications, file history, lid switch or the login screen crash, they
  start again.
- **Start menu on the Windows key**: press and release Super on its own
  (`panel/my-panel.c` listens with XInput 2, so Super+L and the other
  shortcuts still work). On small screens the menu has two columns.
  Type while it is open to search it: Super, `term`, Enter starts the
  terminal. It matches names and commands (`htop` finds *System monitor*);
  Esc clears the search.
- **Clipboard that stays** (`panel/my-clipd.c`): copied text can still be
  pasted after the program you copied it from is closed.
- **Screen recording** (`my-record`): Start menu *Record screen* or
  Super+Shift+R starts it, the same again stops it. The video (MPEG-4) goes to
  `~/Videos`, with the sound the PC plays (AAC; "what you hear") when the
  sound server runs. *Record screen with microphone* mixes your microphone
  in (talking over a game or a demo). `my-record --sound pc|mic|both|none`
  picks it on the command line; `sound=...` in `~/.config/my-distro/record`
  changes what *Record screen* and Super+Shift+R take.
- **Camera** (`my-camera`): USB webcams and laptop cameras (UVC) in an mpv
  window; S takes a photo into `~/Pictures`.
- **System logs** (`settings/my-logs.c`): system messages, kernel messages
  and the services' logs in one window, with a search that keeps only the
  matching lines ((1.15.0) only the lines that change are put in or taken
  out, as the search or a growing log changes them).
- **Recovery mode and factory reset**: the installed system's boot menu has
  *recovery mode* (text console only, no desktop) to undo an update or
  reset. The factory reset (*Users and system* → *Factory reset*, or
  `my-reset`) deletes all users, files and settings and keeps the system;
  the setup starts again.
- **Bluetooth** (`settings/my-bluetooth.c`): a Bluetooth sign in the
  taskbar (accent color while something is connected) opens the window:
  switch it on and off, search, pair (it shows or asks for the PIN when the
  device wants one), connect, disconnect, forget. Keyboards, mice,
  headphones and speakers. BlueZ underneath; drivers and firmware for
  Intel, Realtek, MediaTek, Qualcomm and Broadcom chips and USB dongles.
  Headphones get the sound through PipeWire: when they connect they become
  the default output, and programs that are playing move there.
- **Printing** (`settings/my-printers.c`, Start menu *Printers*): CUPS with
  driverless printing (IPP Everywhere / AirPrint: nearly every network
  printer since ~2015 needs no driver), Gutenprint and HPLIP for older
  USB printers. *Add printer…* finds them in the network and on USB, or
  takes an address. Print from the browser, any GTK program or `lp FILE`.
  The printer **PDF** saves what you print as a PDF in `~/PDF`. CUPS only
  listens on this computer; *More settings* opens its web page
  (`http://localhost:631`).
- **Scanning**: *Scan…* in the Printers window (SANE, with sane-airscan for
  network scanners and all-in-one printers); pictures go to `~/Pictures`.
- **3D graphics**: Mesa with real drivers: Intel (iris since 2015, crocus
  for 2006-2014, i915 older; Vulkan: anv), AMD (radeonsi, r600; Vulkan:
  radv), VMware/VirtualBox (svga), QEMU (virgl), and llvmpipe (fast
  software 3D on the CPU) on any other computer. Xorg draws with the
  graphics chip (glamor). `glxinfo -B` shows the renderer, `glxgears` is a
  quick test.
- **Disks** (`settings/my-disks.c`, Start menu *Disks*): the disks and
  partitions; format a USB stick, SD card or partition as FAT32, exFAT,
  ext4 or NTFS, and check and repair a filesystem. It asks for the root
  password. Partitions the running system uses can't be chosen; other
  partitions on that disk and every internal disk need their name typed
  in after a red warning.
- **Backup** (`settings/my-backup-gui.c`, `my-backup`): copies your home
  folder to a USB stick or disk, each time only what changed (rsync with
  hard links: every backup looks complete). Optionally also the system's
  settings (Wi-Fi, VPNs, printers, Bluetooth, users; root password).
  *Restore* puts a chosen backup back. A notification says when it's done.
- **Accessibility** (Settings, *Accessibility*): high-contrast themes (dark
  and light, also in the first-boot setup), size of text and icons, a
  bigger mouse pointer, a magnifier (Super+Z, `panel/my-zoom.c`), reading
  the selected text aloud (Super+R, eSpeak, `panel/my-speak.c`), a
  **screen reader** (Super+Alt+S, `panel/my-reader.c`, see
  [Screen reader](#screen-reader); (1.16.0) switched on, it also starts
  sandboxed scripts given as code or by a relative path again, and names
  once the programs it can't read with their toolkit) and an on-screen
  keyboard (Super+K, Start menu, and the *Keyboard* button on the login
  screen).
- **Scheduled tasks**: BusyBox `crond` runs under `my-keepalive`; every user
  edits their own timetable with `crontab -e` (nano). The timetables are in
  `/etc/cron/crontabs` and system updates keep them.
- **Fonts for more languages**: Chinese, Japanese and Korean (WenQuanYi Zen
  Hei) and colour emoji (Noto Color Emoji), next to DejaVu.
- **Power**: CPU speed follows the load (intel_pstate, amd-pstate or
  acpi-cpufreq with schedutil); `cpu = balanced | performance | powersave`
  in `/etc/my-distro/power.conf`. Installed systems get a swap file and can
  **hibernate** (Start menu, *Hibernate*: the memory goes to the disk, the
  computer switches off and continues where it was at the next start).
- **Full-disk encryption** (optional in the installer, LUKS2): the computer
  asks for the passphrase at every start, in the desktop's keyboard layout.
- **Crash reports**: when a program crashes, a notification says so; *System
  logs*, *Crashes* shows which program, the signal and a backtrace (gdb).
  Core dumps of normal programs are not kept, the log stays under ~512 KB. 1.9.0: guarded
  programs (see [Permissions](#permissions)) report their crashes
  too, under their own name, with a backtrace without the values of
  function arguments; set-user-ID programs report which program, signal
  and user, without a backtrace. Neither gives their user a core dump;
  since 1.14.0 administrators get one with a full report (see
  [Permissions](#permissions)). A
  program an update replaced while it ran still gets its backtrace (from
  the old file, which the kernel keeps for the running process); the
  report says "replaced".
- **Developer tools**: gdb, strace, ltrace, perf; KVM in the kernel, so
  virtual machines run at full speed if you add QEMU. In the Software app:
  a C compiler (Tiny C Compiler: `tcc hello.c -o hello`), Node.js and
  **Docker** (`sudo docker run hello-world`).
- **Sandbox** (`my-sandbox PROGRAM`, bubblewrap): the program sees the system
  read-only, its own home folder and your `~/Downloads` only. Start menu,
  *Web browser (sandbox)*. **App permissions** (Settings, *Permissions*):
  per program, whether it may use the camera and the microphone and how
  much of your home folder it sees; wherever it starts by its name (Start
  menu, run dialog, *Open with*, a terminal) it goes through `my-run`,
  which puts it into such a sandbox when it lacks one of them. Without the
  microphone it can still play sound, but not record. (1.10.0) Taking a
  permission away needs no password, giving one back asks for yours, so a
  program can't give itself back what you took from it. (1.11.0) Each wrong
  password in a row makes the next try wait longer (up to a minute), and
  the password dialog has the keyboard to itself while it is shown.
  (1.14.0) The password is asked on a screen of its own, on another
  console like a login screen, where the programs of your session can't
  see the keys; it says what is given back, speaks with the screen reader
  and has the on-screen keyboard. (1.19.0) It wants Ctrl+Alt+Del first,
  which only the system gets, so a copy made by a program can't pass for
  it (see [Permissions](#permissions)). Kernel hardening (Yama ptrace scope, Landlock,
  hidden kernel addresses, protected links in `/tmp`) and an **audit log**
  (auditd: changes to users, passwords, sudo rules, every sudo; *System
  logs*, *Audit*, as root).
- **Proxy** (Settings, *Network*): for the whole session (web browser,
  system updates, pip, git). **Windows shares** (Start menu, *Network share*,
  `my-share`): opens a shared folder of a PC or NAS (SMB) in the file
  manager; `smb://SERVER/SHARE` typed into the file manager's address bar
  or clicked as a link opens there too. Its window lists the servers of the
  network (1.4.0: Samba servers and NAS by mDNS, Windows PCs by WS-Discovery;
  1.5.0: old servers that only speak NetBIOS; 1.8.0: on a network bigger
  than /22 up to 1024 addresses are asked, the servers found before first
  (`~/.cache/my-distro/servers`), then the computers in the ARP table, then
  the addresses nearest to this computer's own; 1.9.0: while the window is
  open the rest of a network from /16 up to /22 is searched on in the
  background, slowly (50 addresses a second, so 65534 addresses of a /16
  take about 22 minutes, at low priority, one search at a time), and every
  server found is added to the list and remembered for the next time; the
  place reached is kept in `~/.cache/my-distro/scan-progress`, so the next
  start goes on there, and a finished network is searched again after 7
  days, `/usr/lib/my-distro/find-servers`; 1.16.0: a network from /8 up to
  /16 is searched the same way in pieces of a /16: first the /16 around
  this computer's own address, then the next ones outward (the one above,
  the one below, two above, ...), each piece with its own place in
  `scan-progress`; pieces not searched to the end come first, then the ones
  searched more than 7 days ago; a /8 has 256 pieces, about 4 days of the
  window being open; a network bigger than /8 is not searched in the
  background (1.17.0: unless switched on, see below); 1.17.0: on a network
  searched in pieces the likely addresses come first, at the same rate:
  the routers, the DNS servers, the servers found before, the ARP table
  and 16 addresses on each side of each router, then .1, .2, .10, .100 and
  .254 of each /24 of the own /16 (the own /24 first, then outward), then
  that /16 itself, then .1 .2 .10 .100 .254 of each /24 of the other
  pieces (nearest first; about 2 hours with the window open for a /8, 9
  hours of sessions), then the other pieces, so a server on such an
  address in a far piece turns up within hours instead of days. This makes no more searching happen by default than before:
  the window's search still runs only while it is open, the session one
  below only when switched on; 1.10.0: switched on (see below), the
  same search also runs after login without the window, `find-servers --session`, started by the
  desktop's autostart 45 seconds after login: slower (10 addresses a
  second), on networks from /16 up to /22 only (1.16.0: from /8, in /16
  pieces as above; 1.17.0: switched on, also a network bigger than /8, in
  /16 pieces the same way, nearest first, not 0.x, 127.x and multicast;
  then the window's search does it too, and only then), paused while a laptop runs
  on its battery, stopped when the network changes (it goes on with the new
  network, and a network searched before goes on where it stopped), ended
  at logout; when Network share opens, its own, faster search asks the
  session one to step aside and the session one goes on after the window
  closed, so only one search runs at a time. Servers found go to
  `~/.cache/my-distro/servers` as before, so the window and the file
  manager's server list have them. It is off unless you switch it on (on
  a big company or school network a steady stream of questions to every
  address can look like a network scan to its administrators): put the
  line `find_servers = on` into `~/.config/my-distro/settings` (or
  `/etc/my-distro/settings` for everyone; the user's line wins), or start
  the session with `MY_FIND_AUTO=1` in the environment (`MY_FIND_AUTO=0`
  keeps it off whatever the files say); it takes effect at the next login
  (to stop a running one at once: `killall` of `find-servers` and its
  `my-keepalive`)); a click puts one into the address and
  (1.6.0) lists its shared folders, as a guest or with the user name and
  password typed below (`/usr/lib/my-distro/list-shares`: SMB 2.1, NTLMv2,
  signed messages, which Windows 11 wants); a click on a folder puts its
  whole address in. (1.16.0) A server that speaks only SMB 1 (an old NAS,
  Windows XP, an old Samba) is listed too: when a server gives no SMB 2
  answer, `list-shares` asks again over SMB 1, offering SMB 1 and SMB 2
  together, and only a server that picks SMB 1 there is listed over it (one
  that speaks anything newer never is); NTLMv2, the folder list from
  `srvsvc` over the named pipe, or the older RAP list (`\PIPE\LANMAN`) on
  servers without it. SMB 1 is old and less safe (no encryption, weakly
  protected messages), so the window says "Old protocol, SMB 1: this server
  speaks nothing newer. It is not encrypted and less safe." under its
  folders, and its shares are mounted with `vers=1.0` (`my-power
  mount-share --smb1`; without it `mount.cifs` speaks SMB 2.1 or newer, as
  before). A share of a server that wasn't listed in the window (a link, a
  typed address) is mounted the usual way first; if that fails and
  `list-shares --probe` says the server speaks only SMB 1, it is mounted
  again with `--smb1`, and a notification says so. A server that wants
  signed SMB 1 messages was not listed in 1.16.0; (1.17.0) signed in as a
  user, `list-shares` signs its SMB 1 messages (MD5 over the NTLM session
  key, the message and its sequence number) and checks the server's
  answers the same way (an answer with a wrong signature is not used), so
  it is listed; a guest's messages can't be signed (listed only where the
  server lets guests in unsigned). Tests: `python3 tests/t_listshares.py`
  (a pretend SMB 1 server, `tests/smb1_fake.py`; run as root with Samba
  installed, also a real Samba limited to SMB 1 with `server signing =
  mandatory`). Also (1.16.0) `my-power`
  finds `mount.cifs` in `/sbin`, where cifs-utils puts it (it looked only
  in `/usr/sbin`, which the image doesn't have). (1.7.0) An address with a server but no share
  (`smb://SERVER`, `smb://USER@SERVER`, `\\SERVER`), from the file manager
  or a link, lists that server's shared folders at once, as a guest first;
  if the server wants a login, type the user name and password and press
  Enter or Connect, then click a folder. (1.10.0) A link with a folder
  inside the share, `smb://SERVER/SHARE/sub/dir` (`%20` and the like are
  decoded), mounts the whole share in `/media` as before and then opens
  the file manager at `sub/dir` inside the mount; a link to a file opens
  its folder, and (1.12.0) with that file selected (`pcmanfm --select
  FILE`, a patch to PCManFM; also when PCManFM runs already); a path that isn't on
  the share (or goes up with `..`) opens the share's top folder, and a
  notification says so. (1.13.0) Such a link mounts only that folder:
  `mount.cifs //SERVER/SHARE/sub/dir` (the prefix path) at
  `/media/SERVER-SHARE~sub~dir`, so the mount shows just that folder; a link
  to a file mounts its folder (the server refuses a file as the folder, then
  `my-power` tries the folder above, and if that fails the whole share, and
  the file manager opens what is left inside). A mount of the whole share or
  of a folder above the link is used instead, the deepest one (found in
  `/proc/mounts`, whether the folder is in the source or in `prefixpath=`),
  and so is a mount of exactly that folder; a sibling folder gets its own
  mount, and `my-eject` or Eject in the file manager unmounts each by itself.
  A link with `..` or characters that don't belong in a mounted path (`,`
  `"` `'` `\` `:` `*` `?` `<` `>` `|` `~`, control characters) mounts the
  whole share as before and opens the share's top folder (with a note for
  `..`); `my-power mount-share` refuses such paths itself (exit code 2).
  (1.15.0) In the mount point's name a space, `$` and `%` are written
  `%20`, `%24` and `%25` (`/media/nas-My%20Share%24~a%20b`), so different
  names never get the same mount point: before, a space and `$` were both
  `_`, and `a b` and `a_b` got `-2`. Names without those characters stay as
  they were. A share mounted before the update under the old name (with `_`)
  is still recognised (`my-share` reads the source in `/proc/mounts`, and
  `my-power` looks at the old name too), so it is reused, not mounted twice.
  A name that would be longer than 250 bytes once written this way isn't
  mounted on its own: the folder above (at last the whole share) is, and the
  rest is opened inside it. Test: `bash tests/t_share_path.sh`.
  **Sharing** (Start menu, `settings/my-sharing.c`): shares a
  folder of your home and the printers with the other computers of your
  network (Samba, installed from the Software app when you first switch it
  on); off by default, and the firewall opens only while it is on, only for
  local networks.
- **Switch user**: Start menu or lock screen; another person logs in on a
  second screen while your desktop stays locked (Ctrl+Alt+F7 goes back).
- **Parental controls** (*Users and system*, *Parental controls…*): the hours
  a user may use the computer and minutes per day; the login screen enforces
  them and warns 5 minutes before the end.
- **Languages**: my-distro's own programs in English, German, French,
  Spanish, Italian, Polish, Romanian and Turkish (gettext, `po/*.po`).
  Choose in the setup (for everyone), in *Users and system*, or per user in
  Settings, *Language*.
- **Firmware updates** (*Users and system*, *Firmware*; `fwupdmgr`): fwupd
  asks the LVFS for new firmware of the computer's parts (UEFI, disks,
  docks, ...) and installs one only after you confirm it.
- **Secure Boot**: the ISO and installed systems start with Secure Boot on,
  through Debian's Microsoft-signed shim, once my-distro's key is enrolled
  (see [Secure Boot](#secure-boot)).
- **Videos**: H.264, H.265, VP9 and AV1 (dav1d), decoded with the graphics
  chip where VA-API can (Intel, with the iHD package for chips since ~2020;
  AMD), else on the CPU.

## Try it

**Don't want to build it?** Download a ready ISO from
[Releases](https://github.com/dominicdiesahne/my-distro/releases/latest)
and go to step 2.

### 1. Build the ISO

You need a Linux machine (or WSL2 on Windows) with about **20 GB of free disk**
and a few hours of time for the first build. Buildroot compiles everything
from source: the toolchain is prebuilt, but the kernel, Xorg, GTK and the rest
are not. Rebuilds after that take minutes.

Build tools (Debian/Ubuntu/Kali):

```bash
sudo apt install build-essential bc bison flex libelf-dev libssl-dev libncurses-dev cpio wget rsync unzip file patch perl bzip2 python3 qemu-system-x86
```

Then:

```bash
git clone https://github.com/dominicdiesahne/my-distro.git
cd my-distro
make desktop
```

The result is **`out/my-distro.iso`** (~800 MB). Build files go to
`~/my-distro-build` (change with `make desktop BUILD=/some/path`), not into
the repository. Kali on WSL: `setup-kali.sh` fixes the usual Kali/WSL update
problems and installs the tools.

### 2. Boot it

```bash
make run-iso      # QEMU
```

**VirtualBox:** New VM, type *Linux*, version **Other Linux (64-bit)** (it must
be a 64-bit type, otherwise the kernel can't start and the screen stays black),
4096 MB RAM, 2 CPUs, no hard disk. Settings, Storage: put `my-distro.iso` in
the optical drive. Display: graphics controller *VMSVGA*. Start.
(The live system keeps its files in RAM, about 1.6 GB since Chromium came
in 1.6.0: it needs 3 GB of RAM, 4 GB is more comfortable. An installed
system needs much less.)

**VMware:** new VM from the ISO, *Other Linux 6.x kernel 64-bit*, 4 GB RAM.
**Hyper-V:** Generation 2 VM, 4096 MB RAM, Secure Boot template *Microsoft
UEFI Certificate Authority* (or Secure Boot off), ISO in the DVD drive.

In the boot menu, *safe graphics* helps if the screen stays black.

#### On a real PC

Write the ISO to a USB stick (at least 1 GB; **everything on it is
deleted**):

- **Windows:** [Rufus](https://rufus.ie): choose the ISO, and when it asks,
  **"Write in DD image mode"**. Or [balenaEtcher](https://etcher.balena.io).
- **Linux:** `sudo dd if=my-distro.iso of=/dev/sdX bs=4M status=progress && sync`
  (`/dev/sdX` = the stick, check with `lsblk`; the wrong letter overwrites
  another disk).

Then start the PC from the stick (the boot menu key is usually F12, F11, F8
or Esc). **Secure Boot** can stay on: the first time, a blue screen
(MokManager) appears because the PC doesn't know my-distro's key yet;
enroll it once (see [Secure Boot](#secure-boot)), or switch Secure Boot off
in the firmware settings. The live system runs from RAM and changes nothing
on the PC's disk unless you run *Install to disk*.

What works: Intel and AMD graphics (the screen's resolution, several
monitors, 3D with the graphics chip), wired
network with Intel or Realtek cards,
Wi-Fi (below), Bluetooth, laptop touchpads (I2C) and USB keyboards and
mice, NVMe, SATA and USB disks, Intel HD Audio, (1.15.0) the audio DSP of
newer Intel laptops (Sound Open Firmware, see [Sound](#sound)), printers
(network and USB). NVIDIA graphics only get the basic firmware screen.

**Wi-Fi:** click the Wi-Fi bars in the taskbar (or Start menu, *Wi-Fi*),
pick a network, type its password. my-distro remembers it
(`/etc/wpa_supplicant.conf`, kept by system updates) and connects again by
itself. Drivers and firmware are in for Intel, Qualcomm Atheros, MediaTek,
Realtek and Broadcom chips, and most USB Wi-Fi sticks. Networks without a
name (hidden) and enterprise Wi-Fi (eduroam with username + password, or with
certificates) are set up in the window too (*Other network…*).

If something doesn't work, a terminal shows what the PC has: `lspci -k`
(each device and the driver that took it), `dmesg | grep -i firmware`.

### 3. Set it up and log in

The **setup** comes first: keyboard layout, your account (name, user name,
password), a name for the computer and a color theme. Your password is also
the administrator (root) password, unless you untick that and choose another.
Then log in with your new account.

On the live system you can **skip** the setup and use the demo account:

| User | Password | |
|---|---|---|
| `dominic` | `dominic` | normal user, pre-filled on the login screen |
| `root` | `root` | administrator |

The live system runs in RAM and forgets everything (also the account from the
setup) when it shuts down, unless you [install it](#4-install-to-a-disk-optional).
Change users and passwords later in **Users and system** (Start menu), or your
own password with `passwd`.

### 4. Install to a disk (optional)

The live system forgets everything when it shuts down. To keep your files,
install it onto a hard disk:

1. Give the VM a hard disk: **VirtualBox** Settings, Storage, add a hard disk
   (8 GB is plenty, dynamically allocated). In QEMU: `make run-install`.
2. Boot the ISO and log in, then double-click **Install to disk** on the
   desktop (or Start menu, *Install to disk*; or `my-install` as root).
   It asks for the root password (yours from the setup, or `root` if you
   skipped it).
3. Pick the disk, type `yes`. **Everything on that disk is deleted.**
   It copies the system (a minute or two) and installs GRUB. If you did the
   setup, your account is copied too; if you skipped it, the installed system
   starts with the setup.
4. Power off, remove the ISO from the optical drive (VirtualBox: Storage,
   click the CD, *Remove disk from virtual drive*), start the VM again.
   QEMU: `make run-disk`.

It now boots from the disk, and changes stay. The disk gets three
partitions: 1 MB for GRUB on BIOS PCs, 256 MB EFI system partition for UEFI,
the rest is the system (ext4). It boots with BIOS and UEFI alike. A swap
file `/swapfile` (half the RAM, 1-8 GB) is for hibernating.

**Next to Windows or another Linux** (1.4.0, 1.5.0, 1.6.0): on a disk that
has partitions, the installer offers to install into its free space instead
(8 GB or more in one piece). Started with UEFI it needs a GPT disk with an
EFI partition: my-distro's start files go to `EFI/my-distro` there, the
firmware gets a *my-distro* entry. Started with BIOS (1.5.0): a GPT disk
gets a 1 MB BIOS boot partition; GRUB goes into the disk's first sector
(the old first MiB is kept in `/var/lib/my-install` on the new system). On
an MBR disk (1.6.0) my-distro goes into a logical partition when the free
space is inside the extended partition, else into a free one of the four
partition slots; with all four taken, the extended partition grows over
free space right after it, and with no extended partition and one slot
left, a new extended partition is made there. Four primary partitions and
no extended one (1.8.0): when the free space (or the space a partition is
made smaller for) lies right after the last partition, that partition
becomes a logical one: a new extended partition in its slot spans it and
the free space, and my-distro's logical partitions follow it. Only the
partition table changes, in one write; no data moves. The extended
partition's boot record needs one free sector in front of the partition
(1 MiB-aligned partitions usually leave a gap there); without it, or when
the last partition is the active one, Windows' (its start files or Windows
itself) or a Windows recovery partition (Windows starts only from primary
partitions), the installer says so and changes nothing. The partition gets
the next number (`sda4` becomes `sda5`) and with it a new PARTUUID (an MBR's
PARTUUID is the disk ID and the number); its filesystem UUID stays. The
confirmation shows this plan and the other Linux systems' `/etc/fstab`,
`crypttab`, (1.9.0) `/etc/default/grub` and GRUB menus that name it by its
old PARTUUID (they get the new one, the old file stays as
`FILE.before-my-install`) or by a device name. Device names (1.9.0) get the
new number too (`/dev/sda4` becomes `/dev/sda5`, `(hd0,msdos4)`
`(hd0,msdos5)`, in the same files, with the same copies) where they can be
shown to mean this disk in that system, which may call it differently than
my-distro (`sda` where my-distro sees `vda`): a kernel name `/dev/NAME4`
when that system's own `/etc/fstab` mounts `/` from `/dev/NAME` plus the
number of the partition it is on (same filesystem type); GRUB's `hdN` when
the menu's search lines name one of this disk's filesystems by UUID with
`hdN` and its number (as `grub-mkconfig` writes them), or when the computer
has no other disk and the menu names only `hd0`. Other numbers stay
(`/dev/sda1`, `/dev/sda44`, `hd0,41`), and so does a name that can't be
shown to be this disk (`/` by UUID, another disk's `/dev/sdb4`): that one
is shown as a warning, to change there. The install's end lists what was
changed; the log has each change. (1.14.0) The same rules apply to the
other places that system keeps its hibernation (`resume`) device:
`/etc/initramfs-tools/conf.d/resume` (`RESUME=/dev/sda4`), `/etc/uswsusp.conf`
(`resume device =`), dracut's `/etc/dracut.conf` and `/etc/dracut.conf.d/*.conf`
(`kernel_cmdline="resume=/dev/sda4"`), `/etc/kernel/cmdline`, systemd-boot's
`/boot/loader/entries/*.conf` and openSUSE's `/etc/sysconfig/bootloader`
(`/etc/default/grub`'s `GRUB_CMDLINE_LINUX*` was already covered): a
`/dev/sdaN` that is provably this disk's gets the new number, anything else
stays (`resume=UUID=...` and `PARTUUID=` forms never need a change). An
initramfs may embed the old resume device. (1.15.0) When my-install changed
a file that system's initramfs embeds (initramfs-tools, uswsusp or dracut
settings, or its crypttab; its device name or its PARTUUID), it makes the
initramfs again itself at the end of the installation, with that system's
own tool in a chroot of it: its root mounted, `/usr`, `/var` and `/boot`
too where its fstab has them on partitions of their own, its EFI partition
(`/boot/efi`, `/efi`) read-only, `/proc`, `/sys` (read-only), `/dev`, a
fresh `/run` (with udev's database, read-only) and `/tmp`; then
`update-initramfs -u -k all` (Debian, Ubuntu), `mkinitcpio -P` (Arch) or
`dracut -f --regenerate-all` (Fedora, openSUSE; not openSUSE's `mkinitrd`,
which also rewrites the boot loader), at most 20 minutes, its output in the
log, no network where `unshare -n` can do that. Each initramfs in its
`/boot` (not rescue or kdump images) is copied first to
`FILE.my-distro-bak` (mode 600: an initramfs can hold keys; kept where the
new one differs, put back if anything fails). Only when its fstab's `/` is
that very partition (and btrfs subvolume): an encrypted or LVM root is never
touched; only when its `/bin/sh` is a program for this processor (x86-64)
and runs here, and its `/boot` has room for the copies. Its hooks run as
root in it, so its boot loader tools (`update-grub`, `grub-mkconfig`,
`grub-install`, `os-prober`, openSUSE's `update-bootloader`, `efibootmgr`;
also their `grub2-` names) are replaced for the run by a script that does
nothing (a read-only bind mount over each): no hook rewrites a boot
sector, the EFI partition or a boot menu, or mounts this disk's other
partitions; `efivarfs` isn't there, so no firmware boot entry changes.
Whatever is still running in it at the end is killed and everything is
unmounted, also when it fails. If anything does not work (no tool, its tool
fails or takes too long, no room, another processor, `/boot` not found),
the old initramfs stays and the install's end says why, and to run
`update-initramfs -u`, `dracut -f` or `mkinitcpio -P` in that system once.
(1.16.0) **Another Linux that is encrypted or in LVM**: for each LUKS
partition on the disk the installer asks for that system's passphrase
(Enter skips it, as before; three tries), opens it, switches on LVM inside
it or on a partition of its own (`lvm vgchange -ay`) and looks in its
logical volumes for the same files; afterwards everything is closed and
switched off again, before the partition table changes. The passphrase
stays in the installer's memory only. The files it found are changed in
there (opened again for that), and its initramfs is made again the same
way: its LUKS volume opened under the name its `/etc/crypttab` gives it
(which `update-initramfs` and `dracut` look for; with `update-initramfs` a
root whose crypttab doesn't name it is not touched), its volume group
switched on; a `/usr`, `/var` or `/boot` in another of its LUKS volumes
(an encrypted `/boot` too) is opened with the key file its crypttab names
in it, or the same passphrase, or is in LVM. A `/var` that can't be found
gets an empty one for `dracut` and `mkinitcpio` (`update-initramfs` keeps
its list of kernels there, so not for it). (1.16.0) **An initramfs on the
EFI partition** (systemd-boot with `kernel-install`'s
`MACHINE-ID/VERSION/initrd`, a unified kernel image in `EFI/Linux` from
`ukify`, `dracut --uefi` or `mkinitcpio`): only then the EFI partition is
read-write for the run (otherwise read-only, as before), with room checked
there; those files, and the boot entries and kernels next to them, are
copied to `FILE.my-distro-bak` first (another system's images are left
alone), and if anything fails the old ones are put back and the files its
tool added (a new image or entry) are taken away. `bootctl` is switched off
with the other boot loader tools, and `noauto,x-systemd.automount` EFI and
`/boot` entries count as found.
(1.17.0) **More of the other Linux's setups**: the installer looks first in
the filesystems that aren't encrypted, then opens each LUKS volume with a
key file another system on the disk names for it, if one does (the third
field of its `/etc/crypttab`: a file in it, on its `/boot` or EFI partition
as its fstab mounts them, or `FILE:DEVICE`; `rd.luks.key=` and Arch's
`cryptkey=` on its kernel command line; tried with `cryptsetup
--test-passphrase`, kept in the installer's memory only, at most 64 KB),
and asks for the passphrase only of the others, one at a time (each opened
volume may hold the next one's key file). A volume that its system opens
with a TPM chip, a FIDO key, a smart card or Clevis: (1.19.0) see below;
else the installer asks for its passphrase or recovery key if it has
one, or says it can't look in it and what to do. A volume group over
several LUKS volumes is looked at once all of them are open, and opened
with all of them again later. Device names in an encrypted or LVM system
are changed like those of a plain one where its own records show they are
this disk's: its fstab mounts `/` from `/dev/mapper/NAME` and its crypttab
opens NAME from `/dev/sda4`; or `/` is a logical volume and that system's
own LVM backup (`/etc/lvm/backup/VG`, written there: its `creation_host` is
its hostname) names the physical volume `/dev/sda4`, or `/dev/mapper/NAME`
which its crypttab opens from `/dev/sda4`. On a computer with no disk but
this one, the device names in a system's files (any system) are changed
when they all name one disk, the first disk's name of this disk's kind
(`/dev/sda`, `/dev/vda`, `/dev/nvme0n1`, ...). When its initramfs is made
again: a `/usr`, `/var` or `/boot` on a software RAID is put together with
`mdadm --assemble` (arrays with a member on this disk or named in its
`mdadm.conf`; only when all their disks are found, and one that mdadm
calls degraded is stopped again: never with a disk missing; stopped again
afterwards; needs mdadm and the kernel's md driver in the live system, else
the end says so); one on the network (NFS, CIFS, `_netdev`) is not
mounted, and the end says that. openSUSE's `sdbootutil` and Pop!_OS's
`kernelstub` are switched off for the run like the other boot loader
tools; an initramfs on the EFI partition that was a copy of one in its
`/boot` (what they put there) gets the new one copied over it (the old one
kept as `.my-distro-bak`); one that is no such copy but has that system's
names in its path is left as it was and named at the end. A second
installation keeps the first one's copies: its own copy is then
`FILE.my-distro-bak.2` (`.before-my-install.2`, the next free number).
(1.19.0) **Keys in a TPM chip, a security key or on a USB stick**: a volume
set up with `systemd-cryptenroll --tpm2-device=` or Clevis (`tpm2`) is
opened with this computer's TPM chip if the chip gives its key to another
system than that one: one bound to no PCRs always does, and as this only
comes up on a PC started with BIOS, one bound to PCRs 0-3 or 7 normally
does too (the firmware, its settings and Secure Boot: not which system
starts; the USB stick or a changed boot order can still change them); one
bound to what starts (the boot loader, the kernel: PCRs 4, 5, 8 and up)
never does, and the installer says so. Its PIN is asked for once (wrong ones lock the chip).
One set up with `--fido2-device=`: plug the security key in, type its PIN,
touch it. `/usr/lib/my-distro/luks-token` does both; the key it gets is
tried with `cryptsetup --test-passphrase` and kept in the installer's
memory only. A key file on a device of its own (`FILE:DEVICE` in the
crypttab, Debian's `passdev`, the device's own bytes with `keyfile-size=`):
the device is found by the name written there and mounted read-only, or
the installer asks you to plug it in. Debian's `decrypt_keyctl` (one
passphrase for several volumes) is asked once; any other `keyscript=` is
that system's own program, which the installer names but never runs as
root: it asks for the passphrase.
(1.19.0) **A Linux on a software RAID** (mdadm; with LUKS or LVM on it too)
is looked at like the others: its RAIDs are put together read-only
(`start_ro`: looking writes nothing) and only when all their disks are
there, its device names (also in `mdadm.conf`) are changed and its
initramfs is made again, and they are stopped afterwards. It is in
my-distro's boot menu, through its own GRUB menu on the RAID; a RAID with
a disk missing is never started, and the end names it. No filesystem on a
RAID is made smaller: the array and its other disks would have to shrink
with it. When a whole disk is erased, the installer says so if it belongs
to a RAID.
The old partition table is kept
as `/var/lib/my-install/partitions-before.sfdisk`. Either way my-distro's boot
menu also starts the other system (Windows from its partition, another
Linux through its own GRUB menu, on ext4 or btrfs).
Too little free space (1.5.0): it lists the NTFS, ext4 and (1.6.0) btrfs
partitions that can give 8 GB or more (their files, 10% and at least 2 GB
of room stay), asks how much, and makes that one smaller first:
`ntfsresize` (which refuses a hibernated Windows or one with Fast Startup,
and one that wants `chkdsk`), `e2fsck` + `resize2fs`, or `btrfs filesystem
resize` (it moves its data out of the end itself), then the partition's
end. (1.16.0) A btrfs over several disks: only when all its disks are
there, and only the device on this partition gets smaller (`btrfs
filesystem resize DEVID:SIZE`); its minimum is what that device's share of
each kind of block uses (`btrfs device usage -b`, and how full each kind
is) and 1 GB. What moves out of its end is written again in its profile:
for RAID1, RAID1C3, RAID1C4, RAID10 and RAID0 enough of the other disks
need 1 GB of unallocated room for the copies, or it isn't offered (it says
why). (1.17.0) RAID5 and RAID6 too: one (RAID6: two) of the other disks
needs that room, and btrfs must have recorded no errors on its disks
(`btrfs device stats`; else it says to run `btrfs scrub` there first). With
one of its disks missing it is never made smaller; the installer says what
to do (connect it, or `btrfs replace` / `btrfs device remove missing` in
that system). XFS and BitLocker partitions are listed with why they can't
be made smaller. Windows then checks its disk once at its next start.
Back up first: if the power fails in the middle, files can be lost.
**Encrypted next to another system** works on BIOS PCs too (1.6.0): the
kernel and the start-up system that asks for the passphrase get a 512 MB
FAT boot partition of their own (MBR type `ea`, which Windows leaves alone;
GPT: XBOOTLDR), next to the encrypted one. On UEFI they go onto the EFI
partition as before.

**Encrypt the disk** (the installer asks): the system partition becomes a
LUKS2 volume (AES-XTS, the passphrase stretched with Argon2id) with the ext4
filesystem inside. GRUB can't read that, so the kernel, a small start-up
system (initramfs, made by `my-mkinitramfs`) and GRUB's own files go onto the
EFI partition. At the start the initramfs (`/usr/lib/my-distro/initramfs-init`)
asks for the passphrase, opens the volume, wakes the system from hibernation
if there is an image, and starts `/sbin/my-init` from it. After every system
update `installed-fixups` puts the new kernel there and makes the initramfs
again. If you forget the passphrase, the files are gone.

### Keyboard shortcuts

| Shortcut | Does |
|---|---|
| Super (alone), Super+Space or Alt+F1 | Start menu |
| Super+S | Search files |
| Super+T or Ctrl+Alt+T | Terminal |
| Super+E | File manager |
| Super+Up / Super+Down | Maximise / minimise |
| Print / Alt+Print / Shift+Print | Screenshot: screen / window / area |
| Super+Shift+R | Start / stop recording the screen |
| Super+L | Lock the screen |
| Super+Z, Super+plus / Super+minus | Magnifier on/off, bigger / smaller |
| Super+R | Read the selected text aloud (again: stop) |
| Super+Alt+S | Screen reader on/off |
| Super+K | On-screen keyboard on/off |
| Volume keys, brightness keys, Sleep key | Louder, quieter, mute; brighter, darker; lock and suspend |
| Alt+Tab, Alt+F4 | Switch / close windows |
| Ctrl+Alt+F1 / Ctrl+Alt+F7 | Text console / back to the desktop |
| Ctrl+Alt+Del or Ctrl+Alt+End | (1.19.0) The system's own screen: before you type your password on the [permissions'](#permissions) screen, or to see whether a screen is real. Closes nothing, doesn't restart |

The keyboard layout is German (`desktop/overlay/etc/X11/xorg.conf.d/00-keyboard.conf`).

(1.15.0) **Passwords with any character.** The login screen, the screen
lock and the permissions' password screen take any character the keyboard
layout types, as UTF-8, with AltGr, dead keys and Compose: ä ö ü ß € on
the German layout (`login/utf8-keys.h`: Xlib's own input method,
`Xutf8LookupString`, no input method server). These are the same bytes the
setup and *Users and system* hash when they set a password, so a password
like `Bär€n` works everywhere on the desktop. The login screen uses the
system's layout (chosen in the setup or in *Users and system*,
`00-keyboard.conf`) until it knows yours (see below), the screen lock runs
in your session and so has its layout (also one changed with `setxkbmap`,
and the group you switched to), the permissions' password
screen takes the session's (see [Permissions](#permissions)). Control
characters are left out, Backspace takes away a whole character, the field
shows a dot per character, 254 bytes at most (what `my-checkpass`, the
lock's check, reads); the screen reader never says any of it (only the
user name's letters on the login screen, which stays plain ASCII). Until
1.14.0 these screens took plain ASCII only.

(1.16.0) **The text console has the same layout.** The console login
(Ctrl+Alt+F1, BusyBox `login`), recovery mode and the passphrase prompt of
encrypted disks type with the system's keyboard layout (the one in
`00-keyboard.conf`), in Unicode: ä ö ü ß, AltGr+E for €, the dead keys
(´ then e is é) send the same UTF-8 bytes as on the desktop, so a password
like `Bär€n` works there too. Until 1.15.0 the console had the kernel's US
layout. `my-console-keymap` loads it at the start (`S01keymap`, early, so
recovery mode has it too) and when the layout changes in the setup or in
*Users and system*: it puts consoles 1-6 into Unicode mode (`kbd_mode -u`,
UTF-8 line editing, so Backspace takes back a whole ä) and runs kbd's
`loadkeys -u` with two files: kbd's keymap for the layout (Ctrl, Alt,
switching consoles, the letters in their places) and ours,
`/usr/share/my-distro/keymaps/LAYOUT.map`, which changes the keys where kbd's
keymap types something else than the X layout on the plain, Shift and
AltGr levels (kbd's German one has ¤ on AltGr+E, for example) and adds the
dead keys' combinations as X's Compose file makes them. These files are
made by `desktop/make-console-keymaps.py` from the build's xkeyboard-config
and kbd (run it again when they change; `tests/t_console_keymap.sh` checks
every layout of the setup against X). The passphrase prompt (initramfs)
loads the same layout with BusyBox `loadkmap` (`my-mkinitramfs`). Before
1.16.0 it had kbd's keymap without dead keys, in Latin-1.

(1.17.0) **Shift+AltGr, Caps Lock and the passphrase prompt.** Shift+AltGr
(the fourth level: ẞ, Ω on the German layout) types what X types: our
keymaps add kbd's missing keymap 3. Caps Lock works as in X, also for
letters beyond Latin-1 (č ł ő ş ș) and the Czech number row (Caps Lock ě
is Ě, with Shift 2): the kernel's own Caps Lock only knows 8-bit letters,
so in our keymaps the Caps Lock key is `ShiftL_Lock`, and keymaps 16-31
are the others with Caps Lock on, made from X's key types. The Caps Lock
light follows it (LED trigger `kbd-shiftllock`, set by
`my-console-keymap` and, for keyboards plugged in later,
`/etc/udev/rules.d/60-my-capslock.rules`). The passphrase prompt gets the
system's layout (`00-keyboard.conf`) and follows it: *Users and system*
and the first-boot setup run `my-mkinitramfs` after a change, and so does
every update (installed-fixups), so existing installations get it with
the update to 1.17.0. The prompt shows the layout ("Keyboard layout: de").
There, kbd's `loadkeys` loads the dead keys' whole table after `loadkmap`
(`my-console-keymap --initramfs`: the compose lines of `loadkeys -t`), so
´ then c is ć as on the console. Until 1.16.0 the prompt kept the layout
chosen at installation, and its dead keys made only Latin-1 letters.

(1.17.0) **The text console follows your session's layout.** If you
switch the layout in your session (`setxkbmap us`, or the key that
switches between the groups of `de,us`), Ctrl+Alt+F1 now has that layout
too while your session runs, and the system's again when it ends. Until
1.16.0 it always had the system's. Loading a console keymap needs root, so
the login screen does it (`my-login`, which runs as root and is connected
to your X server): once a second it looks whether the layout or the group
changed, and runs `my-console-keymap` with the current group's layout
(`de,us` on `us`: `us`). A session can't choose any other keymap: only a
name (lower-case letters, digits, `_` and `-`) whose file is in
`/usr/share/my-distro/keymaps` (the layouts the setup offers) is taken, and
`my-console-keymap` checks it again. A layout without such a file (`se`)
gives the console the system's layout (`/run/my-login/kbd-N`: what the
session on display :N wants, `/run/my-login/console-layout`: what is loaded,
empty for the system's).

(1.19.0) **Variants, and the session in front.** The console has the common
variants of these layouts too: `setxkbmap de nodeadkeys` gives it
`de-nodeadkeys.map`, `us intl` `us-intl.map`, and so on (60: no dead keys,
the US international ones, Dvorak, Colemak and Workman, the French `oss`,
`latin9`, `azerty`, `afnor` and `bepo`, Swiss French, Czech `qwerty` and
`bksl`, Turkish `f`, ...; `ls /usr/share/my-distro/keymaps` shows them, the
list is `VARIANTS` in `desktop/make-console-keymaps.py`). Some of the files
have only what differs from their layout; all keymaps together take less
than 100 KB of the compressed image. A variant without a file (`neo`, `mac`)
gives the layout without it, as in 1.17.0. A line `XkbVariant` set by hand
in `00-keyboard.conf` counts for the consoles and the passphrase prompt too.
Ctrl and Alt with a letter are now the letter's on every layout (on the
Czech one Ctrl+Z and Ctrl+Y were swapped). With two sessions (*Switch user*)
the keymap, which belongs to all consoles at once, follows the session in
front; on a text console, the one that was in front last. Until 1.18.0 it
followed the one whose layout changed last. The kernel tells the login
screen when another console comes to the front.

(1.16.0) **The login screen has your keyboard layout.** If you switch the
layout in a session (`setxkbmap de,us`, or the key that switches between
the groups of such a layout), the login screen used to have the system's
anyway, so the password had to be typed on another layout than the one you
were used to. Now, when your session ends, the login screen (it is root,
and it is the same X server) writes down what the X server has: what
`setxkbmap -query` says and the group you are on, in
`/var/lib/my-distro/layouts/NAME` (root's folder, 0700). When the user name
is chosen on the login screen (it is filled in, or you press Tab or Enter
after typing it, or click the password field), the screen sets that layout
and group before you type the password, shows *Keyboard layout: us* above
the password field and, with the screen reader on, says it. A name that is
unknown or has no layout written down yet gets the system's layout (the one
the X server started with), also after someone else's session. What is read
from the file is checked: only the names XKB's files have (letters, digits
and `_-+.,:()`, one word, up to 127 characters), a group from 0 to 3 below
the number of layouts, no odd line; one odd line and the whole file is
unused. The options `srvrkeys:` are left out (they could take away
Ctrl+Alt+F1..F12). `setxkbmap` is started without a shell and for 3 seconds
at most. See [Limitations](#limitations) for when it isn't written down.
(`login/xkb-layouts.h`.)

(1.17.0) The layout is also written down when you log in and every time
it or the group changes in your session (the login screen looks once a
second), not only when the session ends. So after a crash, a power cut or
a reboot with the session open, the login screen still has the layout you
last used. (1.17.0) The user name field has the system's layout: when it
gets the focus (a click, Tab), the system's is set again, so a name is
always typed on the same layout, not on the last user's.

(1.16.0) **The password screen's group.** With a layout like `de,us` and a
switch key, the permissions' password screen used to start on `de` even if
the session was on `us`. Now it also asks the session's X server for the
current group (`XkbGetState`, in the same query, as you) and locks that
group on its own X server (`XkbLockGroup`) once the screen is up, and again
when a keyboard is plugged in (a new keyboard can reset it). See
[Permissions](#permissions). The screen lock runs in your session, so it
keeps the group you are on (it never changes the layout).

## How it works

### Boot

1. GRUB loads the kernel and the whole root filesystem into RAM (initrd).
2. The kernel starts our init, `/sbin/my-init` (`init/init.c`). The files
   are in the kernel's first filesystem (rootfs), which no process may
   `pivot_root` away from, as sandboxes (bubblewrap) do: init bind-mounts
   it onto itself and makes that its root, so `/` is an ordinary mount
   (nothing is copied, no extra RAM).
3. init mounts `/proc`, `/sys`, `/dev`, `/tmp` and runs `/etc/init.d/rcS`:
   `S00reset` (a factory reset, if one was asked for), `S01keymap` (1.16.0:
   the keyboard layout on the text consoles),
   `S02sysctl` (kernel settings, crash reports), `S03audit` (audit log),
   udev, `S20zram` (compressed swap), the system D-Bus, `S35firewall`,
   `S40bluetoothd` (Bluetooth), network
   (DHCP), `S45sound`, `S46power` (lid switch, CPU speed, swap file),
   `S47securekey` (1.19.0: Ctrl+Alt+Del, not in recovery mode),
   `S48time` (clock from the internet), `S49packages` (Software app
   programs after an update), `S50avahi-daemon` (finds printers),
   `S50crond` (scheduled tasks), `S50history` (file history), `S60docker`
   (if Docker is installed), `S81cupsd` (printing), `S90desktop`,
   `S91sharing` (if Sharing is on). Daemons run under
   `my-keepalive`, which starts them again if they crash.
4. `S90desktop` starts `login-screen`, which writes a new random cookie
   (`/run/my-login/xauth-0`, root's) and starts the X server with
   `-auth` that file and **`my-login`** as its only client.
5. After login, `my-login` drops root rights and runs `~/.xinitrc` as you,
   which starts the session D-Bus and Openbox. Openbox runs your
   `~/.config/openbox/autostart`, which first runs the system's
   `/usr/lib/my-distro/autostart` (notifications, taskbar, screen lock, search
   indexer, desktop icons; updated by system updates) and then your own
   programs (a terminal).
6. *Log out* ends the session; `my-login` ends with it, and
   `login-screen` starts a new X server with a new cookie and the login
   screen (1.18.0; before, the same X server stayed). (1.19.0) In between,
   the login screen's wallpaper is on the screen (painted on `/dev/fb0`)
   instead of black. If another console is in front when the session ends
   (*Switch user*, Ctrl+Alt+F1), it stays there, and the login screen
   starts when you go to console 7.
   *Power off* sends init `SIGUSR2`: it stops all processes, makes the root
   filesystem read-only (installed system) and powers off.

On an installed system GRUB starts the kernel from `/boot/bzImage` on the
ext4 partition with `root=PARTUUID=... init=/sbin/my-init`, so step 1 loads
no initrd: the kernel mounts the disk itself and the rest is the same.

Its boot menu also has **recovery mode** (`my-recovery` on the kernel line):
`S50history` and `S90desktop` don't start, so there is only the text console.
(1.16.0) Its console has the system's keyboard layout, so a password with
ä or € can be typed. After logging in as root it lists what helps: `my-update rollback` (undo the
last update), `my-reset` (factory reset), `passwd`.

### Factory reset

`my-update keep-list` lists everything system updates keep: users and
passwords, home folders, `/var`, the computer name, Wi-Fi networks, VPNs, the
time zone and other settings. While the image is built,
`desktop/post-fakeroot.sh` copies the fresh state of these into
`/usr/share/my-distro/factory` (root only). `my-reset` marks a reset and
restarts; at the next start `S00reset` deletes all of them, puts the factory
copies back and runs `installed-fixups`. Then the setup runs as after
installing. The system's own files stay in the version they have; programs
from the Software app are removed first (`my-pkg remove --all`).

### System-wide undo

`my-historyd` (root) asks the kernel's **fanotify** for `FAN_CLOSE_WRITE` on the
whole root filesystem, so it hears about every file any program wrote and
closed. It copies each such file into `/var/lib/my-history/store/` as the next
version (up to 50 per file); at boot it saves `/etc`, `/root` and `/home` as
version 0. Versions belong to the file's owner, so users only see their own
files. Paths in `/etc/my-history/exclude` (logs, caches) are skipped.

| Command | Does |
|---|---|
| `my-undo` | undo your last change (run twice = redo) |
| `my-undo list` | recent changes |
| `my-undo history FILE` | versions of FILE |
| `my-undo restore FILE N` | restore version N |
| `my-undo show FILE N` | print version N |

The **File history** window (Start menu, or right-click a file in the file
manager) shows the same with buttons.

### Semantic search

The embedding model **all-MiniLM-L6-v2** (25 MB, run by llama.cpp on the CPU)
turns a text into 384 numbers that describe its meaning. `my-indexd` runs in
each session, cuts the text files in your home folder into ~700-character
sections and stores one vector per section in `~/.cache/my-search/`; other
files are indexed by name. It picks up new, changed and deleted files every
5 seconds. A search turns your query into a vector and ranks files by cosine
similarity, plus a small bonus for exact word matches.

Use the **Search files** window (Super+S) or `my-search what you are looking for`.
The model is English; German text works poorly. PDFs are read with `pdftotext`
(the first 30 pages), office files (`.odt`, `.ods`, `.odp`, `.docx`, `.xlsx`,
`.pptx`) by unzipping their XML; like text files, at most 30 sections of a
file go into the index. PDFs that are only scanned pictures are found by
name.

### Bluetooth

BlueZ's `bluetoothd` runs as root. The Bluetooth window talks to it over the
system D-Bus (`org.bluez`: adapters, devices, Pair, Connect), like
`bluetoothctl` in a terminal does; members of `netdev` may
(`/etc/dbus-1/system.d/my-bluetooth.conf`). While pairing, the window is
bluetoothd's *agent*: bluetoothd asks it "does the device show 123456?" or
"which PIN?", and it asks you. Paired devices are *trusted*, so they
connect by themselves later; pairings are kept in `/var/lib/bluetooth`.

Sound: PipeWire's Bluetooth part makes a connected headphone a sound
output. `my-bluetooth --watch` (started at login) sees it connect and makes
it the default output (`/usr/lib/my-distro/sound bluetooth`, wpctl);
PipeWire moves the programs that are playing there. (Until 0.9.6
bluez-alsa did this with lines in `~/.asoundrc`.)

### Sound

PipeWire (the sound server), WirePlumber (its session manager: finds the
sound cards and Bluetooth headphones, remembers volumes and the chosen
output) and pipewire-pulse start in every session
(`/usr/lib/my-distro/autostart`), with their socket in the session folder
`/run/user/UID` that `my-login` makes. pipewire-alsa makes PipeWire ALSA's
`default`, so ALSA programs (mpv, aplay, SDL games, eSpeak) play through
it; PulseAudio programs talk to pipewire-pulse. The taskbar's speaker uses
ALSA's `default` mixer, which is the default output's volume. The Sound
window (`my-sound`) and `my-bluetooth` ask PipeWire through
`/usr/lib/my-distro/sound` (pw-dump, wpctl, pw-metadata). WirePlumber needs
Lua 5.4 and the image has LuaJIT (mpv), which Buildroot can't have
together with Lua: `desktop/package/my-wireplumber` builds WirePlumber
with its own static Lua (`desktop/package/my-lua54`).

Screen recordings (`my-record`) take the sound the PC plays through ALSA's
`default` (FFmpeg's ALSA input, which pipewire-alsa serves) with
`PIPEWIRE_ALSA='{ stream.capture.sink=true }'`: PipeWire then connects the
capture stream to the monitor of the default output instead of the
microphone. With the microphone mixed in (`--sound both`) FFmpeg opens a
second ALSA stream, `pipewire:NODE=N` with the default microphone's
`object.serial` (from `wpctl inspect @DEFAULT_AUDIO_SOURCE@`): WirePlumber
links a target given by serial without looking at `stream.capture.sink`, so
the two streams in one process get different sources; `amix` mixes them.
Without a running PipeWire the video is recorded without sound, and without
a microphone `both` records only the PC sound.

**Intel laptops with a sound DSP (SOF, 1.15.0).** In most laptops from
about 2020 (Tiger Lake, Alder Lake, Meteor Lake, Lunar Lake, Panther Lake
and some older Ice Lake, Jasper Lake and Comet Lake) the digital
microphones, often the speakers and the headset too, are not on plain HD
Audio but behind the chipset's audio DSP, which needs firmware: Sound Open
Firmware (SOF). The image has what it takes (the drivers are modules, so a
PC without such a DSP loads none of them):

- Kernel (`desktop/linux-gui.fragment`): SOF for PCI (`snd-sof-pci`, one
  `snd-sof-pci-intel-*` per chipset generation, with SoundWire and HD Audio
  codec support), the SoundWire bus (`soundwire-intel`, the Realtek RT711,
  RT712, RT722 ... and Cirrus CS42L43 codec drivers) and the machine
  drivers that tie the DSP, the microphone (`snd-soc-dmic`) and the codec
  together: `snd-soc-skl_hda_dsp` (HD Audio codec and DMIC, the most
  common), `snd-soc-sof-sdw` (SoundWire), and the I2S ones for RT5682,
  CS42L42, ES8336, NAU8825 and RT1308/CS35L41 amplifiers. SOF for Skylake
  and Kaby Lake is off (the kernel marks it developers-only).
- Firmware (`desktop/package/my-sof-firmware`): release v2026.09.2 of
  thesofproject/sof-bin: `/lib/firmware/intel/sof`, `sof-ipc4`,
  `sof-ipc4-lib`, `sof-tplg`, `sof-ipc4-tplg` (xz-compressed like all
  firmware, without the debug-log dictionaries, `.ldc`). Buildroot's
  linux-firmware has no Intel SOF.
- ALSA's UCM profiles (`desktop/package/my-alsa-ucm-conf`, alsa-ucm-conf
  1.2.16.1, `/usr/share/alsa/ucm2`). alsa-lib's UCM support was already on
  (PipeWire selects it); PipeWire's ALSA monitor, and so WirePlumber, reads
  the profiles to name the microphone, speaker and headset of a card and to
  switch between them. Without them a SOF card has no usable microphone.

Together they add about 20 MB to the image (firmware ~16 MB, UCM ~4 MB,
the modules a few MB more; the ISO's compression makes it less).

The kernel's `snd_intel_dspcfg` decides which driver takes a laptop: the
DSP driver (SOF) when the ACPI tables list digital microphones (DMIC) or
SoundWire codecs, otherwise `snd_hda_intel` as before, so PCs without those
(and QEMU's sound card) stay as they were. You can force one with
`snd_intel_dspcfg.dsp_driver=1` (HD Audio) or `=3` (SOF) on the kernel
command line. If a laptop shows no sound card or only "Dummy Output",
`dmesg | grep -i sof` tells which firmware or topology file it could not
find (a very new laptop may need a newer sof-bin than this image has).

**AMD laptops' microphones (ACP, 1.19.0).** From Ryzen 4000 (Renoir) on,
the built-in digital microphones of most AMD laptops are on the chipset's
audio coprocessor (ACP), while speakers and headset stay on HD Audio. The
image has the drivers (modules, `desktop/linux-gui.fragment`; udev loads the
one for the PC's ACP): Renoir/Cezanne, Yellow Carp/Rembrandt (Ryzen
6000/7035), Phoenix/Hawk Point and Strix (ACP 6.3 and 7.x), with their
machine drivers for the microphones, the SoundWire ones (Realtek codecs) and
the legacy I2S ones (RT5682, NAU8825, ES8336). Raphael gets its ACP driver,
which only saves power. These need no firmware. The UCM profiles above
(`acp`, `acp6x`, `acp63`, `acp-pdm-mach`, `amd-soundwire`) put the digital
microphone and the HD Audio card together; it is the default microphone, and
a headset's takes over while it is plugged in (from WirePlumber's and UCM's
rules; not tried on a real card. An HD Audio microphone input that can't
tell whether something is plugged in would stay the default; the Sound
window switches). On Yellow Carp/Rembrandt and Ryzen 7035
the kernel only sets up the microphone of laptops it lists by name (or whose
BIOS announces it).

Sound Open Firmware on AMD is left out: only Chromebooks, the Steam Deck and
some ACP 7 BIOS settings ask for it, and neither linux-firmware nor sof-bin
has its firmware. Also left out: the Steam Deck's (Van Gogh) and older
Chromebooks' drivers.

**Speaker amplifiers (1.19.0).** Many ASUS, Lenovo and HP laptops (AMD and
Intel) drive their speakers through separate amplifiers next to the HD Audio
codec: Cirrus CS35L41/CS35L5x and TI TAS2781/TAS2563, on I2C or SPI. The
image has their drivers and `serial-multi-instantiate`, AMD's SPI controller
(`spi-amd`), and their firmware and tunings from linux-firmware
(`desktop/external.mk`: `cirrus/`, `ti/audio/`, plus `realtek/rt1320`). The
AMD drivers add about 1 MB and this firmware about 4 MB to the image. A
laptop model without a tuning file in linux-firmware may stay quiet.

### Printing

`cupsd` listens on `localhost:631` and its socket only, so the firewall
stays closed. The Printers window uses CUPS's tools: `lpinfo -v` finds
printers (USB, and in the network through Avahi/mDNS: the firewall lets in
only those multicast answers, and Avahi announces nothing), `lpadmin -m
everywhere` sets up a driverless printer (CUPS asks the printer what it
can do), `lpinfo --device-id … -m` finds a Gutenprint or HPLIP driver for
an older USB one. Members of `lpadmin` may change printers. The *PDF*
printer is `/usr/lib/cups/backend/my-pdf`: it saves the PDF that CUPS made
into the folder `PDF` of whoever printed.

### Backup

`my-backup backup /media/STICK` makes
`/media/STICK/my-backup/COMPUTER-USER/2026-11-07_183000/home`, a copy of
your home folder. rsync's `--link-dest` hard-links every file that didn't
change to the previous backup's copy, so each backup is complete, but only
changes take room. A backup is finished when its `done` file is there;
`my-backup list` and `my-backup restore DISK NAME` (copies it back; files
made later stay). With `--settings` (as root; the window asks for the
password and runs it through `my-admin`) the settings that system updates
keep go to `system/` too. FAT and exFAT can't hold hard links or
permissions: there each backup is a full copy (format the stick as ext4
in *Disks* for incremental backups; ext4 sticks made there belong to you).

### Screen reader

`my-reader` (Super+Alt+S, or Settings, *Accessibility*) speaks with eSpeak
in the session's language:

- the title of the window that comes to the front (every program: the
  window manager names it in `_NET_ACTIVE_WINDOW`)
- in GTK programs, what gets the keyboard focus: buttons, check boxes
  (ticked or not), text fields with their text (never passwords), sliders
  with their value, list rows, tabs and menu items, and each letter you
  type; (1.11.0) the text at the caret as it moves (*Reading text at the
  caret* below); (1.12.0) announcements: alerts a program shows inside a
  window (AT-SPI's `object:announcement`, e.g. the Settings app's warning
  that the keyboard couldn't be reserved). GTK programs tell the
  accessibility bus (AT-SPI, at-spi2-core)
  about it; my-reader listens there (`libatspi`). That covers the file
  manager, the web browser's window and all of my-distro's own windows.
- the highlighted entry of the Start menu (the taskbar is not GTK: it puts
  the entry into the root window's `_MY_READER_TEXT`)
- (1.4.0) what programs write in a terminal, while it is the active window.
  xterm knows nothing about the accessibility bus, so while the reader runs,
  `/usr/bin/xterm` (a wrapper; the real one is `/usr/libexec/xterm`) runs
  the program through `my-term` (`panel/my-term.c`): it passes everything
  through unchanged and sends the output, without escape sequences, to the
  reader (`my-reader.say` in `XDG_RUNTIME_DIR`). Typed letters come back as
  the terminal's echo; a password prompt doesn't echo. Full-screen programs
  (nano, htop, less: the terminal's alternate screen) are not read as they
  draw; (1.5.0) after a key, once their screen is quiet, `my-term` says what
  the key changed: the line the cursor went to, the letters typed or
  deleted, or else the line that got highlighted (reverse video or a
  background colour: htop's or a menu's selected row). `my-term` keeps a
  copy of the screen (a small VT100 emulator) for that and for the review
  keys (1.5.0), which it keeps from the program:

  | Keys | Says |
  |---|---|
  | Ctrl+Shift+Up / Down | the line above / below (the review line; blank lines: "blank") |
  | Ctrl+Shift+End | the cursor's line (the review line goes there) |
  | Ctrl+Shift+Home | the whole screen |
  | Ctrl+Shift+Page Up | the last output again |

  (1.13.0) On a command line (the shell's line editing, on the normal
  screen) `my-term` reads the caret like the reader does in text fields
  (see "Reading text at the caret" below): once the
  shell's echo is quiet, it reads its copy of the screen, so what is said
  is what is really there, and the echo itself (the shell's redraw) isn't
  read:

  | Keys | Says |
  |---|---|
  | Left / Right, Ctrl+B / F | the character now at the cursor ("space") |
  | Home / End, Ctrl+A / E | the character at the cursor ("blank" past the end) |
  | Ctrl+Left / Right, Alt+Left / Right, Alt+B / F | the word moved over |
  | Backspace | the character it deleted |
  | Delete | the character now at the cursor |
  | Up / Down, Ctrl+P / N | the command line from the history, once, without the prompt ("blank": an empty one) |

  If the cursor didn't move and nothing changed (a password prompt doesn't
  echo; Left at the start of the line) nothing is said. A key held down is
  read once, when it stops. Typed letters are said as before, once, as
  the echo.

  (1.14.0) `my-term` always knows where the prompt ends: in xterm the
  desktop's shell (`/etc/profile.d/prompt.sh`) marks its prompt with the
  invisible semantic prompt sequences (OSC 133: `A` before the prompt, `B`
  after it, `D;status` before the next one; wrapped in `\[ \]`, so BusyBox's
  line editing doesn't count them as visible), and the command line starts
  where `B` arrives (it follows scrolling). Before, `my-term` guessed it (the
  cursor once quiet after Enter or Ctrl+C), and after Ctrl+L it forgot it:
  Up / Down then read the whole row, prompt and all. Now they read only the
  command, also after Ctrl+L and with a prompt of several lines. The markers
  are never said and not in the review keys' screen; xterm ignores them. Only
  in xterm (not on the Linux console, which isn't known to skip unknown
  escape sequences). A shell without markers, or a `PS1` of the user's own,
  is read as before.

  (1.15.0) The markers also come with a prompt of the user's own: BusyBox
  ash reads `ENV` (`/usr/lib/my-distro/prompt-marks.sh`, set by
  `prompt.sh` unless `ENV` is set already) as an interactive shell starts,
  after `~/.profile`, and puts them around a `PS1` set there or inherited
  without them. bash (a package) puts them back before each prompt, like
  the shell integration of VS Code or WezTerm
  (`/usr/lib/my-distro/prompt-marks.bash`, from `prompt.sh` in login shells
  and from `/etc/bash.bashrc` in the others: bash is built to read it, as
  Debian's is): its `PROMPT_COMMAND` runs after the user's own commands
  there (kept, as a string or bash 5.1's array, and moved back to the end
  when the user's own are appended after it), so a `PS1` set in
  `~/.bashrc` or anew before each prompt by a prompt program gets them too.
  zsh (a package) does the same from `/etc/zshrc` (`precmd_functions`); a
  `PS1` it inherits in bash's notation (`\u@\h`, shown as it is before)
  becomes the desktop's prompt in zsh's. A `PS1` that has them is left as
  it is, so nothing is doubled.

  (1.16.0) Fewer prompts without them. bash: a `PROMPT_COMMAND` set
  without keeping what it had (`PROMPT_COMMAND=cmd`, in `~/.bashrc` or at
  the prompt) gets ours back from a DEBUG trap (it runs before each
  command, also the first one `PROMPT_COMMAND` runs; it keeps `$?` and
  `$_`; a DEBUG trap the user sets later, e.g. bash-preexec's in
  `~/.bashrc`, replaces it). BusyBox ash: an `ENV` of the user's own that was set
  before the login shell started is kept in `MY_USER_ENV` and read from
  ours first. And where there are none (a `PS1` set at the prompt in ash,
  which has no `PROMPT_COMMAND`; an `ENV` set in `~/.profile`; another
  shell) `my-term` finds the prompt itself: a shell waiting for a command
  line has its line editing on, so the terminal is out of canonical mode
  (`ICANON` off, which `my-term` sees on its pseudo-terminal). When that
  starts, and after Enter as before, the cursor once quiet is where the
  command line starts, and the prompt's last line up to there is kept:
  after Ctrl+L the row of the command line that begins with it is the
  prompt again, so Up / Down read only the command there too. Of the
  Software app's shells only bash and zsh are offered (no fish, mksh or
  dash); fish 4 writes the marks itself.

  (1.17.0) A prompt that changes as the shell draws it again (the time in
  it, zsh's `reset-prompt`) is found after Ctrl+L too: the shell puts the
  cursor as far into the command line as it was before the key, so the
  command line starts that far before the cursor (if what is in between is
  what was there before); else the prompt kept is looked for, where digits
  may be other digits and the cells that differed between earlier prompts
  of the same width anything. In a shell without line editing (dash) the
  cursor once quiet counts only once the program in the foreground waits
  for a line (it is blocked reading the terminal: `/proc/PID/syscall`, which
  `my-term` may read for the programs it started), not while a command is
  still busy. bash: a DEBUG trap the user sets (bash-preexec in
  `~/.bashrc`, or at the prompt) no longer drops ours: before the next
  prompt ours is put in front of it (the user's runs as before, with the
  command's `$?` and `$_`; `trap -p DEBUG` shows both), and a DEBUG trap
  taken away gets ours back.

  (1.19.0) A prompt whose width changed as it was drawn again is found also
  if the shell put the cursor somewhere else in the command line (by the
  command line itself), or changed the command line with it: by the prompt
  kept with numbers of any length (9:59, 10:00), or by what the prompts seen
  so far had in common at their start and end (another folder between
  them). A shell without line editing that runs as another user (dash under
  `su`) is found waiting too: `my-term` asks the pseudo-terminal, not the
  program. A waiting reader holds the terminal's read lock in the kernel, so
  a read of 0 bytes that must not wait fails then; nothing typed is taken,
  no root helper is needed. bash puts the markers in itself once all of
  `PROMPT_COMMAND` has run (`desktop/patches/bash/0002`, only where
  `prompt-marks.bash` was read; no command runs for it, so `$?` and DEBUG
  traps don't notice), so the first prompt after a `PROMPT_COMMAND` that
  drops ours and sets `PS1` itself has them, also with a DEBUG trap of the
  user's.

  (1.16.0) Clicks are read in xterm's scrollback too. `my-term` keeps the
  lines that scroll off the top as xterm does (`saveLines` of them; when
  the window gets smaller or larger they move between screen and
  scrollback as in xterm) and follows which of them xterm shows: the
  reader tells it the wheel (5 lines, with Ctrl half a screen; not while
  the program takes the mouse), Shift+Page Up / Down in the active xterm
  (half a screen) and clicks on xterm's scroll bar (the left and right
  button a line per text row down to the pointer forward and back, the
  middle one jumps); any output takes xterm back to the bottom (its
  `scrollTtyOutput`; with `scrollKey` a key too), `ESC [3J` and Alt+middle
  click clear the scrollback. The cells are right beside a scroll bar
  (`-sb`, on the left by default, or on the right: the reader finds it as
  a narrow child window and sends where it is) and with any border (the
  `internalBorder` resource when the window's size agrees, else what the
  size leaves, for `-b`). The right button extends the selection as
  xterm does (the end nearer the pointer goes there, by characters, words
  or lines like the selection) and says what is selected then; a Ctrl
  click (xterm's menus) isn't read. A double click's word follows xterm's
  character classes, changed by its `charClass` resource. The reader
  reads xterm's resources (`internalBorder`, `saveLines`,
  `scrollTtyOutput`, `scrollKey`, `multiClickTime`, `charClass`) from what
  xrdb loaded, for the xterm's name, and sends them to `my-term` before
  each press.

  (1.17.0) xterm's command line counts over xrdb: `my-term` reads it from
  `/proc` (its parent, the xterm): `-sl`, `-cc`, `-b`, `-mc`, `-si` / `+si`,
  `-sk` / `+sk` and `-xrm` for those resources (`-name` and `-class` were
  followed already: the reader looks the resources up by the window's
  name). xterm itself is asked (DECRQM) whether scrollTtyOutput and
  scrollKey are on, as `my-term` starts and after a Ctrl click (xterm's
  menus can turn them on and off); after a menu also which screen it shows
  ("Show Alternate Screen") and where its cursor is: at the top while the
  copy has it elsewhere, xterm was reset ("Do Full Reset", "Reset and Clear
  Saved Lines"), the copy is cleared and lines saved before aren't read
  (they may be gone). The answers come as typed text and are taken out, the
  program never sees them. With scrollTtyOutput off, output while scrolled
  back leaves xterm as many lines back as it was (the lines move on under
  it, as xterm does), which is followed now. The scrollback has no limit
  of its own any more (it was 4096 lines): as many lines as `saveLines`,
  kept without their trailing blanks. A resize while a full-screen
  program runs moves lines between the scrollback and the screen shown as
  xterm does (its rows go to the scrollback too; the normal screen behind
  loses its top rows). A triple click selects the whole line, over all
  the rows it wraps on, and a double click's word goes on over a wrap, as
  in xterm (`cutToBeginningOfLine`, on by default): `my-term` keeps which
  rows wrapped (written on past the last column), so a full row followed
  by a new line isn't joined to the next one.

  (1.19.0) The image's xterm (`desktop/patches/xterm`) now says itself what
  `my-term` had to work out or ask: how many lines it is scrolled back (by
  whatever: the wheel, a key, dragging the scroll bar), "Do Soft Reset", "Do
  Full Reset" (the lines saved before are read on) and "Reset and Clear
  Saved Lines" from its menu, "Show Alternate Screen" (what the last
  full-screen program left there is read) and "Enable Alternate Screen
  Switching", however long the menu was open. It does so over a pair of
  connected sockets it makes for the `/usr/bin/my-term` it starts (its
  number is in `MY_TERM_CHANNEL`; `my-term` takes only one its own parent
  made, takes it out of the environment and closes it to the shell), so
  nothing that runs in the terminal can write to it or read it, and no
  escape sequence reaches it. Each reset comes with how much of the output
  xterm had shown by then, so output that was on its way isn't lost from
  the copy. With another xterm `my-term` works as before (1.17.0).

  (1.15.0) A click in the terminal reads the line clicked, as a click in a
  text does in other programs; a drag, a double click (a word) or a triple
  click (the line) what it selected ("beta selected", "space selected":
  only blanks), once the button is let go. A single or double click is
  read after xterm's double-click time (250 ms), so a double click says
  only the word and a triple click only the line. The review line goes to the line clicked (Ctrl+Shift+Up / Down go
  on from there). It is only read: the shell's cursor doesn't move (a click
  doesn't move it in xterm either). `my-term` has no connection to the X
  server; the reader, which sees every mouse button (XInput 2 raw events),
  writes where the pointer is in the window under it to `my-term`'s fifo
  (`my-term.WINDOWID` in `XDG_RUNTIME_DIR`), and `my-term` finds the cell
  from xterm's cell size (the window size in pixels xterm gives the
  program with the rows and columns) and its border. A program that takes
  the mouse itself (mouse tracking: mc, htop with the mouse) gets the click
  as before and it isn't read, unless Shift is held (then xterm selects).

Windows that run as root (Users and system, Disks, the Software app's
installer) are read too (1.3.0): while the reader runs, `my-admin` lets
them talk to the accessibility bus (at-spi2 lets root in), which it
otherwise switches off (`NO_AT_BRIDGE`).

The login and lock screens are no GTK programs and take the keyboard, so
they speak themselves (1.3.0, `login/speech.h`): the field that has the
keyboard, the letters typed into the user name (never the password's) and
their messages ("Wrong password"). The lock screen does it while your
reader is on. The login screen does it while
`/var/lib/my-distro/login-reader` exists: Super+Alt+S there switches it on
and off, and it comes on by itself after a user with the reader on logs
out. No sound server runs before login, so it plays straight on the sound
card (ALSA's `sysdefault`).

It is not Orca (which needs Python bindings Buildroot doesn't have). In
Chromium (1.6.0) Tab moves through a page's links and fields and the reader
says each one; (1.7.0) it also reads the page's text and says a page's
title when it has loaded. While Chromium is the active window (and the
reader is in browse mode, see below), the page is a list of lines:
paragraphs, headings, list items, table cells, with the links and fields in
them read in their place:

| Keys | Says |
|---|---|
| Ctrl+Shift+Up / Down | the line above / below |
| Ctrl+Shift+End | the reading line again |
| Ctrl+Shift+Home | everything from the reading line on; any key stops it |
| Ctrl+Shift+H | (1.8.0) the next heading, with its level ("Prices, heading, level 2") |
| Ctrl+Shift+L | the next link (it gets the keyboard focus: Enter follows it) |
| Ctrl+Shift+F | the next form field: text field, button, check box, list, slider (it gets the focus) |
| Ctrl+Shift+S | the next landmark ("section": navigation, main, banner, a named region...) and its first line |
| Ctrl+Shift+X | the next table: its size and caption, and its first cell |
| Ctrl+Shift+K | (1.9.0) the next list: its size and its first line ("List, 3 items. Apples") |
| Ctrl+Shift+E | (1.9.0) the next image: its name (the alt text) and "image" |
| Ctrl+Shift+1 ... 6 | (1.9.0) the next heading of that level |
| Ctrl+Alt+Shift+H / L / F / S / X | the previous heading / link / form field / landmark / table |
| Ctrl+Alt+Shift+K / E / 1 ... 6 | (1.9.0) the previous list / image / heading of that level |
| Ctrl+Shift+F7 | (1.9.0) the list of the page's headings or links (see below) |
| Ctrl+Alt+Shift+Left / Right / Up / Down | in a table, the cell left / right / above / below; with the column's header when the column changes, the row's header when the row changes |
| Ctrl+Shift+Space | (1.10.0) browse mode / focus mode ("Browse mode", "Focus mode", see below) |

Tab or a click moves the reading line there; a new page starts at its top
(the jump keys then start before its first line). A jump moves the reading
line to what it went to, so Ctrl+Shift+Down goes on from there; at the end
it says "No next heading" (and so on) and the reading line stays. The
reading line coming into a table says the table's size first; at a table's
edge the cell keys say "End of row", "Bottom of column" and so on. The keys
are Ctrl+Shift plus a letter, like the others, with Alt added for going
back; none of them is one of Chromium's (it has Ctrl+Shift+T, N, W, Q, B, I,
J, O, M, A, R, C, D, G, P, V, Z, Delete, Tab) or Openbox's
(Ctrl+Alt+arrows, Shift+Alt+arrows). Until 1.9.0 the letters also worked
while a text field had the focus, the arrows and the reading keys only
outside one; (1.10.0) they all work in browse mode and none in focus mode
(see below). (1.9.0) The letters for lists and images:
G and I are Chromium's, L is the links', Ctrl+Shift+U is the Unicode input
of text fields (GTK, IBus) and Y is where Z is on a German keyboard, so
lists are K and images E. Chromium has no Ctrl+Shift+digit (its tabs are
Ctrl+1...9); with a German keyboard Ctrl+Shift+1 is still the 1 key.
Ctrl+Shift+F7 is like NVDA's elements list (NVDA+F7); Chromium has only F7
(caret browsing), and Ctrl+Alt+F7 switches to a text console, so the list
has no Alt key.

**Browse mode and focus mode** (1.10.0), like NVDA's: in browse mode (the
start) the keys above are the reader's, in a text field too; in focus mode
all keys go to the page (a text field, a web app with keys of its own) and
the reader only says what gets the focus and what you type. Ctrl+Shift+Space
switches between them ("Browse mode", "Focus mode"). Focus mode comes by
itself when the focus goes into a text field or a combo box (Tab, a click),
and browse mode comes back when the focus leaves it; "Focus mode" or "Browse
mode" is said before what got the focus. A field you jump to with
Ctrl+Shift+F stays in browse mode (Ctrl+Shift+F goes on to the next field;
typing letters still goes into it, Ctrl+Shift+Space switches). Focus mode
chosen with the key stays until the key again, a page that loads or another
window. (1.11.0) A Chromium window that comes to the front (Alt+Tab, another
window closed) goes by the same rule: the reader asks it where its focus
is, and a text field there brings focus mode, anything else browse mode if
focus mode had come by itself. Until 1.10.0 that came only with a focus
event, which Chromium sends before the window is the active one or not at
all, so after another window and back it could be in browse mode in a text
field. "Focus mode" or "Browse mode" is said only if the mode changes,
after the window's title and before what has the focus ("Edit page -
Chromium. Focus mode. Notes, entry, ..."). In Chromium's own text fields (the address bar) the reader's keys
are left out too, without a word. Chromium has no Ctrl+Shift+Space, nor
GTK's text fields or Openbox (Super+Space is the Start menu); IBus uses
Super+Space (old versions Ctrl+Space). The key is the reader's in both
modes.

**Reading text at the caret** (1.11.0): in a text field that has the
focus (GTK's text fields and text views, Chromium's fields in focus mode,
its address bar) the reader says what the caret moved to or over, by the
key that moved it, like NVDA:

| Keys | Says |
|---|---|
| Left / Right | the character at the caret ("space"; "blank" at the end of a line or of the text) |
| Ctrl+Left / Right | the word moved over |
| Up / Down, Page Up / Down | the line ("blank": an empty line) |
| Ctrl+Up / Down | the paragraph |
| Home / End | the character at the caret (NVDA does the same) |
| Ctrl+Home / End | the line |
| Shift with any of them, Ctrl+A | what got selected or unselected ("c selected", "d unselected") |
| Backspace | the character (or the selection) it deleted |
| Delete | the character now at the caret |
| (1.12.0) a click | the line it put the caret on |
| a drag, a double click, Shift+click | what got selected, once the button is let go |
| (1.13.0) the program itself: a page's script, Find next (F3, Ctrl+G), Ctrl+Z / Ctrl+Y, any key that neither moves the caret nor edits | the line it put the caret on, or what it selected ("abc selected", all of it) |
| (1.14.0) a Find bar: the focus in its field, the match selected in another text of the window (a letter typed, Enter for the next match) | the letter, then the line of the match (in a page: its paragraph, and the reading line goes there) |
| (1.15.0) a key in a field the program fills anew (its whole text deleted and inserted again) | what changed, as for typing: the letter, what Backspace deleted |
| (1.15.0) in a terminal: a click / a drag, a double or triple click | the line clicked / what got selected (`my-term`, see above) |
| (1.16.0) in a terminal: the right button; a click in the scrollback | what is selected then; the line xterm shows there |

A click that also gives the text the focus says only the focus (the field
and its text, as before), not the line once more; what it selected, if
anything, is said too. The reader sees the keys and the mouse buttons
through XInput 2's raw events (the program gets them as always); of a key
and a click, the later one counts. Moves that come close together (a key
held down) are read once, when they stop. A caret moved by typing (each
letter is said as before, once), Backspace, Delete, Enter, Tab, Escape,
Ctrl+V or Ctrl+X is not read (1.11.0 didn't read a click either; 1.12.0
not a move of the program's). (1.13.0) A move with no key or click just
before (0.7 s), or with a command key, is the program's: read once its
moves have been still for 0.4 s, so a program that changes its text again
and again is read once, when it stops. It is not read when the focus moved
less than a second before (the focus is said, with its text), when only a
selection went away, and, without a command key, when the caret only went
along with text the program inserted or deleted: text inserted before the
caret or right at it (a log appended to at the end where the caret is, a
text put in anew), or deleted before it, carries the caret; only a caret
that lands elsewhere has jumped and is read. What gets selected just as it
is inserted (a completion) is not read either. Find next by a key in the
text is read that way, and (1.14.0) the match a Find bar selects while
it keeps the focus in its own field (below; 1.13.0 didn't read it). Nothing is
read in password fields, in browse mode on a page (the reading line is the
reader's own there, the keys above are Chromium's and move only its caret),
for Up / Down in spin buttons and combo boxes (their value or entry is
said), and in terminals: xterm isn't on the accessibility bus, `my-term`
says what a key changed and (1.13.0) reads the caret on a shell's command
line the same way from its copy of the screen (see above).

(1.14.0) A Find bar that keeps the focus in its own field (a text field of
one line: GTK's entries, Chromium's Ctrl+F bar)
and selects the match in another text of the same window (a text view, a
page) has the match read, like NVDA and Orca do: the letter
typed is said as before, then, once the other text's caret and selection
have been still for 0.4 s, the line the match is on (the start of what is
selected, else the caret), once. Only after a key in the field (not when
the program moves that text by itself); not again when the next letter
only makes the same match longer (its start stays: "g", "Pears are
green", "r"); Enter (or F3, Ctrl+G) for the next match reads that one's
line each time; no match, nothing more (what the program says about it,
if it is a label that changes, is read as before); not when that text
only went along with text the program put into it (System logs' search,
which shows only the lines found, puts in the lines that differ (1.14.0:
the whole text anew): nothing is read there); not when the other text is a field of one line, a password
field or a terminal, nor when the focus left the field before the moves
stopped (Escape: the focus is said). In Chromium's own Find bar the match
is in the page: Chromium names the paragraph it went to (not where in it),
so the paragraph is read, the reader's reading line goes there
(Ctrl+Shift+Down goes on after it), and the next letter typed doesn't read
the same paragraph again (Enter does). After Escape closes the bar the page has the
focus (browse mode) and the reading line stays at the match read last.
A page's own search field that selects in a text area of the page is read
only as its letters: Chromium reports nothing for a selection in a text
area that hasn't the focus. The image has no GTK editor with a
Find bar of its own (the text editors are nano and Neovim in xterm), so
GTK's case is any GTK program's that works so.

(1.15.0) **A field the program fills anew.** Some programs put the whole
text of a field in again after each key (a filter that tidies what is
typed, a page's script that sets the field's value): AT-SPI then reports
all of the old text deleted and all of the new text inserted, and before
1.15.0 the letter typed wasn't said (only an insert of up to 2
characters is) and Backspace said the whole old text. Now, when right
after a key the focused field (not a password field) reports its text
deleted at its start and, within 80 ms, inserted again there, and the new
text is now all of the field's, the reader compares the two: if they have
most of their text in common (at least half of the longer one, at its
start and end), what changed is said as for typing: the 1 or 2 letters
typed, what Backspace deleted, the character Delete brought to the caret,
nothing for a longer paste. Otherwise (a text put in for another) both are
read as before. The caret is read as usual (a key that types doesn't read
it). A delete at the start of a field after a key waits those 80 ms
before Backspace's character is said. Texts longer than 5000 characters
are left as they are. System logs' search field never did this (it keeps
its text; what changed with each letter was the list below it, which it
put in whole, 2 MB at most, and which now changes only where it differs);
nothing of that list is read, as before.

(1.9.0) Ctrl+Shift+F7 opens a list of the page's headings, each with its
level; Left and Right switch to the list of its links and back. The reader
speaks it; it starts at the last heading or link at or before the reading
line. (1.10.0) It is also shown in a small window (`my-reader-list`,
`settings/my-reader-list.c`: my-reader itself has no toolkit), which
follows the entry picked and never takes the keyboard (the keys below are
the reader's while the list is open, the others stay Chromium's). With the
mouse: a click picks an entry (the reader says it), a double click or *Go
there* goes there like Enter, *Close* or the window's close button closes
the list like Escape. The window is not on the accessibility bus, so its
entries aren't said twice:

| Keys (while the list is open) | Does |
|---|---|
| Up / Down | the entry above / below ("Prices, heading, level 2, 3 of 7"); "Top of list", "Bottom of list" at the ends |
| Home / End | the first / last entry |
| Left / Right | the list of headings / links |
| Enter | goes there like a jump: the reading line moves there, a link gets the keyboard focus, so the next Enter follows it |
| Escape | closes the list ("List closed") |

The other keys stay Chromium's. Moving the focus in the page (Tab, a
click), another window, a page that loads or a reading key close it too.

Chromium tells AT-SPI what is on its pages only when it was started so
(`--force-renderer-accessibility`, which the `chromium` starter adds while
the reader runs). So when you switch the reader on while Chromium is open,
the reader restarts it, and its tabs come back (`--restore-last-session`).
(1.9.0) A Chromium in a sandbox (Web browser (sandbox), or one with
[permissions](#permissions)) too: it comes back in the same sandbox, with
the same permissions. Until 1.8.0 it wasn't restarted, and even opened
again by hand its pages stayed silent: the starter in the sandbox couldn't
see the reader (the sandbox has its own `/run` and PIDs), nor reach the
accessibility bus (its socket is in `$XDG_RUNTIME_DIR/at-spi`). While the
reader runs, `my-run` now puts that socket into its sandboxes and tells the
starter (`MY_READER_RUNS=1`), and marks each sandbox in bubblewrap's
command line (`--setenv MY_RUN_SANDBOX permissions`, or my-sandbox's
options); the reader looks for the mark in the sandboxed Chromium's parent
processes and starts it again through `/usr/bin/chromium` (the guard and
`my-run`, so your permissions put it back in its sandbox) or through
`my-sandbox` with the same options. The page's window names its PID inside
the sandbox (`_NET_WM_PID`); the reader matches it with `NSpid` in
`/proc/PID/status`. Only a sandbox without the mark (one that isn't
my-run's) still isn't restarted; the reader asks you to close it and open
it again. (1.19.0) A Chromium started since the update isn't restarted, so its
form text stays: see the end of this part.

Other programs in such a sandbox had the same trouble until 1.9.0: a
sandbox made before the reader ran lacks the accessibility bus' socket, so
its program stays silent (GTK connects only when it starts). (1.10.0) The
reader restarts those too, back in the same sandbox, and says so
("Restarting mousepad for the screen reader"): through `my-run` with the
program's command line (a guarded program by its guard's path, so your
permissions put it back), or through `my-sandbox` with the sandbox's
options. Only GTK programs (GTK 3 or 4 or at-spi in `/proc/PID/maps`; a
guarded program's maps can't be read by its user, so `my-guard` lists the
guarded programs that name those libraries in
`/var/lib/my-guard/accessible`), only the sandbox's own program, only one
that comes back in the same sandbox (my-run's: a program with a
permissions line of its own name; my-sandbox's: a guarded one), only one
with a window, and no terminals. A program with a "*" in a window title
(the usual sign of unsaved changes, "*Untitled 1 - Mousepad") is left
alone: the reader asks you to save it, close it and open it again. **Other
unsaved work is lost**: a program that doesn't show it in its title is
closed (SIGTERM) and started again without it, like a form in Chromium.
(1.11.0) Qt 5 and 6 programs too (`libQt5Gui`/`libQt6Gui` in
`/proc/PID/maps`; `my-guard` lists guarded ones that name them): Qt talks
to the accessibility bus only with its accessibility switched on, so the
reader starts them again with `QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1` and
`QT_ACCESSIBILITY=1`, and `my-run` sets both in the sandboxes it makes
while the reader runs (1.12.0: the Software app's Pixeltool is such a
program; 1.14.0: and, with Qt 6, its D-Bus Viewer). (1.12.0) `my-run` also
gives them the bus' address
(`AT_SPI_BUS_ADDRESS`): Qt 5 asks the session bus for it and, when it
can't reach that (in a sandbox), gives up before it reads the screen's
`AT_SPI_BUS` as GTK does, so until 1.12.0 no Qt program in a sandbox was
on the bus. And scripts: a script's process is its interpreter
(`/usr/bin/python3 /path/tool`), which `my-run` would have started without
its sandbox (your permissions name the script), so until 1.10.0 it was
left. Now the reader starts the script itself again, if its path is a
full one and its first line (`#!`) names the same interpreter, directly or
through `env`; a guarded script (it runs from an open file,
`/proc/self/fd/N`) by its guard's path, which the reader takes from
bubblewrap's `--argv0`. A GTK or Qt program in Python (PyGObject, PyQt) is
one when the interpreter has their libraries in its maps. One the reader
can't start again (code given with `-c`, `-m`, a relative path, a script
that doesn't name its interpreter) is left, and the reader says so ("tool
runs under an interpreter, which the screen reader can't start again:
close it and open it again ...").
(1.16.0) A relative path (`my-run ./tool`, or one with `..`) is made full
with the folder the process is in (`/proc/PID/cwd`, as its sandbox names
it), and taken only if that is the same file (the same device and inode as
the path from there: not through a link before a `..`, not from a deleted
folder). And the rest comes back as it was: code given with `-c` (`-e`,
`-m`, PHP's `-r`), a script that names another interpreter, a relative path
that isn't the same file are started with the same command line (the code
is in `/proc/PID/cmdline`), the same folder and the same environment
(`/proc/PID/environ`, without what the sandbox put there), with the
permissions of the program the sandbox was made for: `my-run` now names it
in bubblewrap's command line (`--setenv MY_RUN_PROGRAM NAME`) and takes it
back with `my-run --as NAME --cwd FOLDER COMMAND...` (a shell script with a
permissions line that runs `exec python3 -c "..."` comes back in its
sandbox). `--as` gives nothing away: a name without a permissions line
starts the command as it is, which anyone may do anyway. Every restarted
script gets its own environment back, the folder only inside a sandbox
that has it (else the home folder).
(1.16.0) The running program's libraries decide, not what its file names:
`/proc/PID/maps`, which also has the libraries a program opened by a name
it put together itself. A guarded program's maps (and `/proc/PID/fd`) are
root's, so the reader asks `my-power libs PID` (setuid root): only for the
caller's own processes (all user and group ids the caller's: no setuid or
setgid one), read through one open `/proc/PID`, and it prints only library
names from a fixed list ("/libgtk-3.so.0", never folders or addresses) and
"pty" if the process holds a terminal. `my-guard`'s list is what is left
when neither answers. Which toolkits talk to the accessibility bus: GTK 3
and 4 and Qt 5 and 6 as before; also EFL (Elementary has a bridge of its
own), Java with java-atk-wrapper and Chromium-based programs such as
Electron (the at-spi bridge is among their libraries), and GTK 2 when its
at-spi module is there (`/usr/lib/gtk-2.0/modules/libatk-bridge.so`:
at-spi2-core builds it and the image has it; GTK 2 itself isn't in the
image, a program may bring its own). GTK 2 loads it only when told, so the
reader's restart and `my-run` (while the reader runs) set
`GTK2_MODULES=gail:atk-bridge`, which GTK 3 and 4 don't read. wxWidgets
draws with GTK there, so it counts as GTK. A program that needs a terminal's
library (VTE, qtermwidget) didn't count until 1.16.0, to keep a terminal's
shell from being ended by a restart; but a program can have VTE without a
terminal open, and a terminal is what holds a terminal's master side
(`/dev/ptmx`). Now such a program counts, and the reader leaves only one
that holds `/dev/ptmx` (or has the library and the reader can't see), and
says so ("A terminal runs in geany: close it when its work is done ...").
Programs drawn with a toolkit that has nothing for a screen reader (SDL:
the Software app's games; FLTK: Dillo; Tk, Motif, Xaw: xcalc; Java without
the wrapper; plain X11; GTK 2 without the module) aren't helped by a
restart: the reader names each one in a sandbox once, when it is switched
on, with its toolkit ("The screen reader can't read dillo (FLTK): drawn
with a toolkit that tells it nothing").
(1.17.0) Such a program outside a sandbox is named too (not my-distro's
own tools such as the panel, which tell the reader what they show
themselves, nor terminals), and a program with a window whose toolkit the
reader doesn't know (none of the libraries above: XCB only, a static
program, one whose libraries can't be read) is named once as one that "may
not be readable". Code that an interpreter read from standard input or from
an open file (`python3 < tool.py`, `python3 /dev/fd/3 3< tool.py`) comes
back too: the descriptor (`/proc/PID/fd/N`) must be a regular file still
there under its name (the same device and inode as that path in the
sandbox), in a place a new sandbox has too (the home folder or the system's
folders, not the sandbox's own `/tmp`); a shell opens it again on the same
descriptor (`/bin/sh -c 'exec "$@" 3<"$0"' FILE python3 /dev/fd/3 ...`),
with the permissions of the sandbox's program as for `-c`. Code from a pipe
(`python3 <(...)`, `cat tool.py | python3`), a terminal or a deleted file is
left and said as before. An interpreter with a permissions line of its own
whose code isn't in its command line comes back this way too (until 1.17.0
it would have come back without its code). Scripts in a my-sandbox sandbox
come back in it: in a guarded program's (my-sandbox hands those to
my-guard-exec) through `my-run --as NAME --sandbox=OPTIONS`, NAME's
permissions with my-sandbox's limits on top, as they were; my-sandbox's own
sandbox now names itself in bubblewrap's command line (`--setenv
MY_RUN_SANDBOX` with its options, `--setenv MY_SANDBOX_PROGRAM NAME`) and
gets the accessibility bus while the reader runs, as my-run's (until 1.17.0
a program that my-sandbox started itself couldn't be read at all), and any
program in it comes back through `my-sandbox --as NAME --cwd FOLDER`
(NAME's home folder in `~/.local/share/my-sandbox`, the same options): a
script with the same command line. A sandbox of my-run's from before 1.16.0,
which doesn't name its program, is taken by the program its bubblewrap was
started with, the way my-run named it (the command after `--chdir`; a Start
menu command's `sh -c` by its first word; a guarded program by `--argv0`).
Electron programs need Chromium's accessibility switch as Chromium does: the
reader finds them by Electron's resources next to their program
(`resources/app.asar`, `default_app.asar`, `electron.asar` or
`resources/app/package.json`; a guarded one, whose program its user can't
see, by `my-guard`'s list, which notes "electron" after its name) and
restarts them with `--force-renderer-accessibility` after the program, in a
sandbox and (like Chromium) outside one, with the session's environment.
One whose title shows unsaved work ("*", or "●" as in VS Code) or that
has a terminal open in it or in a process below it (VS Code's terminals run
in a helper) is left and said, like the others.
(1.19.0) Programs started since the update need no restart any more when the
reader is switched on, so nothing in them is lost, and it doesn't matter
where their code came from (also a pipe, a deleted file, a sandbox's own
`/tmp`): they are on the accessibility bus from their start, reader or not.
The rest above is for what isn't.
- *Sandboxes* always get the bus (`usr/lib/my-distro/a11y-start`, for `my-run`
  and `my-sandbox`), but not all of it: a filter of its own for each sandbox
  (`xdg-dbus-proxy`, with the rules Flatpak has for this bus) lets a program
  only announce itself, answer the reader and learn what it listens to. It
  can't call other programs over the bus (read or press what is in their
  windows), get a name on it or send keys through it, which it could until
  1.18.0 while the reader ran. (The screen, X11, still lets it see and type
  into other windows, as before.) That holds with the reader off too, when a
  sandbox had no bus at all until 1.18.0: what is new then is that a program
  in it can put itself on the bus, ask what a reader listens to (so whether
  one runs) and send events of its own, which a reader would speak. It
  doesn't see the list of programs, their windows, texts or events, can't
  press their buttons or send keys, and hears only the registry's own
  signals. Each filter takes about 0.75 MB of memory of its own and made
  starting a sandbox about 0.1 s slower in a VM without KVM (0.25 instead of
  0.14 s). The filter is a child of the sandbox's
  bubblewrap and ends with it; the bus names the filter's PID, so the reader
  finds a window's program through that bubblewrap. If the filter can't start,
  the sandbox has no bus and its program is restarted or named as before.
- *Qt and GTK 2 programs* outside a sandbox: `session-env` sets
  `QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1` and `GTK2_MODULES=gail:atk-bridge` for
  the whole session (until 1.18.0 a Qt program that was open before the
  reader stayed silent, and wasn't named).
- *Chromium and Electron programs*: with `ACCESSIBILITY_ENABLED=1` (also in
  `session-env` and the sandboxes) their windows are on the bus from the
  start. They describe their pages once a program asks for a window's
  attributes, so the reader does that when it is switched on and when a
  window opens (whatever is made with Chromium: by the toolkit's name on the
  bus). Chromium describes the lines of a wrapped text only for the screen
  reader it knows, a process with the word `orca` in its command line: the
  reader runs as `my-reader orca`, and a sandbox's bubblewrap has the word in
  its options. A program whose pages don't come within about half a minute is
  restarted as before.
- *An Electron program started while the reader runs* gets
  `--force-renderer-accessibility` from `my-run` (the Start menu, a program
  with permissions, a guarded one) and `my-sandbox`. Started another way (a
  terminal, a file manager), it is asked for its pages like Chromium; if it
  isn't on the bus, the reader restarts it with the switch a few seconds
  after its window opened, by the rules above (unsaved work or a terminal in
  it: left, and said). Each program is looked at once, and one that comes
  back without the switch (its own starter drops it) isn't restarted again:
  the reader says that it can't read it.
- A program in a sandbox without `my-run`'s or `my-sandbox`'s mark
  (`my-sandbox`'s own from before 1.17.0, a bubblewrap of your own) or one
  that wouldn't come back in the same sandbox is named: close it and open it
  again.

While
the reader runs, `org.a11y.Status` (IsEnabled) tells programs that a
screen reader is on. Outside terminals and Chromium it has no commands to
read a whole window or move a review cursor. Tab and the arrow keys move
the focus; what gets it is spoken; (1.11.0) in a text field, the text at
the caret as it moves (*Reading text at the caret* above). `MY_READER_LOG=FILE` also writes
everything it says into FILE.

### Sharing

The Sharing window shares one folder of your home folder, read-only or
not, and if you like the printers (CUPS through Samba's `[printers]`),
with the other computers of your network. They log in with your user name
and a separate sharing password (Samba's own, in `/var/lib/samba`). Samba
is a package of the Software app (~60 MB); the window offers to install it.
`/usr/lib/my-distro/sharing` (run through `my-admin`) writes
`/etc/samba/smb.conf` from `/etc/my-distro/sharing`, starts `smbd`
(SMB 2 and 3, port 445 only, no NetBIOS) and adds the port to the
firewall's set `sharing_tcp`, which only lets in addresses of local
networks (`10/8`, `172.16/12`, `192.168/16`, link-local, IPv6 ULA and
link-local). Off by default; `/etc/init.d/S91sharing` starts it at boot
only when it is on. Windows: `\\ADDRESS\FOLDER`; Mac and Linux:
`smb://ADDRESS/FOLDER`.

The other way round, `smb://` addresses open with `my-share` (1.3.0): it is
the handler of `x-scheme-handler/smb` (`/etc/xdg/mimeapps.list`), so links
and `xdg-open smb://...` reach it, and a patch to PCManFM
(`desktop/patches/pcmanfm`) hands an `smb://` or `\\server\share` address
typed into the address bar to it, as there is no gvfs. It takes
`smb://USER@SERVER/SHARE/FOLDER` (the user filled in, the folder opened
after the share is mounted) and opens a share that is mounted already
without asking. (1.12.0) A second patch
(`desktop/patches/pcmanfm/0002-select-a-file.patch`) gives PCManFM
`--select FILE`: FILE's folder opens (a new tab in the last window, or a
new window) and FILE is selected, with the cursor on it, once the folder
has loaded; a running PCManFM gets the option over its socket like the
others. `my-share` uses it for an `smb://` link to a file. Test hook:
`MY_SHARE_OPEN_LOG=FILE` makes `my-share` write the folder it opens to
FILE, and pass PCManFM the hidden `--select-log FILE`, which adds
`selected: PATH` (what the view has selected then).

### Permissions

Your permissions (Settings, *Permissions*) have a line per program that
lacks a permission: `mpv camera=no microphone=yes home=read`. (1.10.0) They
are in `/var/lib/my-distro/permissions/USER`, root's (0644: `my-run` and
`my-guard-exec` read it with your rights), and only `my-perms`
(`login/my-perms.c`, setuid root) changes it: `my-perms tighten` takes the
new list on standard input and saves it only when it takes permissions
away and gives none back (camera and microphone yes > no, the home folder
full > read > downloads > none), `my-perms set` wants your own password
on the first line (root: none, and `--user NAME` for another user). The
Settings app tries `tighten` first and asks for your password only when a
change gives a permission back (a wrong one: nothing changes, the page
shows what is saved). (1.11.0) Guessing is slow: `my-perms` checks one
password of a user at a time (the others wait for it), a wrong one takes
2 seconds, and after the Nth wrong one in a row no password of that user
is checked for 2^N seconds (2, 4, 8, 16, 32, then 60 at most): `my-perms`
then ends with exit code 4 ("too many wrong passwords: try again in N s";
exit code 2 stays "wrong password"), and the Settings app says to wait up
to a minute. The right password starts again from 0. The count is root's
(`/var/lib/my-distro/perms-fail/USER`, the folder 0700); a try counts as
wrong before the password is checked, so killing `my-perms` during a check
gains nothing, and a count's file that makes no sense counts as 0 and a
wait never lasts more than a minute from now, so no one is locked out for
good. Taking permissions away (`tighten`) and root are never counted nor
held up; a program running as you can make you wait up to a minute this
way, though. While the Settings app's password dialog is shown it grabs
the keyboard (X11): other programs' windows get no key events then (see
[Limitations](#limitations) for what that doesn't stop). Right after a
keyboard shortcut another program may hold the keyboard for a moment, so
it keeps trying; after 2 seconds without it the dialog says so, and you
can type all the same or cancel. (1.12.0) The warning is an alert: the
screen reader says it when it shows up (an AT-SPI announcement), the focus
stays in the password field.

(1.14.0) **The password on a screen of its own.** The Settings app no
longer asks for the password in its window: it runs `my-perms ask` with
the new list, and `my-perms` (as root) works out what that gives back,
compared with the saved list, and shows it on a password screen
(`my-perms-prompt`, `login/my-perms-prompt.c`): an X server of its own
(display :20) on a console of its own (12, or the first free one), like
the login screen. The screen changes to it and back by itself. It reads
"Give permissions back", a line per permission (`mpv: the camera`, `mpv:
the whole home folder`), who asked (the program that started `my-perms`,
normally `/usr/bin/my-settings`) and the password field. The password goes
from there to `my-perms` (root to root), which checks it as `my-perms set`
does (the same count of wrong passwords and waits): a wrong one can be
typed again on the screen, the right one saves the list and the screen
ends; if the saved list changed meanwhile so that the new one would give
back something else than shown, nothing is saved. Escape or *Cancel*
cancels, and so do 2 minutes without a key or a click (until 1.18.0 also
leaving the console, Ctrl+Alt+F7; 1.19.0: it can't be left, see
below); the console of the session comes back in every
case, also when the password screen crashes (its X server ends with it,
and `my-perms` checks the console once more). Why this is safer: only the
X server of the console that is shown reads the keyboard and the mouse
(Xorg closes its input devices when its console goes to the back), so the
session's X server gets no keys while the password is typed, and its
programs can't see them in any way: XInput 2 raw events, `XQueryKeymap`
and RECORD all belong to one X server. Nothing of the session can reach
the password screen's X server: it wants a cookie only root can read, and
it runs in a mount and network namespace of its own (its own `/tmp`, its
own abstract socket names, so no program can take its name first and
stand in between). `my-perms ask` becomes root altogether (the user's
programs can't stop it, read it or change its limits any more) and leaves
the user's control group (they could freeze it). The screen uses its own
colors (dark, or the high-contrast ones with a high-contrast theme), not
your theme's (a program could change your settings to hide the text), the
size of text from Settings (Display) and the screen's pixel density and
your language. (1.15.0) The keyboard layout is your session's: the screen
asks your session's X server (`setxkbmap -query`, as you, 3 seconds at
most) and gives its rules, model, layout, variant and options to its own X
server (an InputClass section read after `/etc/X11/xorg.conf.d`, so every
keyboard gets it); without one (no session found, too slow, odd names) it
is the system's, as on the login screen, and options that would take away
Ctrl+Alt+F1..F12 (`srvrkeys:`) are left out. The password takes any
character the layout types, as UTF-8, with AltGr, dead keys and Compose
(Xlib's own input method, no input method server): ä ö ü ß € on the
German layout, so the same password as on the login screen and the lock
and in the dialog below (`login/utf8-keys.h`, shared with them).
Control characters are left out, Backspace takes away a whole
character, the field shows a dot per character, 254 bytes at most. Until
1.14.0 it had the system's layout and took plain ASCII only. (1.15.0)
(1.16.0) It starts on the
session's current group too: with `de,us` and a key to switch, the screen
asks the session's X server for the group it is on (`XkbGetState`, in the
same 3 seconds as the query, as you; one digit, 0 to 3 and below the number
of layouts, else the first group) and locks it on its own X server
(`XkbLockGroup`, after the keyboard is set up; the session's is never
touched). Keyboards plugged in later are attached to the same core keyboard
and may reset the group, so it is locked again when the X server tells of a
new keyboard (and a second after udevd's events came); a group you switch
to on the screen with the key stays. A program of the session still can't
see what is typed. (1.15.0)
Keyboards and mice plugged in while the screen is shown work too: its X
server finds new devices through udevd's events, which only reach the
network namespace udevd runs in, so until 1.14.0 only the devices there
were when the screen came up worked; now the screen hears them in the
system's network namespace and passes them on unchanged into its own (only
udevd's: from root, with libudev's header). With the screen reader on
(Settings, a running
screen reader, or the login screen's switch) it says what it shows,
"Password" and its messages, never the password's letters (`login/
speech.h`, like the login screen; through your sound server; Super+Alt+S
switches it here); what it says also goes to
`/run/my-login/perms-prompt-speech.log`. The on-screen keyboard works on it
too: its *Keyboard* button, and it comes up by itself when your session
has one open (it runs as a user number of its own, never as root). One
password screen at a time, and the next one 3 seconds after the last
(so a program can't keep it up); `my-perms ask` then says 7 and the
Settings app asks you to try again. Exit codes: 0 saved, 5 the screen is
switched off, 6 cancelled, 7 another one is open, (1.19.0) 8 it can't be
shown. Only when root switched it off (`/etc/my-distro/perms-prompt-off`)
the Settings app asks in its window as in 1.11.0, with a warning in red at
the top that the screen reader says ("The password can't be asked on a
screen of its own now..."); you can cancel there. (1.19.0) When the screen
can't be shown (no free console, its X server or `my-secure-key` doesn't
run) nothing is asked and nothing changes; until 1.18.0 that dialog came
then too, an exception a program could have copied. Until 1.13.0 that
dialog was the only way.

(1.19.0) **Ctrl+Alt+Del: the real screen or a copy.** A program of your
session can't see the password screen, but it can draw a copy of it. So
the real one shows what is given back and then "Press Ctrl+Alt+Del to type
your password"; only after these keys it has a password field. The rule:
**press Ctrl+Alt+Del before you type your password there, every time.** On
the real screen the field appears; on a copy the keys bring up the
system's own screen in front of it, which says that the system is not
asking for a password, and what was shown before: the session of whom, the
login screen or a text console. So it also tells a real login screen from
a copy somebody left running in their session. *Back* (Enter, Escape, or
2 minutes) returns to it; nothing is closed, changed or restarted. The
other ways: Ctrl+Alt+End (when a virtual machine's host keeps Ctrl+Alt+Del
for itself), both mouse buttons held for 3 seconds, or a short press on
the power button (without a keyboard, or if three keys at once are
difficult: the on-screen keyboard's keys don't count, see below). The
screen reader says all of it.

Why a daemon that reads the keyboards: `my-secure-key`
(`login/my-secure-key.c`, started by `S47securekey`) reads
`/dev/input/event*` itself, also of keyboards plugged in later. The other
candidates are weaker: a key binding (openbox) or a key grab lives in the
session's X server, where any program can change the keyboard map, hold
the keyboard or be first; the kernel's own handling of Ctrl+Alt+Del is off
while an X server is shown; its SAK key kills what runs on the console,
and with it your work. Raw key codes come before all of that: `setxkbmap`,
keyboard grabs and shortcuts don't matter, and keys made by a program
(XTEST, so the on-screen keyboard's too) never get there. `/dev/input` is
for root and the group `input` (nobody is in it) and `/dev/uinput` is
root's, so no program of yours can take a keyboard for itself, change its
key codes or make one. A faked press would only bring up the real screen
anyway. X itself doesn't grab the keyboards either (libinput).

It is no key logger: the kernel hands it only Ctrl, Alt, Del, End, the
power button and the two mouse buttons (`EVIOCSMASK`; a keyboard where
that fails isn't read), it remembers only which of Ctrl, Alt and the
buttons are down, and it logs nothing about keys. The part that reads
runs as a user number of its own with the group `input`, without
capabilities or network, with `/dev/input` as its whole file system and
few system calls (seccomp); it can only say "pressed" to the root part,
which tells the open password screen (over a socket only root can reach)
or starts `my-perms-prompt --key`.

Nothing can get in front of these screens: the console is taken first
(black, before its X server is up) and then switching consoles is locked
(`VT_LOCKSWITCH`) until the screen ends, as a program can press
Ctrl+Alt+F1 with XTEST even while its X server is in the back. So
Ctrl+Alt+F1..F12 do nothing there; use Escape. If the screen hangs or
crashes, it is ended and the consoles are unlocked. The screen itself
(`/dev/dri/card*`, `/dev/fb*`) is root's now
(`etc/udev/rules.d/70-my-screen.rules`): it belonged to the group `video`,
which every user is in, and while a text console was shown a program could
take it over and paint what it liked. 3D graphics (`/dev/dri/renderD*`)
and the webcam are as before. On a text console Ctrl+Alt+Del used to
restart the computer at once, without saving (the kernel's default); now
it brings up the screen there too (`kernel.ctrl-alt-del = 0`).

Until 1.9.0 the list was
`~/.config/my-distro/permissions`, which any program running as you could
change, and so give itself back what you took from it. `my-perms` writes
only what it understood (comments, odd program names and lines that take
nothing are left out). The old file is brought over once: by the update
(`installed-fixups`, as root, for every user that has no list there yet;
only lines `my-perms` would write) and at every login by `my-run --sync`
(through `my-perms tighten`, so it can't give back anything root's list
takes), which then renames it `permissions.old`; it is never read again.
The Start menu starts programs through `my-run`; a program with a line runs
in a bubblewrap sandbox like `my-sandbox`: without `/dev/video*` (camera),
without the sound devices and with only PipeWire's play-only socket
(microphone, see below), and with the home folder read-only, only
`~/Downloads`, or nothing (its own settings then live in
`~/.local/share/my-sandbox/PROGRAM`). Programs without a line start
normally. (1.19.0) Each sandbox has the accessibility bus, so that the
[screen reader](#screen-reader) can read its program, through a filter: the
program can show itself to the reader but not reach other programs over the
bus. (1.9.0 to 1.18.0: the whole bus, while the reader ran.) The screen (X11),
which every sandbox has, does let it see and work other programs' windows.

Other ways to start a program (1.3.0): `my-run --sync` (run by Settings
after each change and at every login) puts a starter for each program of
the file into `~/.local/share/my-run/bin`, which comes first in `PATH`
(`session-env`, `/etc/profile.d/my-run.sh`). So the run dialog, *Open
with*, desktop icons, `xdg-open` and a terminal start it through `my-run`
too. By its full path too (1.5.0): `my-guard` (when the image is built, and
after every Software app install, update or removal) moves each program
of the Start menus (the list Settings shows) into the folder `.my-guard`
next to it and puts a guard in its place, `/usr/bin/mpv` = `exec my-run
/usr/bin/mpv`. 1.7.0: only the group `my-guard` may open `.my-guard` (mode
0710), and nobody is in it; the program itself (0711) may be started but
not read, so not copied either. `my-run` hands the guard to
`/usr/libexec/my-guard-exec` (`login/my-guard-exec.c`, setgid
`my-guard`), which opens the program, gives the group up and starts it
with `/usr/bin/mpv` as its name: as it is, or, if your permissions take
something from it, through `my-run --guarded` in its sandbox, where
bubblewrap puts it at the guard's place (so it finds files next to itself
and in `../share`). Started directly, `/usr/bin/.my-guard/mpv` says
"Permission denied". Programs with set-user-ID are left alone. `my-sandbox`
starts a guarded program the same way, with its own limits on top of your
permissions. System updates move the `.NAME.real` files of 1.5.0 and 1.6.0
into `.my-guard`.

Crash reports of guarded programs (1.9.0): a program its user may not read
is "not dumpable" for the kernel, so its user can't attach a debugger to it
or read its memory through `/proc` (that is what keeps it from being
copied while it runs). Until 1.8.0 that also meant no crash report: with
`fs.suid_dumpable = 0` the kernel dropped its core dump before running the
crash script. Now `fs.suid_dumpable = 2` (`/etc/sysctl.d/50-my-distro.conf`):
the kernel hands such a core dump only to the crash script, as root, over
the pipe of `kernel.core_pattern` (with 2 the kernel writes no core file
where a user could reach it, only to a pipe or a full path, as root), and
the process stays out of its user's reach as before (no ptrace,
the files in `/proc/PID` are root's). The core pattern also passes the dump mode (`%d`).
`/usr/lib/my-distro/crash` writes the report under the program's name (the
kernel calls it by the number of the open file it was started from) when
the program's file is in a `.my-guard` folder of root's, with a gdb
backtrace whose function arguments are left out (`set print frame-arguments
none`: they are values from memory its user may not read), and deletes the
core dump; for other processes like that (set-user-ID, set-group-ID, file
capabilities, a daemon that changed its user) it writes which program,
signal, user and command line, no backtrace, and doesn't keep their core
dump even for gdb. The user never gets a core file: it holds the program's
data and some of its pages (its ELF header, changed pages), which is what
the guard keeps from them. Debugging stays for root: `sudo gdb -p PID`, or
the program started in gdb as root.

Full crash reports for administrators (1.14.0): for a guarded or set-user-ID
process root keeps what the user may not see. `/usr/lib/my-distro/crash`
makes a folder per crash in `/var/crash/root/` (mode 0700, root's; the
script refuses a link or a file in its place and never follows one), named
`NUMBER-DATE-PID.XXXXXX`, with the core dump (`core.xz` or `core.gz`, plain
`core` if there is no room to compress; mode 0600, root) and `report.txt`
(0600): the backtrace of all threads with function arguments and local
variables (gdb `bt full`). The report everyone reads (System logs,
Crashes) stays without arguments, as in 1.9.0, since arguments and locals
can hold what the guarded program does not show its user; it says where
the folder is and that an administrator can open it. Limits: the newest 5
crashes are kept and 200 MB in all (oldest go first; a core dump bigger
than that is not kept, its report is), a core dump is cut at 256 MB, and
none is made with less than 1 GB free disk space (the Crashes report says
"not kept" and why, also when the disk is full). gdb gets 30 seconds, and
for set-user-ID and similar programs only runs when the program file is
root's. To read one as an administrator:
`sudo ls /var/crash/root`, `sudo less /var/crash/root/*/report.txt`, and
for the core dump `sudo xz -dc /var/crash/root/FOLDER/core.xz > /tmp/core`
(`gzip -dc` for `core.gz`), then `sudo gdb PROGRAM /tmp/core` (PROGRAM is
the `program:` line of the report; delete the copy afterwards:
it holds memory the user may not read). If an update
replaced the program while it ran, the old file is gone afterwards: open
the core dump with the version that was running. Normal programs still keep
no core dump.

1.8.0: a guarded script also closes the real programs it starts by their
path, when it names them in a line `# my-guard-also: PATH...` (a `*` stands
for any folder). The web browser's starter `/usr/bin/chromium` names
`/usr/lib/chromium/chromium.bin` and the `chromium.bin` of the Chromium
updates. `my-guard` moves each into `.my-guard` next to its files (the
program 0755: Chromium's own sandbox needs to read its program; nobody can
get into the folder to read it) and leaves a file at its place that nobody
may start, so `/usr/lib/chromium/chromium.bin` says "Permission denied";
`/var/lib/my-guard/closed` lists them. `my-guard-exec` accepts only real
guards (my-guard's mark), opens the closed programs a script names as it
starts the script and hands them over as open files (`MY_GUARD_ALSO`), in
the sandbox too; `/usr/lib/chromium/chromium` starts Chromium from there.
`libmy-guard-exe.so` (`login/my-guard-exe.c`, linked into `chromium.bin`
by `install-tree`) lets Chromium find its files next to its old place
(`/proc/self/exe` without `.my-guard`) and start its zygote and helpers
again. Started any other way (Chromium's own restart, a shortcut),
`/usr/lib/chromium/chromium` goes through `/usr/bin/chromium`, with your
permissions. The Software app closes a Chromium update before it switches
to it; after a system update `my-guard` closes those 1.7.0 installed.

1.12.0: which guarded programs are GTK or Qt programs, for the screen
reader's restart (`/var/lib/my-guard/accessible`; the reader can't read a
guarded program, nor its `/proc/PID/maps`), `my-guard` now works out itself.
`/usr/lib/my-distro/guard-libs` (python3, run as root on system files only)
reads the program's ELF dependencies (`DT_NEEDED`) and follows them through
the image's libraries (looked up in the file's RPATH/RUNPATH, `$ORIGIN`
understood, then `/lib`, `/usr/lib`, `/lib64`, `/usr/lib64`; links are
followed inside the image, which is also the mounted tree while the image is
built or an update installed). It counts a program that reaches `libgtk-3`,
`libgtk-4`, `libQt5Gui`, `libQt6Gui` (or `libatk-bridge-2.0`/`libatspi`) in
that way, the names `maps_talk_at_spi` in `panel/my-reader.c` uses, and not
one that also reaches `libvte` or `libqtermwidget` (a terminal, as there).
A program that names those libraries itself still counts, as before. A
guarded script counts by the programs it names (`# my-guard-also:`, the closed
ones from their place in `.my-guard`) and, as before, by the libraries its text
names. Files that aren't 64-bit little-endian ELF (scripts, 32-bit, cut or
broken files) and libraries that can't be found are skipped. Without python3
`my-guard` uses the old rule only. It runs again after every update (the list
is made anew each time), so no migration is needed. Tested without a VM:
`tests/t_guard_libs.sh`.
(1.16.0) GTK 2 (`libgtk-x11-2.0`) counts too when the image has GTK 2's
at-spi module, by its libraries and by name, and a program that needs a
terminal's library counts now, as a line "PATH terminal" (guard-libs prints
"libgtk-3.so.0 terminal"): the reader starts it again only if it holds no
terminal. The reader goes by this list only when the running program can't
be asked (`my-power libs`, see [Screen reader](#screen-reader)).

Sound without the microphone (1.3.0): PipeWire listens on a third socket,
`pipewire-0-play` (`/usr/share/pipewire/pipewire.conf.d/50-my-play.conf`),
and marks its clients `pipewire.access = "my-play"`, which a client can't
change. `my-run` puts that socket into the sandbox as `pipewire-0`. A
WirePlumber script (`scripts/client/my-play-only.lua`) lets those clients
see only their own nodes and the sinks (PipeWire links two nodes only for a
client that sees both, and activates a link only if a stream's owner sees
the other end), removes any node of theirs that isn't a playback stream,
and never links into one of their nodes (a link into one is removed). They play sound; they can't record the microphone, the speakers or
another program. Programs that speak PulseAudio (none in the image;
Software app packages may) get the same (1.4.0): pipewire-pulse listens on
`pulse/native-play` too (`pipewire-pulse.conf.d/50-my-play.conf`), whose
clients it marks `pipewire.client.access = "my-play"`, and `my-run` puts it
into the sandbox as `pulse/native`. A PulseAudio client could overwrite that
mark with its own property list; a patch to pipewire-pulse
(`desktop/patches/pipewire`) keeps the server's value.

## IDE (LazyVim)

*Code editor* on the desktop or in the Start menu opens LazyVim in a terminal
with the JetBrains Mono Nerd Font (for its icons). Press `Space` and wait to
see all shortcuts; `Space e` file tree, `Space Space` find files,
`Space /` search in files, `Space g s` git status,
`:Lazy` plugins, `:Mason` language servers (needs internet).

How it gets there: Buildroot has no Neovim, so `desktop/package/my-ide`
takes the official prebuilt one (x86-64, glibc, like my-distro). During the
build, that same Neovim runs on the build machine, installs LazyVim's
plugins at the versions in `desktop/lazyvim/lazy-lock.json`, and compiles
the tree-sitter parsers with my-distro's cross-compiler. The plugins and
parsers go to `/usr/share/my-ide` once, read-only, for all users; every new
user's home gets the config (`desktop/lazyvim` = `~/.config/nvim`) and links
to them from `/etc/skel`.

my-distro has no C compiler, so `:TSInstall` for more languages doesn't
work on the running system, and `:Lazy update` can't change the shared
plugins; add languages to `desktop/package/my-ide/parsers.lua` and rebuild.

## System updates

An installed my-distro looks for a new release at every login and every
6 hours. When there is one, the taskbar shows **Update to 0.9** next to the
clock; it opens *System update* (also in the Start menu, and a page of
*Users and system*) with the release notes and an **Install update** button.

What happens (`/usr/bin/my-update`, a Python script):

1. It asks GitHub for the latest release
   (`https://api.github.com/repos/dominicdiesahne/my-distro/releases/latest`,
   set in `/etc/my-distro/update.conf`) and compares its version with
   `/etc/my-distro/version`.
2. It downloads the release's **update package** `my-distro-update.tar.xz`
   (the whole root filesystem), its SHA-256 sum and a **signature** of that
   sum, to `/.my-update` on the system disk.
3. It checks the signature with the public key `/etc/my-distro/update-key.pem`
   (Ed25519, `openssl pkeyutl -verify`), then the sum. A package that was not
   signed with the maintainer's private key is refused, even if someone
   tampers with the download.
4. It unpacks the package and moves the new files into place (renames on the
   same disk, so each file is either the old or the new one, never half).
   It **keeps** `/home`, `/root`, `/var`, users and passwords
   (`/etc/passwd`, `shadow`, `group`), the computer name, the keyboard layout,
   the boot loader, the saved Wi-Fi networks and `update.conf`.
5. It runs `/usr/lib/my-distro/installed-fixups` (same as the installer:
   no "Install to disk" icon; it also adds what a new version needs to the
   session files in the home folders, which updates never replace), and
   you restart.
6. (1.13.0) A file manager that was started before the update (PCManFM draws
   the desktop and keeps running) still runs the old program, so
   `installed-fixups` runs `/usr/lib/my-distro/restart-pcmanfm --all-users`
   as its last step. For each user with such a PCManFM it starts, as that
   user (`su`, in the background), the same script with `--adopt PID` (it
   takes `DISPLAY` and `XAUTHORITY` from that process) and `--wait`. It asks
   `my-windows pcmanfm` (`panel/my-windows.c`: the windows in
   `_NET_CLIENT_LIST` with that `WM_CLASS`; the desktop itself and the taskbar
   don't count; 1.17.0: without a window manager that keeps that list it
   asks the X server itself: the windows on the root window, or inside a
   window manager's frame, with that `WM_CLASS`, shown or kept hidden by a
   window manager (`WM_STATE` normal or iconic); before, such windows
   couldn't be counted) how many windows are open. None: the old PCManFM is ended and
   started again as the autostart does (`my-keepalive pcmanfm --desktop`;
   `my-keepalive` restarts it by itself after a kill, and then it is not
   started twice). Windows open (or the windows can't be counted: no X display): it is left
   alone and looked at again every 2 seconds (1.15.0; it was 20), for at
   most 24 hours (8), so it is restarted within moments of the last window
   closing. Undoing an update does the same.
   Test: `bash tests/t_restart_pcmanfm.sh`.

**Undo an update.** Before a file is replaced, the updater keeps the old
one in `/.my-update/previous` (a hard link, so it costs no time). If
something doesn't work after an update, *System update* shows **Undo last
update (back to 0.9.2)**: it puts the old files back and removes the ones
the update added. If the desktop doesn't start any more, log in as root on
the text console (Ctrl+Alt+F1) and run `my-update rollback`. One step back
is kept, until the next update. This works for updates installed by 0.9.2
or newer (the update *to* 0.9.2 is still done by the old updater).

The **live ISO** can't keep an update (it runs from RAM), so there it only
says that a new ISO is out. Systems before 0.8 have no updater: install the
0.8 ISO once, updates come by themselves after that.

From a terminal: `my-update check --notes`, and as root `my-update install`
or `my-update rollback`.

## Secure Boot

With Secure Boot on, a PC only starts boot loaders signed by Microsoft.
my-distro starts through **shim**, Debian's (signed by Microsoft), with its
MokManager, unchanged from Debian's archive (`desktop/package/my-secureboot`;
the version and SHA-256 sums are in `my-secureboot.hash` and were checked
against Debian's signed package list, see `desktop/secureboot/README`).
shim starts GRUB, and GRUB the kernel, only if they are signed with a key
the PC's owner enrolled once as a *Machine Owner Key* (MOK): my-distro's
Secure Boot key. Its certificate is
`desktop/secureboot/my-distro-secureboot.crt` (also
`EFI/BOOT/my-distro-secureboot.cer` on the ISO and the EFI partition).

**Enrolling the key** (once per PC):

- From the ISO or USB stick with Secure Boot on: shim can't check GRUB yet
  and starts MokManager (a blue screen). Choose *Enroll key from disk*, the
  volume, `EFI/BOOT/my-distro-secureboot.cer`, *Continue*, *Yes*, then
  *Reboot*. From now on it starts.
- From a running my-distro (installed, or the live system with Secure Boot
  off): *Users and system*, *Secure Boot*, *Prepare for Secure Boot…*
  (`my-secureboot prepare`) asks for a one-time password (mokutil
  `--import`). At the next start MokManager asks: *Enroll MOK*,
  *Continue*, *Yes*, the password, *Reboot*. Then switch Secure Boot on in
  the firmware settings. Systems installed before 0.9.7 are switched to
  shim by the same command (the old GRUB stays as
  `EFI/BOOT/grub-before-shim.efi`).

The installer puts shim (`EFI/BOOT/BOOTX64.EFI`), GRUB (`grubx64.efi`, one
file with all its modules: with Secure Boot on GRUB loads nothing else),
MokManager and a `grub.cfg` that says where the boot menu is onto the EFI
partition: the filesystem with this installation's own ID (UUID), so with a
my-distro USB stick or a second installation attached GRUB still starts the
one it was started from (the ISO's `EFI/BOOT/grub.cfg` names the ISO's own
ID in the same way; before 0.9.9 GRUB could take the first disk with a
kernel). GRUB checks the kernel through shim (shim_lock); the initramfs of
encrypted systems is not checked (as on other distributions). Updates bring
the new GRUB and kernel; `installed-fixups` copies them to the EFI partition.
Without Secure Boot everything starts as before (shim doesn't check then).

**Kernel lockdown:** with Secure Boot on, the kernel locks itself down
(integrity mode): only signed kernel modules load (they are signed while
the kernel is built), no `/dev/mem`, no writing to kernel memory, and **no
hibernation**: Linux can't check a memory image that sat on the disk while
the computer was off. *Hibernate* then says so; suspend works.

**The key** stays outside the repository. Make it once:

```bash
make secureboot-key SB_BACKUP=/somewhere/safe   # ~/my-distro-secureboot-key/, plus a copy
make desktop-secureboot                         # make desktop, with GRUB, kernel and fwupd's
                                                # UEFI program signed (osslsigncode)
```

`make desktop` without the key builds the same image unsigned: it starts
with Secure Boot off only.

## Firmware updates

*Users and system*, *Firmware*, *Look for firmware updates* asks the LVFS
(fwupd.org) through fwupd for new firmware of this computer's parts and
lists what can be updated; *Install…* asks first, then installs it
(`/usr/lib/my-distro/firmware`). UEFI firmware (capsules) is written to the
EFI partition and installed while the computer restarts; fwupd's UEFI
program is signed for Secure Boot too. In a terminal: `fwupdmgr
get-devices`, `fwupdmgr refresh`, `fwupdmgr get-updates`, and as root
`fwupdmgr update` (asks too).

## Software

**Software** in the Start menu lists the programs that are not in the image,
by category (Office, Graphics, Internet, Programming, Tools, Games, Sound),
with a search field, a description and the size of each. **Install** asks for
the root password (once, while the window is open), downloads the program
and what it needs, and shows how far it is; **Remove** takes it away again.
Installed programs with a window get an entry in the Start menu (after the
first group); the others run in a terminal (`ruby`, `php`, `ssh`, ...).

On the **live ISO** this works too, but like everything there the programs
are only in RAM: they are gone when it shuts down. On an installed system
they stay.

From a terminal: `my-pkg search pdf`, `my-pkg info vim`, `my-pkg list`
(`--installed`), and as root `my-pkg install vim tmux`, `my-pkg remove vim`,
`my-pkg upgrade`.

| Program | Category | | Program | Category |
|---|---|---|---|---|
| MuPDF (PDF viewer) | Office | | Ruby, PHP, Perl | Programming |
| gnuplot | Office | | jq | Programming |
| feh (image viewer) | Graphics | | tmux, ncdu | Tools |
| ImageMagick | Graphics | | 7-Zip, zip, Bash, Zsh, neofetch | Tools |
| Dillo (web browser) | Internet | | LBreakout2, LTris | Games |
| Lynx, irssi, OpenSSH client | Internet | | Doom (shareware), OpenTyrian, sl | Games |
| Vim | Programming | | Node.js, C compiler (tcc) | Programming |
| Docker | Tools | | Virus scanner (ClamAV) | Tools |
| Samba (sharing) | Internet | | Podman (rootless containers) | Tools |
| Intel video driver (iHD) | Graphics | | Screen magnifier (Pixeltool, Qt) | Graphics |
| D-Bus Viewer (Qt 6, 1.14.0) | Programming | | | |

**Containers:** Docker is for administrators (`sudo docker ...`, an engine
that starts with the computer). **Podman** runs the same images for every
user without root: `podman run --rm docker.io/library/alpine echo hi`. Each
user's images are in `~/.local/share/containers`, on the kernel's overlayfs.
For that every user has 65536 subordinate IDs in `/etc/subuid` and
`/etc/subgid` (`my-subids`, at every start and when a user is added in Users
and system), and shadow's `newuidmap`/`newgidmap` come setuid with the
package. There is no systemd: podman makes its control groups itself
(cgroupfs) and writes events and logs into files
(`/etc/containers/containers.conf.d/`). Limits (`--memory`, `--cpus`,
`--pids-limit`) work for rootless containers too (1.4.0): `my-subids` gives
every user `/sys/fs/cgroup/my-users/UID` with `session` and `containers`,
owned by the user (cgroup v2's delegation), the login screen puts the
desktop session into `session`, and a podman patch
(`desktop/patches/podman`) makes `containers` the default cgroup parent when
podman runs inside the user's group (cgroup v2 moves a process only within
a group its user owns). The text console login (BusyBox `login`) goes there
too (1.5.0): init gives it `LOGIN_PRE_SUID_SCRIPT=/usr/lib/my-distro/login-session`,
which BusyBox runs as root just before it becomes the user, and which moves
the login into `my-users/UID/session`.

**Intel video driver (iHD):** with it, Intel graphics since Broadwell (2014)
decode videos in the graphics chip, also the chips since ~2020 that the
built-in i965 driver doesn't know. libva tries iHD first and falls back to
i965 by itself (`vainfo` shows which one works).

**Screen magnifier (Pixeltool, 1.12.0):** Qt's pixel zooming tool shows the
screen around the mouse pointer enlarged, with the colour under it, and
saves or copies what it shows. It is the Software app's Qt program: Qt 5
(Buildroot's `qt5base`, widgets on X11 through xcb, fonts through
fontconfig, D-Bus with Qt's AT-SPI bridge, no OpenGL) is a package of its
own that it brings along, with the xcb-util libraries; none of it is in the
image, which only got pcre2's 16-bit library (libpcre2-16, about 0.5 MB)
that Qt's core needs (`make packages` must not change the image's packages).
The screen reader reads it like the GTK programs: started in a sandbox
before the reader, it is started again with Qt's accessibility on
(`tests/t_pkg.py` checks that in a VM).

**D-Bus Viewer (1.14.0):** Qt's `qdbusviewer` shows the programs on the
session's message bus and what each offers (objects, methods, properties,
signals); a double click calls a method or reads a property. It is the
Software app's Qt 6 program, so the screen reader's Qt 6 part is tested in
a VM too (`tests/t_pkg.py`: in a sandbox, restarted by the reader, on the
accessibility bus, its Help menu read), not only on the host. Its package
is Buildroot's `qt6tools` (also Qt's command-line tools `qdbus`, `qtdiag`,
`qtplugininfo`; not its Pixeltool, `/usr/bin/pixeltool` is Qt 5's); Qt 6
(`qt6base`: widgets on X11 through xcb, fontconfig, HarfBuzz, D-Bus with
the AT-SPI bridge, XML, no OpenGL) is a package of its own, with libb2,
double-conversion and xcb-util-cursor, and the xcb-util libraries of the Qt
5 packages: about 11 MB to download and 42 MB installed (Qt 6 is 10 MB and
41 MB of it). The image is unchanged. Qt 5 and Qt 6 can be installed
together: their files are apart (`libQt5*`, `/usr/lib/qt/plugins` against
`libQt6*`, `/usr/lib/qt6/plugins`). Buildroot builds only one Qt in a
configuration, so `make packages` builds the Qt 6 programs in a second
round (`desktop/packages-qt6.fragment`, below).

### How it works

Every release carries, next to the update package, a **package list**
`my-pkg-index.json` (name, version, description, category, size, the
packages it needs and the SHA-256 sum of its file), its signature
`my-pkg-index.json.sig`, and one `pkg-NAME-VERSION.tar.xz` per package.
The list is signed with the same key as the update (Ed25519): `my-pkg`
checks it with `/etc/my-distro/update-key.pem` and every download against
the sum in the list, so only packages made by the maintainer get installed.
Where it looks is in `/etc/my-distro/pkg.conf` (the release of the installed
version). Packages are built for one version of the system and the list
says which; `my-pkg` refuses a list for another version.

- **Installing** unpacks the package into `/` and writes down every file in
  `/var/lib/my-pkg/NAME.list` (and its version in `NAME.info`). It refuses
  to replace a file of the system (`/usr/share/my-distro/base-files.gz`, made
  when the image is built), of another package, or any file that is just
  there. The packages it needs come first.
- **Removing** deletes exactly the listed files. If another installed program
  needs it, it says so and stops (the Software app asks to remove both).
  Libraries go with the last program that needs them.
- **System updates** replace the system but keep `/var`, so the list of your
  programs stays. Right after the update, `my-update` runs `my-pkg
  after-update`, which installs your programs again from the new version's
  list; without internet it tries again at the next start
  (`/etc/init.d/S49packages`). *Undo last update* does the same backwards.
- **Factory reset** removes all of them (`my-pkg remove --all`) before it
  resets `/var`.

### Chromium updates (1.7.0)

Chromium is part of the image, so the live system has a browser without
internet. When Debian fixes Chromium, the package list of your release can
bring the newer build, with no new ISO: the Software app then shows
**Chromium update available: VERSION (now VERSION)** with **Update
Chromium** (also part of **Update all**); in a terminal `my-pkg chromium`,
and as root `my-pkg install chromium`. The update goes into
`/usr/lib/chromium-update/VERSION` next to the image's Chromium; it is
checked (signed list, SHA-256, and `chromium.bin --version` must answer),
and only then the link `/usr/lib/chromium-update/current` is switched to it
in one step, so an interrupted download or install leaves the Chromium you
had, and the version before stays until the next update.
`/usr/lib/chromium/chromium` (a small starter) runs the update only when
it was installed for the running version of my-distro; permissions and the
screen reader work as before (1.8.0: its `chromium.bin` is closed like the
image's before the switch, see [Permissions](#permissions)). **Remove** goes back to the image's
Chromium. After a system update it is installed again for the new version,
or removed when the new image's Chromium is as new. On the live system it
stays in RAM (about 300 MB).

**The taskbar tells you (1.8.0).** `my-update watch` (started at every
login, the same loop and schedule as the system update check,
`check_every_hours` in `/etc/my-distro/update.conf`) also runs
`my-pkg chromium --refresh --notify`: it downloads the signed package list
and writes `~/.cache/my-distro/chromium` (`available = VERSION`, empty when
there is nothing newer). The taskbar then shows **Chromium update available:
VERSION** next to the system update button; a click opens the Software app
with its **Update Chromium** button (it asks for the administrator password
through `my-admin`, as for every install there). Offline, the last saved
list is used.

**Automatic updates (1.8.0, off by default).** The Software app has the box
**Install Chromium updates automatically** (administrator password once;
in a terminal, as root: `my-pkg auto-chromium on|off|status`). It sets
`auto_chromium = yes` in `/etc/my-distro/pkg.conf` and adds two lines to
root's crontab (`/etc/cron/crontabs/root`): `my-pkg chromium-auto` every
`check_every_hours` hours and three minutes after every start. Root's
`chromium-auto` downloads the list and, when there is a newer Chromium,
installs it the usual checked way, then notes the version in
`/var/lib/my-pkg/chromium-auto`; `my-update watch` (it looks every five
minutes at what is saved) then says **Chromium VERSION is installed:
Restart Chromium to use it** once. Switching it off removes the two lines.
Nothing happens while it is off, and nothing is installed when the list
offers no newer Chromium.

Publishing one for a release (as the maintainer):

```bash
make chromium-update CHROMIUM_FOR=1.7.0   # newest Debian 13 Chromium; stops if it isn't newer
make release-packages PKG_OUT=out/chromium-1.7.0/packages   # signs the list
gh release upload v1.7.0 out/chromium-1.7.0/packages/pkg-chromium-*.tar.xz
gh release upload v1.7.0 out/chromium-1.7.0/packages/my-pkg-index.json \
    out/chromium-1.7.0/packages/my-pkg-index.json.sig --clobber   # the list last
```

`make chromium-update` downloads that release's update package and list
and checks their signatures, picks the newest Chromium of Debian 13 (trixie
and trixie-security on snapshot.debian.org, `CHROMIUM_SNAPSHOT=` for a
fixed date) and the libraries the image lacks, builds
`pkg-chromium-VERSION.tar.xz` (`desktop/make-packages.py chromium`, the
same `install-tree` as the image's) and adds it to the list. Running `make
packages` for that release again drops it: run `chromium-update` again
afterwards.

### Building the packages

```bash
make desktop            # the image first (its update package lists its files)
make packages           # out/packages/: the .tar.xz files and the list
make release-packages   # signs the list (same key as release-files)
```

`make packages` builds the programs of `desktop/packages.fragment` on top of
the image's configuration in the same Buildroot tree, so they use exactly
the image's libraries. Buildroot records which package installed which file
(`build/packages-file-list.txt`) and what each package needs (`make
show-info`); `desktop/make-packages.py` packs each package's files that are
not in the image into its own `.tar.xz` and turns needs on other extra
packages into dependencies; files get the modes of Buildroot's permission
tables (e.g. setuid), which it otherwise only sets in images. Then the tree
is put back to the image's packages, so the next `make desktop` doesn't
include them. The first run takes about an hour; `make packages PKG_JOBS=4`
uses fewer compilers at once if the build machine runs out of memory.

(1.14.0) In two rounds: Buildroot builds Qt 5 or Qt 6, never both in one
configuration (its Qt 6 menu needs Qt 5 off). So the Qt 6 programs are in
`desktop/packages-qt6.fragment`: after the first round (`packages.fragment`)
is cut and taken out of the tree, the second is built the same way on the
image's configuration and `make-packages.py cut ... add` adds its packages
to the same list. A package both rounds bring (a library like xcb-util-wm)
is packed once, from the first round; a file that a package of the other
round has stops `make packages` (my-pkg could not install both).
Afterwards `make-packages.py check-catalog` checks that every catalog
program and every dependency is in the list. Qt 6 adds about 45 minutes to
the first run (the build machine's and the target's Qt 6).

Upload everything in `out/packages/` to the same GitHub release as the
update package. To test without a release: `cd out/packages && python3 -m
http.server`, and in the VM put `url = http://10.0.2.2:8000/` into
`/etc/my-distro/pkg.conf`.

### Adding a program to the catalog

1. Find it in Buildroot (`make -C ~/my-distro-build/buildroot-*
   O=~/my-distro-build/desktop-out menuconfig`, `/` searches) and add its
   `BR2_PACKAGE_...=y` line to `desktop/packages.fragment` (a Qt 6 program:
   to `desktop/packages-qt6.fragment`).
2. Give it an entry in `desktop/packages.catalog`: title, category,
   description, and for a Start menu entry the command (`run`), `terminal =
   yes` for terminal programs, an icon. Libraries it needs need no entry.
3. `make packages`. It stops if the program would change an option of a
   package that is in the image (that package would not be rebuilt): put that
   option into `desktop/buildroot.fragment` instead and run `make desktop`
   first.

## Project layout

| Path | What it is |
|---|---|
| `Makefile` | `make desktop` (ISO and update package), `make release-files` (signature), `make packages` / `make release-packages` (Software app), `make run-iso`; `make` / `make run` for the minimal version |
| `init/init.c` | PID 1 |
| `login/` | Login screen `my-login`, screen lock `my-lock` with `my-checkpass`, lid switch `my-lidd`, `my-power` (reboot, power off, suspend, brightness, eject USB sticks for normal users; (1.16.0) `libs PID`: the toolkit libraries one of the caller's own programs loaded, for the screen reader), `my-admin` (root password check for Users and system, Disks, Backup and the Software app), `my-vpnctl` (the VPN window's root part), `my-wificert` (the Wi-Fi window's: certificate files), `my-perms` (app permissions, 1.10.0), `my-perms-prompt` (their password screen, 1.14.0), `my-secure-key` (Ctrl+Alt+Del for it, 1.19.0) |
| `settings/my-bluetooth.c`, `my-printers.c`, `my-disks.c`, `my-backup-gui.c` | The Bluetooth, Printers (and Scan), Disks and Backup windows |
| `desktop/overlay/usr/lib/my-distro/disk-tool`, `usr/bin/my-backup` | What Disks does as root (format, fsck); the backup command |
| `panel/my-zoom.c`, `panel/my-speak.c`, `desktop/overlay/usr/bin/my-keyboard` | Magnifier, read aloud, on-screen keyboard |
| `panel/my-windows.c`, `desktop/overlay/usr/lib/my-distro/restart-pcmanfm` | (1.13.0) Counts the windows of a program (1.17.0: also without a window manager's list); restarts an old idle PCManFM after an update |
| `desktop/overlay/etc/cups/`, `usr/lib/cups/backend/my-pdf`, `etc/init.d/S81cupsd`, `S41bluealsa` | Printing settings, the PDF printer, start scripts |
| `desktop/overlay/usr/lib/my-distro/vpn` | Connects and disconnects a WireGuard or OpenVPN VPN, reconnects it after a network change (run by `my-vpnctl` and the DHCP hook) |
| `desktop/overlay/usr/lib/my-distro/vpn-dhcp` | udhcpc's script for a tap VPN: the lease's address and DNS, no default route |
| `desktop/overlay/usr/sbin/my-reset`, `etc/init.d/S00reset`, `desktop/post-fakeroot.sh` | Factory reset, and the factory copy it puts back |
| `desktop/overlay/usr/bin/my-record`, `my-camera` | Screen recording, webcam |
| `desktop/overlay/usr/sbin/my-install` | Installer (shell script) |
| `desktop/overlay/usr/lib/my-distro/luks-token`, `desktop/package/libfido2`, `libcbor` | (1.19.0) The key of another Linux's encrypted volume from the TPM chip (systemd, Clevis; speaks to `/dev/tpmrm0` itself) or a FIDO2 security key (through libfido2), for the installer |
| `desktop/overlay/usr/sbin/my-mkinitramfs`, `usr/lib/my-distro/initramfs-init` | Start-up system of encrypted installations |
| `desktop/overlay/usr/sbin/my-console-keymap`, `etc/init.d/S01keymap`, `usr/share/my-distro/keymaps/` | (1.16.0) The system's keyboard layout on the text consoles, in Unicode (at the start and when it changes; the passphrase prompt's; 1.17.0: Shift+AltGr, Caps Lock and its light, `--initramfs`); (1.17.0) `my-login` runs it with a session's layout while the session runs |
| `desktop/overlay/etc/udev/rules.d/60-my-capslock.rules` | (1.17.0) The Caps Lock light of keyboards plugged in later follows the console's Caps Lock |
| `desktop/overlay/usr/lib/my-distro/crash`, `etc/sysctl.d/50-my-distro.conf` | Crash reports, kernel settings (hardening) |
| `desktop/overlay/usr/bin/my-sandbox`, `my-hibernate`, `my-switch-user` | Sandbox, hibernate, switch user |
| `desktop/overlay/etc/init.d/S03audit`, `S50crond`, `etc/audit/` | Audit log, scheduled tasks |
| `desktop/overlay/usr/lib/my-distro/session-env`, `second-login` | The session's language and proxy; the second login screen for Switch user |
| `desktop/overlay/usr/lib/my-distro/login-screen`, `login/xauth-file.h` | (1.18.0) An X server with `my-login` and a cookie of its own: `my-login --new-auth :N` writes `/run/my-login/xauth-N` (root's, 0600), Xorg gets `-auth` it; a new X server (and cookie) for every session on :0; `my-login` gives the session the cookie in `~/.Xauthority` (the user's, 0600, 1.19.0: its other entries kept, under xauth's lock; `/run/user/UID/Xauthority` if the home folder can't be written) and sets `XAUTHORITY`; (1.19.0) `my-login --wait-vt 7` waits with the next one until console 7 is in front; `my-run` and `my-sandbox` put it in the sandbox's `/tmp`, `in-session` and `my-admin` pass it on |
| `po/*.po`, `po/my-distro.pot`, `settings/i18n.h`, `desktop/package/my-locale` | The translations (German, French, Spanish, Italian, Polish, Romanian, Turkish), their template, and how the programs find them |
| `desktop/overlay/usr/bin/my-update` | System updates (Python), settings in `desktop/overlay/etc/my-distro/update.conf`, public key `update-key.pem` |
| `desktop/overlay/usr/bin/my-pkg`, `settings/my-software.c` | Package manager and the Software app; `settings/my-pick-file.c` asks for a file for Start menu entries like the PDF viewer |
| `desktop/overlay/usr/lib/my-distro/mydistro.py` | What `my-update` and `my-pkg` share: downloads, versions, the signature check |
| `desktop/packages.fragment`, `desktop/packages-qt6.fragment`, `desktop/packages.catalog`, `desktop/make-packages.py` | The programs `make packages` builds (1.14.0: the Qt 6 ones in a second round), how the Software app shows them, and how they are cut out of the build |
| `settings/my-sound.c`, `desktop/overlay/usr/lib/my-distro/sound` | The Sound window and what it asks PipeWire |
| `settings/my-sharing.c`, `desktop/overlay/usr/lib/my-distro/sharing`, `etc/init.d/S91sharing` | Sharing (Samba) |
| `panel/my-reader.c` | Screen reader ((1.16.0) tells my-term every button, the wheel, Shift+Page Up / Down, xterm's scroll bar and resources) |
| `panel/my-reader-caret.h` | (1.11.0) What the screen reader reads as the caret moves, by key (1.12.0: or click; 1.13.0: or the program itself; (1.16.0) what it tells my-term about xterm; tested on the host) |
| `panel/my-term.c` | Terminals for the screen reader (runs the program, hands its output to my-reader; 1.13.0: reads the caret on a command line; 1.14.0: where it starts, from the shell's prompt markers; 1.15.0: the line clicked, what a drag selected; 1.16.0: the prompt found without markers (line editing on), clicks in the scrollback, beside a scroll bar, any border, the right button, charClass; 1.17.0: a prompt that changed, dash's prompt, xterm's command line and menus, no scrollback limit, a resize on the alternate screen, triple clicks over wrapped rows; 1.19.0: what xterm says itself, another user's dash, prompts of another width) |
| `desktop/patches/xterm/` | (1.19.0) xterm tells the my-term it starts how far it is scrolled back and what its menus did (resets, the alternate screen), over a socket of their own |
| `desktop/overlay/etc/profile.d/prompt.sh`, `desktop/overlay/usr/lib/my-distro/prompt-marks.sh`, `prompt-marks.bash`, `desktop/overlay/etc/bash.bashrc`, `desktop/overlay/etc/zshrc`, `desktop/patches/bash/` | The prompt and its markers for my-term (1.14.0); (1.15.0) put back around a prompt of the user's own in ash (`ENV`), bash (`PROMPT_COMMAND`; bash built to read `/etc/bash.bashrc`) and zsh (`precmd`); (1.16.0) bash's DEBUG trap for a `PROMPT_COMMAND` that drops ours, ash reading an `ENV` of the user's own (`MY_USER_ENV`); (1.19.0) bash puts them in itself after `PROMPT_COMMAND` |
| `settings/my-reader-list.c` | (1.10.0) The window that shows the screen reader's list of headings or links |
| `desktop/overlay/usr/lib/my-distro/xterm-wrapper` | `/usr/bin/xterm`: runs the program through my-term while the reader runs |
| `desktop/overlay/usr/lib/my-distro/find-servers` | The file servers of the network (mDNS, WS-Discovery, NetBIOS) for Network share; the background search of big networks (1.16.0: up to /8, in /16 pieces; 1.17.0: likely addresses first, bigger than /8 when switched on) |
| `desktop/overlay/usr/lib/my-distro/list-shares` | A server's shared folders for Network share (SMB 2.1, NTLMv2; 1.16.0: SMB 1 for servers that speak nothing newer, `--probe`; 1.17.0: signed SMB 1 messages) |
| `desktop/package/my-chromium/` | Chromium from Debian 13: the download list (`debs.mk`, `update-debs.py` picks the packages), the `chromium` starter, `chromium-launcher` (image or update, 1.7.0), `install-tree` |
| `desktop/package/my-sof-firmware/`, `my-alsa-ucm-conf/` | Intel SOF audio firmware and topologies (sof-bin), ALSA's UCM profiles (1.15.0) |
| `login/my-guard-exec.c` | Starts the programs behind my-guard's guards (setgid `my-guard`): their folder is closed to everyone else |
| `login/my-guard-exe.c` | `libmy-guard-exe.so` (1.8.0): a program my-guard closed (`chromium.bin`) finds its files next to its old place and starts itself again |
| `desktop/overlay/usr/sbin/my-guard` | Guards at the Start menu programs' paths, so their permissions apply by full path too |
| `desktop/overlay/usr/lib/my-distro/guard-libs` | (1.12.0) A program's ELF dependencies through the image's libraries: GTK or Qt among them? (for my-guard's `accessible` list; 1.16.0: GTK 2 with its at-spi module, a terminal's library marked) |
| `desktop/overlay/usr/lib/my-distro/login-session` | Puts the text console login into the user's control group |
| `desktop/patches/pipewire`, `desktop/patches/podman` | Play-only PulseAudio clients keep their mark; rootless containers in the user's control group |
| `desktop/overlay/usr/lib/my-distro/a11y-start` | (1.19.0) For `my-run` and `my-sandbox`: the accessibility bus in every sandbox through a filter (`xdg-dbus-proxy`), Chromium's accessibility switch for Electron programs while the screen reader runs |
| `desktop/overlay/usr/bin/my-run` | Starts programs with their permissions; `--sync` makes their starters in `~/.local/share/my-run/bin`; (1.16.0) `--as NAME [--cwd DIR]` with another program's permissions (the screen reader's restart of a script given as code) |
| `login/my-perms.c` | Changes the app permissions (1.10.0, setuid root): taking away freely, giving back with the user's password ((1.11.0) one check at a time, growing waits after wrong ones; (1.14.0) `ask`: the password on a screen of its own) |
| `login/my-perms-prompt.c` | (1.14.0) The permissions' password screen: an X server of its own on another console, started by `my-perms ask` as root; shows what is given back, speaks, on-screen keyboard; (1.15.0) the session's keyboard layout, UTF-8 passwords, devices plugged in; (1.16.0) the session's current group; (1.19.0) no password before Ctrl+Alt+Del, `--key`: the system's own screen when none is asked for |
| `login/my-secure-key.c`, `desktop/overlay/etc/init.d/S47securekey` | (1.19.0) Ctrl+Alt+Del, read from the keyboards themselves (a reader without rights, a root part that tells the password screen or starts one) |
| `desktop/overlay/etc/udev/rules.d/70-my-screen.rules` | (1.19.0) Only root may take over the screen (`/dev/dri/card*`, `/dev/fb*`) |
| `desktop/overlay/usr/share/wireplumber/scripts/client/my-play-only.lua` | Programs without the microphone may only play sound (clients of `pipewire-0-play`) |
| `desktop/patches/pcmanfm/` | PCManFM: `smb://` in the address bar goes to `my-share`; (1.12.0) `--select FILE` opens a folder with a file selected |
| `login/speech.h` | Speech of the login and lock screens for the screen reader |
| `login/xkb-layouts.h` | (1.16.0) A user's keyboard layout for the login screen: how `my-login` writes it down (`/var/lib/my-distro/layouts/NAME`) and reads it back (names checked, no `srvrkeys:`), the `setxkbmap` arguments; (1.17.0) the session's layout for the text consoles (one of the setup's only; 1.19.0: with its variant), (1.19.0) which session's: the one in front |
| `login/utf8-keys.h` | (1.15.0) Passwords typed as UTF-8 on the login screen, the screen lock and the permissions' password screen: Xlib's input method, whole characters, a dot each |
| `desktop/overlay/usr/sbin/my-secureboot`, `desktop/package/my-secureboot`, `desktop/secureboot/` | Secure Boot: enrolling the key, shim, the certificate, GRUB's SBAT |
| `desktop/overlay/usr/lib/my-distro/firmware`, `esp-mount` | Firmware updates (fwupd); mounting the EFI partition |
| `desktop/package/my-wireplumber`, `my-lua54`, `tinycc`, `osslsigncode` | WirePlumber with its own Lua, the C compiler package, the signing tool |
| `tests/` | QEMU tests (live system, installer, packages, Secure Boot, two disks, updates), host tests, and pretend servers for them (`wsd_fake.py`, `nbns_fake.py`, 1.16.0: `smb1_fake.py`), 1.19.0: a pretend security key (`fido2_fake.py`) |
| `desktop/grub-efi-embedded.cfg`, `grub-iso-efi.cfg`, `grub-bios-iso.cfg` | GRUB's built-in configs (UEFI, the ISO's BIOS one) and the ISO's `EFI/BOOT/grub.cfg` |
| `desktop/overlay/etc/my-distro/version` | The version number (the welcome text and `my-update` read it) |
| `panel/` | Taskbar `my-panel` (with volume and battery), `my-screenshot`, `my-clipd` (keeps copied text) |
| `settings/my-notifyd.c`, `settings/my-notify.c` | Notifications: the daemon that shows them, and the command that sends one |
| `desktop/overlay/usr/lib/my-distro/automount` | Opens USB sticks and SD cards (started by a udev rule) |
| `desktop/overlay/usr/lib/my-distro/autostart` | The desktop's own parts at login (users' autostart runs it first) |
| `desktop/overlay/usr/bin/my-keepalive` | Starts a crashed program again (taskbar, daemons, login screen) |
| `desktop/overlay/etc/init.d/S20zram`, `S46power` | Compressed swap, lid switch |
| `desktop/overlay/etc/init.d/S35firewall`, `S45sound`, `S48time` | Firewall, sound start values, time sync |
| `desktop/busybox.fragment` | BusyBox options on top of Buildroot's (ntpd; 1.15.0: `unshare`, for the installer's chroot without network) |
| `desktop/lazyvim/`, `desktop/package/my-ide/` | The IDE: LazyVim config, and how Neovim and the plugins get into the image |
| `settings/` | Settings app, Clock app, setup / Users and system (`my-setup`), Wi-Fi (`my-wifi`), VPN (`my-vpn`) and log viewer (`my-logs`) windows, and `settings.c` / `dial.c` that the taskbar and login screen share with them |
| `history/` | `my-historyd`, `my-undo`, the File history window |
| `search/` | `my-indexd`, `my-search`, the Search files window |
| `desktop/buildroot.fragment` | Packages and settings on top of Buildroot's `qemu_x86_64_defconfig` |
| `desktop/linux-gui.fragment` | Extra kernel options (graphics, VM drivers, fanotify) |
| `desktop/package/` | How Buildroot builds our programs and downloads the search model |
| `desktop/overlay/` | Files copied into the root filesystem (config, Start menu, launchers) |
| `desktop/post-build.sh` | Last changes to the root filesystem (Openbox shortcuts, user home) |
| `desktop/users.table` | User accounts |
| `desktop/make-wallpaper.py` | Draws the wallpapers, one per theme, and the clock icon (Python + Pillow) |
| `desktop/make-bluetooth-icon.py` | Draws the Bluetooth icon (Python, no extra modules) |
| `desktop/make-console-keymaps.py` | (1.16.0) Makes the console's keymaps (`overlay/usr/share/my-distro/keymaps/`) from the build's xkeyboard-config and kbd; (1.19.0) also the variants' (`VARIANTS`) |
| `config/`, `rootfs/` | The minimal version |

## Customize

### On the running system

Open **Settings** from the Start menu. Everything is saved to
`~/.config/my-distro/settings`, a short text file you can also edit by hand
(run `my-settings --apply` afterwards for the wallpaper and window colors;
the taskbar and clock notice the change by themselves):

| Setting | Values |
|---|---|
| `theme` | `teal`, `ocean`, `violet`, `ember`, `forest`, `light`, `contrast`, `contrast-light` (high contrast) |
| `accent` | `#rrggbb`, or empty for the theme's color |
| `wallpaper` | `theme`, `color` (plain), or the path of a picture |
| `wallpaper_mode` | `crop`, `fit`, `center`, `tile`, `stretch` |
| `panel_clock`, `clock_app` | `digital` or `analog` |
| `clock_24h`, `clock_seconds`, `clock_date` | `yes` or `no` |
| `date_format` | `strftime` format, e.g. `%a %d.%m.` |
| `panel_position` | `bottom` or `top` |
| `panel_height`, `font_size` | 28-56 pixels, 8-16 points |
| `scale` | size of text and icons, 100-200 (percent) |
| `cursor_size` | mouse pointer: 24 (normal), 32, 48, 64, 96 pixels |

Defaults for all users are in `/etc/my-distro/settings`
(`desktop/overlay/etc/my-distro/settings` in this repository). The login
screen uses the theme and wallpaper of the user it shows. Apps that were
already open when you changed the theme (and GTK apps' light/dark style)
change the next time they start.

### In the build

- **Users and passwords:** the demo account is in `desktop/users.table`
  (format: Buildroot manual, "Users table"), the live root password is
  `BR2_TARGET_GENERIC_ROOT_PASSWD` in `desktop/buildroot.fragment`. A new
  user's home is a copy of `/etc/skel`, made in `desktop/post-build.sh`.
  The setup runs while `/etc/my-distro/setup-done` is missing.
- **Add a program** to the Software app instead of the image: see
  [Adding a program to the catalog](#adding-a-program-to-the-catalog).
- **Add a program to the image:** find it in Buildroot
  (`make -C ~/my-distro-build/buildroot-* O=~/my-distro-build/desktop-out menuconfig`),
  add its `BR2_PACKAGE_...=y` line to `desktop/buildroot.fragment`, run `make desktop`.
- **Start menu:** `desktop/overlay/etc/my-panel/menu` (`Label|command|icon`).
- **Keyboard layout:** `desktop/overlay/etc/X11/xorg.conf.d/00-keyboard.conf`
  (the default; the setup changes it), the list offered in `settings/my-setup.c`
  (1.16.0: a layout added there needs its kbd keymap in `LAYOUTS` of
  `desktop/make-console-keymaps.py`; run that after a build, for the console;
  1.19.0: a variant for the console goes into `VARIANTS` there).
- **Wallpapers:** edit `desktop/make-wallpaper.py` and run it.
- **Color themes:** the list in `settings/settings.c`; add a matching entry
  to `THEMES` in `desktop/make-wallpaper.py` for its wallpaper.

## Tests

`tests/` boots the build in QEMU (inside WSL or Linux; without KVM a boot
takes several minutes) and checks it over the serial line, with
screenshots of the desktop:

```bash
python3 tests/t_findservers.py              # find-servers address choice and background walk (1.16.0: networks up to /8 in /16 pieces; 1.17.0: likely addresses first, bigger than /8 only when switched on; host only, no VM)
python3 tests/t_listshares.py               # (1.16.0) list-shares over SMB 1 against tests/smb1_fake.py: guest, password, no SPNEGO, RAP, long answers, never SMB 1 for a server that speaks SMB 2 (host only, no VM, no root); 1.17.0: signed SMB 1 messages, and as root with Samba installed a real Samba (SMB 1 only, signing mandatory)
python3 tests/t_live.py /tmp/shots          # the live system: 0.9.6 and 0.9.7 features
python3 tests/t_install.py plain            # install, boot (BIOS and UEFI), hibernate, resume
python3 tests/t_install.py crypt            # the same, encrypted
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s uefi-free   # next to a (pretend) Windows, UEFI
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s bios-ntfs   # BIOS, MBR: makes Windows' NTFS smaller
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s uefi-ext4   # UEFI: makes another Linux's ext4 smaller
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s bios-logical-crypt   # BIOS, MBR: logical partitions, encrypted
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s uefi-btrfs   # UEFI: makes another Linux's btrfs smaller
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s bios-four-primary   # BIOS, MBR, four primary: the last becomes logical
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s bios-four-primary-crypt   # the same, encrypted
python3 tests/t_dualboot.py out/my-distro.iso /tmp/s bios-four-primary-refuse  # no gap before the last: refused, unchanged
bash tests/t_mbr_convert.sh   # the installer's MBR layout logic on image files, no VM, no root, seconds; (1.17.0) numbered .before-my-install copies, device names on a one-disk computer and through an encrypted system's crypttab
sudo bash tests/t_img_rebuild.sh  # (1.15.0) the other Linux's initramfs made again in a chroot: a loop disk with a pretend Linux and a fake update-initramfs; fails, hangs, no tool, another processor, encrypted /; (1.16.0) an initramfs and UKI only on the EFI partition (made again, fails: put back); a pretend Linux in LVM in LUKS (passphrase asked, crypttab changed in it, opened by its crypttab name, /var by key file; no passphrase, no crypttab entry); (1.17.0) numbered .my-distro-bak copies, a /usr on NFS and on a RAID1 (assembled, a disk missing, no mdadm; MDADM_DIR=dir with mdadm), initramfs copies on the EFI partition (kernelstub/sdbootutil off), device names through the LVM backup, key files on /boot and by rd.luks.key=, a volume group over two LUKS volumes, TPM-token volumes; (1.19.0) a Linux on a RAID1 and in LVM in LUKS on one (read-only while looking, changed, both disks alike, a disk missing), keys on a USB stick, passdev, decrypt_keyctl, other keyscripts not run; no VM, root, cryptsetup and lvm, a few minutes
bash tests/t_luks_token.sh [DIR]  # (1.19.0) luks-token: volumes enrolled by the real systemd-cryptenroll and Clevis against a software TPM (swtpm), PCRs changed, PINs, another TPM; FIDO2 with stand-ins; DIR = those packages unpacked; no VM, no root
python3 tests/t_raidboot.py [IMAGES] [SHOTS] [TPMDIR]  # (1.19.0) VM: installed next to a Linux on a RAID1, a volume opened by the TPM (swtpm), one by a key on a USB stick plugged in when asked; GRUB starts from the RAID
sudo bash tests/t_btrfs_multi.sh  # (1.16.0) btrfs over several disks on loop devices: RAID1 and single offered and made smaller (only this device), a missing disk, a RAID1 without room refused; (1.17.0) RAID5 and RAID6 made smaller, refused with device errors or no room; no VM, root, a few minutes
bash tests/t_crash.sh         # the crash report script (1.9.0: guarded and set-user-ID programs; 1.14.0: root's core dumps and full reports), no VM, no root
bash tests/t_reader_restart.sh   # (1.11.0) the reader's restart: GTK/Qt in maps, scripts and their interpreters; (1.16.0) toolkits without AT-SPI, GTK 2's module, terminals (/dev/ptmx), my-power libs, relative script paths by inode, -c and the environment, MY_RUN_PROGRAM; (1.17.0) code from standard input or an open file, the program of a sandbox from before 1.16.0, Electron programs and their switch, a terminal below a program, my-sandbox's --as, --cwd and marks; (1.19.0) a sandbox's bus filter led back to its program, Electron looked at once and not restarted in a circle; no VM, no root
bash tests/t_a11y_bus.sh     # (1.19.0) the accessibility bus in the sandboxes: its options with and without the reader, a filter that fails, open files; Electron's switch from my-run and my-sandbox; with xdg-dbus-proxy (XDG_DBUS_PROXY=path), bubblewrap, dbus-daemon and dbus-test-tool: what the filter lets through and refuses (calls, names, keys, other programs' events); no VM, no root
bash tests/t_permissions.sh   # app permissions (1.10.0): my-perms, my-run reading root's file, the old file brought over; (1.11.0) waits after wrong passwords; (1.16.0) MY_RUN_PROGRAM, my-run --as; (1.17.0) my-run --as --sandbox; no VM, no root
bash tests/t_secure_prompt.sh # (1.14.0) my-perms ask with a fake password screen: what it is told, right/wrong/cancel, switched off (5) and not shown (8), one at a time; my-perms-prompt's text (--dry-run); (1.15.0) UTF-8 passwords, the field, the session's layout section; (1.19.0) nothing taken before Ctrl+Alt+Del, the --key screen, which keys and buttons my-secure-key counts; no VM, no root
bash tests/t_layouts.sh       # (1.16.0) the login screen's layout per user: the file's checks (odd names, groups beyond the layouts, srvrkeys), setxkbmap's arguments, the label; (1.17.0) the console's layout for a session (only one of the setup's keymaps, no odd name, folder or link), written down at login and on a change; (1.19.0) variants, and which session's layout with several; my-login.c builds; no VM, no root
bash tests/t_xauth.sh         # (1.18.0) the X servers' cookies: xauth-file.h's files (xauth reads them, the right display among several, cut-off and odd files, links), (1.19.0) the merge with ~/.Xauthority's other entries (broken, big, a pipe, a link, xauth's lock), login-screen with stand-ins (-auth, XAUTHORITY, a new cookie every time, gives up when the X server can't start, odd arguments), the cookie in my-sandbox and my-run, -auth and XAUTHORITY where the system uses a display; my-login.c builds; no VM, no root (that the X server keeps others out: t_live.py)
bash tests/t_restart_pcmanfm.sh   # (1.13.0) restart-pcmanfm: no windows -> restart, windows -> leave, --wait, (1.15.0: look every 2 s) --all-users; fake /proc, no VM, no root (1.17.0: my-windows' count without a window manager's list, in t_live.py)
bash tests/t_guard_libs.sh   # (1.12.0, 1.13.0: and by names as text, dlopen) my-guard's GTK/Qt list by the real libraries: ELF fixtures with gcc (indirect, RUNPATH, non-ELF, broken), my-guard on a fake tree; (1.16.0) "terminal" marks, GTK 2 with its at-spi module; no VM, no root
bash tests/t_reader_caret.sh  # (1.11.0) the screen reader's caret reading: key -> character/word/line, selection changes, (1.12.0) key or click and what a click reads, (1.13.0) editing and command keys and what a move of the program's reads, (1.14.0) when and where a Find bar's match is read, (1.15.0) what a field the program fills anew says, (1.16.0) what the reader tells my-term about xterm (scroll bar, Shift+Page Up / Down, the resources line); no VM, seconds
bash tests/t_term_caret.sh    # (1.13.0) my-term's caret reading: bash through my-term on a pty, a fake my-reader.say; what each key says; (1.14.0) and with the prompt markers (OSC 133) in bash, BusyBox ash if there is one (BUSYBOX=path), a two-line coloured prompt; (1.15.0) the markers around a PS1 of the user's own (bash's PROMPT_COMMAND as a string and an array, ash's ENV, zsh if there is one), clicks through the fifo (line, word, lines, drag, mouse tracking); (1.16.0) clicks in the scrollback (wheel, Shift+Page Up, scroll bar buttons, output, ESC [3J, Alt+middle), a scroll bar on the left, other borders, the right button, charClass, the prompt found without markers (Ctrl+L in bash and in ash after a PS1 set at the prompt), bash's DEBUG trap, ash with an ENV of the user's own; (1.17.0) a zsh prompt that changes as Ctrl+L redraws it, a DEBUG trap of the user's chained after ours, triple / double clicks over a wrapped line, 5000 saved lines, scrollTtyOutput off, xterm's options from a parent named xterm (-sl, -cc, -xrm), the questions to xterm after a Ctrl click and a reset seen from its answers; (1.19.0) what the image's xterm says itself (a pretend one: scrolled back, the resets, one while output was on its way, the alternate screen), a dash whose `/proc` files can't be read (as another user's), zsh prompts of another width after Ctrl+L, the image's bash if it is built (MYBASH=path); no VM, about 5 minutes
bash tests/t_console_keymap.sh   # (1.16.0) my-console-keymap on a pretend root with fake loadkeys/kbd_mode: the layout it reads, what loadkeys gets, a console in raw mode, unknown and bad names, --bkeymap; (1.17.0) the Caps Lock light and udev's flag, --initramfs, who makes the initramfs again; every layout of the setup has a keymap; with the build output: the keymaps are up to date, each layout through the image's loadkeys types what X types (plain, Shift, AltGr, 1.17.0: Shift+AltGr and Caps Lock's keymaps; dead keys' table, 1.17.0: the compose lines alone give the same table), ä and € as Unicode; (1.19.0) the same for the variants, and Ctrl and Alt with the letters; no VM, no root, seconds
bash tests/t_share_path.sh   # (1.13.0) Network share's smb:// folders: which part of a link is mounted, (1.15.0: the %20 mount names, the old _ names) which mount a link reuses (/proc/mounts, prefixpath), my-power refusing bad paths, (1.16.0) --smb1 and vers=1.0; gcc and GLib, no VM, no root
python3 tests/t_chromium_update.py   # the Chromium update without a VM, seconds
python3 tests/t_pkg.py out/packages         # Software app packages: tcc, Docker, Samba, ClamAV, Node.js; (1.12.0) Pixeltool (Qt) and the screen reader; (1.14.0) the D-Bus Viewer (Qt 6) next to it
python3 tests/t_secureboot.py out/my-distro.iso   # OVMF with Secure Boot on: enroll the key, boot
python3 tests/t_twodisk.py plain out/my-distro.iso # installed disk + ISO: each GRUB starts its own system
python3 tests/t_update.py plain DIR096       # 0.9.6 installed, updated to this build (also crypt)
```

`tests/vm.py` is the small harness they share (serial and monitor sockets,
key presses, screenshots).

## Minimal version

Without Buildroot: kernel, BusyBox and `init.c` only, booting to a shell in
seconds.

```bash
make        # builds the kernel and BusyBox
make run    # boots in the terminal; quit with Ctrl-A, then X
```

## Limitations

- Next to another system on an MBR disk with four primary partitions and
  no extended one (1.8.0): only after the last partition, and only if a
  sector before it is free and it isn't the active, Windows' or a recovery
  partition (partitions are never moved); another system that names that
  partition by a device name (`/dev/sda4`, `(hd0,4)`) that can't be shown
  to be this disk's (1.9.0: its fstab mounts `/` by UUID or PARTUUID, GRUB
  menus without this disk's UUIDs on a computer with more than one disk),
  or in files other than fstab, crypttab, `/etc/default/grub`, the GRUB
  menu and (1.14.0) the `resume` settings of initramfs-tools, uswsusp,
  dracut, `/etc/kernel/cmdline`, systemd-boot and openSUSE (any other
  `resume` setting), has to be changed by hand. (1.17.0) In an encrypted or
  LVM system device names (`/dev/sda4`) are changed only where its own
  crypttab or LVM backup shows they are this disk's, or the computer has no
  other disk (a live USB stick counts as one); otherwise they are only
  shown. (1.19.0) Not opened without its passphrase or recovery key: a
  LUKS volume whose key the TPM chip gives only to its own system (bound
  to PCRs its boot loader or kernel changes, a signed policy,
  `systemd-pcrlock`: that is what they are for), one that needs a smart
  card (PKCS#11), a Tang server or Clevis' `sss`, or a TPM and a FIDO key
  together, one with a `keyscript=` other than `passdev` and
  `decrypt_keyctl`, or a key that is a device's own bytes without
  `keyfile-size=`. The key crosses the wires between a TPM chip of its own
  and the processor unencrypted. The TPM was tested with a software TPM,
  the FIDO2 key with a pretend one, not with real ones. Not looked at: a
  software RAID with a disk missing, a RAID of the firmware (Intel RST,
  DDF), a filesystem on a RAID can't be made smaller; a `/usr` on the
  network (the install's end says why). (1.15.0)
  Its initramfs is made again in a chroot of it only with
  `update-initramfs`, `mkinitcpio` or `dracut` and an x86-64 system:
  (1.17.0) an initramfs that another tool makes on the EFI partition
  (`sdbootutil`, `kernelstub`) is updated only where it was a copy of the
  one in `/boot`, others are named at the end; a separate `/usr` that can't be
  found, a `/var` that can't be found with `update-initramfs`, a hook that
  needs the network or the firmware's boot entries: the install's end says
  to run `update-initramfs -u` or `dracut -f` there. Its hooks run as root
  with this computer's `/dev`; only its boot loader tools are switched off,
  so a hook that writes to disks itself could still do that. btrfs with a
  disk missing, btrfs RAID5/RAID6 with errors in `btrfs device stats`, XFS
  (it can't shrink) and BitLocker partitions aren't made smaller (the
  installer says why); a power failure while btrfs RAID5/RAID6 moves data
  can damage it (btrfs' own RAID5/6 caveat). Dual boot
  and shrinking were tested in VMs with pretend Windows and Linux disks,
  not with a real Windows: whether its boot manager starts from my-distro's
  menu is untested.
- Chromium is Debian 13's build: its security fixes come as a Chromium
  update in the Software app (1.7.0) once it has been published for your
  version (`make chromium-update`). The taskbar tells you when one is out
  (1.8.0); it installs itself only when you switch on **Install Chromium
  updates automatically** in the Software app (off by default), and a
  running Chromium keeps its old version until you restart it. It has no
  Widevine, so DRM video (Netflix and the like) doesn't play.
- Only x86-64. Tested in VirtualBox and QEMU; the drivers for real PCs are
  in, but not yet tried on one (see [On a real PC](#on-a-real-pc)).
- OpenVPN: scripts and plugins are not supported, on purpose (they would
  run as root).
- (1.16.0) Passwords beyond ASCII (ä ö ü ß €) work on the login screen,
  the screen lock, the permissions' password screen, the desktop's windows
  and the text console (Ctrl+Alt+F1, recovery mode, the disk's passphrase
  prompt). What is left: (1.17.0) the console follows a session's layout
  only for the layouts the setup offers (others give it the system's) and
  (1.19.0) their common variants (not `neo`, `mac`, other scripts and rare
  ones: those give the layout without the variant), one layout at a time
  (the current group's); a console login keeps whatever is loaded when a
  session starts, ends or comes to the front.
  The kernel's table
  takes only 255 dead-key combinations: those with the letters of the
  plain and Shift levels come first, then AltGr's, then (1.17.0)
  Shift+AltGr's; the rarer dead keys miss some (each file in
  `/usr/share/my-distro/keymaps` says which), and a few combinations kbd's
  keymap already has differently stay so (^ c is not ĉ on the German
  layout). (1.17.0) Caps Lock with Shift+AltGr follows X's key type as
  far as the kernel can (one character per level). The passphrase prompt
  takes a changed layout when *Users and system* or an update makes the
  initramfs again (a layout written into `00-keyboard.conf` by hand needs
  `my-mkinitramfs`); a passphrase chosen on another layout must then be
  typed on the new one. The Caps Lock light of a keyboard plugged in while
  the passphrase prompt waits stays the kernel's. A layout set by hand
  that the setup doesn't offer gets kbd's keymap of that name (with the
  kernel's Caps Lock), or the US layout.
- (1.16.0) The login screen has a user's layout from the last time it was
  written down: (1.17.0) at login and within a second of a change in the
  session, so a crash or a power cut loses at most a change made in the
  last second; nothing before the user has logged in once. A layout changed
  by a program of the session is taken as it is (names checked, nothing
  else). The same on a *Switch user* screen (its own X server, its own
  system layout to come back to).
- (1.18.0) Only the X server's cookie keeps other accounts off a display:
  whoever has the cookie (the user, root, a program the user gives it to)
  can open it, and the sandboxes (`my-run`, `my-sandbox`) get it, as they
  have the screen anyway. (1.19.0) A login keeps the other entries in
  `~/.Xauthority` (from `ssh -X`, say) and replaces this display's; what
  comes after a broken entry is lost, and so is a file over 64 KB or one
  that is a link. The login screen's X server is started again after every
  session (a cookie lasts as long as its server, and two servers can't have
  the same display, so the next one can't start before the old one ended):
  (1.19.0) the wallpaper is shown meanwhile, but the screen is still
  black for a moment when the graphics driver changes over (about 1 second
  instead of 9 to 17 in QEMU without KVM, where everything is slow; not
  measured on a real computer), and longer (3 to 6 seconds there) when the
  login screen had to wait for console 7: a session that ended behind
  another console, or after a "Switch user" one. With a GPU the new X server can start with
  the wallpaper (`-background none`): untested, QEMU has none. A session
  started with a home folder that can't be written (or while another
  program holds `~/.Xauthority`'s lock for over 2 seconds) has its cookie in
  `/run/user/UID/Xauthority`: `su NAME -c 'DISPLAY=:0 ...'` then needs
  `XAUTHORITY` set.
- (1.15.0) The digital microphones, and often the speakers, of newer Intel
  laptops (Sound Open Firmware, see [Sound](#sound)) are added to the image:
  SOF, SoundWire and DMIC drivers, firmware and topologies, ALSA's UCM
  profiles. Added but untested on a real SOF laptop: QEMU has no such DSP,
  and the tests only check that the files are in the image. A laptop whose
  codec or microphone setup the kernel (6.18) or the firmware release doesn't
  know still has no microphone.
- (1.19.0) AMD laptops' microphones (ACP) and the speaker amplifiers (see
  [Sound](#sound)) are untested on real hardware: QEMU has neither, and the
  tests only check that the drivers and files are in the image. Sound Open
  Firmware on AMD (Chromebooks, Steam Deck) is not supported. On Intel
  laptops, amplifiers on SPI still lack the Intel SPI controller driver.
  Bluetooth headset microphones (HFP) and Bluetooth audio in general are
  untested on real hardware.
- The screen reader is small (see [Screen reader](#screen-reader)): in
  Chromium it reads a page line by line (paragraphs, headings, list items)
  and (1.8.0) jumps by heading, link, form field, landmark and table and
  moves through a table's cells, (1.9.0) by list, image and heading level,
  and speaks a list of the page's headings or links ((1.10.0) also shown
  in a window, which follows the reader; it can't be reached with Tab or
  Alt+Tab, as it never takes the keyboard). (1.10.0) Its focus mode comes by
  itself when the focus moves (Tab, a click) and (1.11.0) when a Chromium
  window comes to the front with a text field focused. (1.11.0) It reads the
  text at the caret as it moves by the keys (a character, a word, a
  line, the selection) and (1.12.0) by a click (the line) or a drag (the
  selection; with a left-handed button mapping it goes by the device's
  own first button), (1.13.0) when the program itself moves it (the line
  or the selection, once its moves stop; not when the caret only goes along
  with text the program inserts, nor with a focus change), not in browse
  mode; (1.14.0) the line of the match a Find bar selects in another text
  while the focus stays in its field (only after a key there; a page's
  match in Chromium's own Find bar by its paragraph, as Chromium doesn't
  say where in the paragraph it is; not a page's own search field that
  selects in a text area, which Chromium doesn't report; a text the program
  fills anew with each letter, like the lines System logs' search shows,
  isn't read: the caret only goes along with it); (1.15.0) in a field the
  program fills anew after each key (its whole text deleted and inserted
  again) what changed is said as for typing, but only if the field reports
  both within 80 ms of each other and the new text has most of the old in
  common (a program that changes the text more, or later, is read as
  before: an insert of more than 2 characters isn't said), a delete at a
  field's start waits those 80 ms, and fields with more than 5000
  characters aren't compared. In terminals (xterm
  isn't on the accessibility bus) (1.13.0)
  `my-term` reads the caret on a command line from its copy of the screen
  by the keys bash and BusyBox ash use; a program with other line-editing
  keys, or a command line it can't tell from the prompt are read less
  well: (1.16.0) without the shell's prompt markers (OSC 133) `my-term`
  finds the prompt where a shell waits for a line; (1.19.0) after the
  screen was cleared it isn't found (the whole line is read, prompt and
  all) if the prompt changed in more than its numbers, the command line
  changed at the same moment, and no two different prompts were seen before.
  (1.19.0) A shell without line editing (dash) is found waiting for another
  user too (su), but not under `sudo`, which gives its programs a terminal
  of their own that belongs to root (there the cursor once quiet after Enter
  counts, as before), and a program of another user that waits with
  `poll` or `select` in place of a read isn't seen waiting. (1.15.0) A click
  reads the line and a drag the selection from `my-term`'s copy of the
  screen; (1.19.0) where it is scrolled to and what its menus did only the
  image's xterm says itself; after a full reset while a program was writing
  the lines saved before it aren't read. A
  Chromium, a sandboxed, Qt or Electron program that was open when the reader
  was switched on is read without a restart since 1.19.0, also code from a
  pipe, a deleted file or a sandbox's own `/tmp`. Only one that isn't on the
  accessibility bus is restarted (or named, if it can't be): one started
  before the update to 1.19.0 in a session that still runs, one whose
  environment was emptied (`env -i`), one in a sandbox whose bus filter
  didn't start. There, what isn't saved is lost unless the title shows it
  with a "*" or "●", code that came from a pipe, a terminal, a deleted file
  or the sandbox's own `/tmp` can't be started again (it is gone once it was
  read; the reader says so), and a script by a relative path whose folder
  has another script of that name now starts that one.
  A program in a sandbox of its own making (your own `bwrap`, without the
  bus) is only named.
  A sandbox keeps the folder only if it has it; in any other the script
  starts in the home folder. Programs drawn
  with a toolkit that has nothing for a screen reader (SDL, FLTK, Tk, Xaw,
  Motif, plain X11, Java without java-atk-wrapper, GTK 2 without its at-spi
  module) can't be read at all; the reader names those once when it is
  switched on, (1.17.0) outside a sandbox too (not my-distro's own tools,
  nor terminals), and says of a program whose toolkit it doesn't know (XCB
  only, a static program, one whose libraries it can't read) that it "may
  not be readable" (it may be). A window that names no PID (`_NET_WM_PID`)
  counts for a program only by its name. (1.17.0) Electron programs
  are found by Electron's resources next to their program (`resources/` with
  `app.asar`, `default_app.asar`, `electron.asar` or `app/package.json`, the
  only places Electron itself looks for its program in; a guarded one by
  `my-guard`'s list). (1.19.0) One that isn't on the bus and drops
  Chromium's accessibility switch each time it starts can't be read; one with a
  terminal open (also in a helper of its own, as VS Code's) or "*" or "●" in
  its title is left and named. Chromium's page keys work in Chromium only,
  not in Electron's windows. Java, EFL, wxWidgets, Electron and GTK 2 programs aren't in
  the image or the Software app, so that part is tested only on the host
  (1.17.0: and Electron's restart in a VM with a pretend Electron program, a
  GTK one with `resources/app.asar` next to it, not with a real one; that
  asking for the pages works was tried with Chromium 156, whose code Electron
  shares). A program that
  holds a terminal (`/dev/ptmx`) is left, also one that only runs some
  other program on a terminal of its own. (1.12.0)
  A guarded program counts as a GTK or Qt program by its real libraries:
  `my-guard` follows its ELF dependencies through the image's libraries
  (`/var/lib/my-guard/accessible`). One that loads GTK or Qt only with
  `dlopen` (not among its dependencies) is found too since 1.13.0: if the
  dependencies name no GTK or Qt library, the program and the libraries it
  depends on (the same walk) are searched for their names as text
  (`libgtk-3.so`, `libgtk-4.so`, `libQt5Gui.so`, `libQt5Widgets.so`, ...;
  `usr/lib/my-distro/guard-libs`, read in chunks, at most 64 MiB of a file).
  A name that is only built at run time doesn't count there; (1.16.0) the
  running program's libraries (`/proc/PID/maps`, through `my-power libs` for a
  guarded one) decide first, and they have it, so the list matters only when
  `my-power` can't answer. The Software app has
  one Qt program per Qt version (1.12.0: Pixeltool, Qt 5; 1.14.0: the D-Bus
  Viewer, Qt 6), and those are the only ones the Qt part is tested with in a
  VM (`tests/t_pkg.py`); the rest of the detection only on the host
  (`tests/t_reader_restart.sh`). In
  full-screen
  terminal programs it says what a key changed, which
  fits editors, lists and menus better than busy screens; the login and
  lock screens only say their fields and messages.
- App permissions apply to the Start menu's programs however they are
  started (1.7.0: also past the guard). They limit the programs you start,
  not you: a program running with your rights (one without a sandbox, or
  one that may write your whole home folder, e.g. into
  `~/.config/openbox/autostart`) can still run code of its own with your
  rights, and start a program that is already running in its sandbox again
  through `/proc`. (1.10.0) It can't change your permissions without your
  password any more, only take more away; but it shares the screen (X11)
  with the Settings app, so a program that reads the keyboard there could
  catch the password as you type it. (1.11.0) The password dialog grabs the
  keyboard, which keeps key events from other programs' windows (also from
  one that asked for the keys of the dialog's window), but X11 has other
  ways to see keys that a grab doesn't stop: XInput 2.1 raw key events go
  to every program that asks for them, grab or not (the screen reader and
  the panel use them themselves), any program can poll which keys are down
  (`XQueryKeymap`), and the image's Xorg has the RECORD extension, which
  can watch the input of all programs. RECORD can't be switched off on its
  own: in Xorg it shares its switch with XTEST, which the on-screen keyboard
  (xvkbd) and the AT-SPI registry need. So a program that sets out to read
  the keyboard can still catch the password; the grab only stops the
  simplest way. It can't guess it quickly either (1.11.0: one check at a
  time, growing waits), but it can make you wait up to a minute.
  (1.14.0) The password is asked on a screen of its own on another
  console (see [Permissions](#permissions)), so these ways see nothing of
  it any more. (1.19.0) A copy of that screen drawn by a program gives
  itself away: the real one wants Ctrl+Alt+Del first, which only the
  system gets, and on a copy these keys bring up the system's own screen
  instead. What is left: that only helps if you press them. A copy that
  asks for the password at once still gets it from someone who types it
  without Ctrl+Alt+Del. A program can also see the keys being pressed and
  has the time the session's X server takes to let its console go (a
  moment; longer if the program keeps it busy) to show something: type
  only once the screen has gone black and the password field is there. The
  screen lock runs in your session, so the keys can't tell it from a copy
  (they do for the login screen); the windows that ask for a password in
  the session (*Users and system*, `sudo` in a terminal) don't use them.
  The system's screen doesn't end the program that made a copy: do that in
  *System monitor* or on the text console. While a password screen is
  shown you can't switch to a text console (Escape first), and somebody at
  the keyboard can bring the screen up over yours, as with Ctrl+Alt+F1. A
  touch screen without a mouse and keyboard has only the power button for
  it; the first press after sleep only wakes the computer up. Some virtual
  machines' hosts keep Ctrl+Alt+Del: use Ctrl+Alt+End or the
  VM's menu. A program can also
  ask for the screen itself (`my-perms ask` with a list of its own): the
  screen then shows what that list gives back and who asked (a hint only:
  a program can start `my-perms` from a copy of the Settings app), so
  cancel a password screen you didn't ask for. The old dialog in the
  session comes only when root switched the screen off;
  that dialog warns in red. (1.15.0) The password screen takes the
  session's keyboard layout and current group as they are when the screen
  comes up, and a program of the session can change the layout it gets
  (it can't see what is typed with it). The screen reader speaks there through your
  session's
  sound server (PipeWire); a program running as you could stop that
  (kill its speech), not hear the password (it is never spoken). A program that is a script guards itself and the
  real programs it names (`# my-guard-also:`; 1.8.0: the web browser's
  `chromium.bin`), not other files it starts. While Chromium runs, its
  user can start another copy of it past the permissions through
  `/proc/PID/exe`: Chromium's own sandbox needs its program to be readable,
  and that opens this too. The other guarded programs can't be debugged
  without root, as nobody may read them; their crash reports (1.9.0) have
  a backtrace without function arguments for the user, also when an
  update replaced the program while it ran (the report then says so, and
  gdb reads the old file through `/proc/PID/exe`). The core dump and a
  full report with arguments and locals are kept for administrators in
  `/var/crash/root/` (1.14.0, root only, newest 5 / 200 MB; none with
  less than 1 GB free disk space).
- Video decoding with the graphics chip on Intel chips since ~2020 needs
  the iHD driver from the Software app (big, so not in the image); it was
  only checked in a VM, without Intel graphics.
- Secure Boot needs the key enrolled once per PC (MokManager); with Secure
  Boot on, hibernation is off (kernel lockdown).
- Firmware updates were only tried in a VM (which has no updatable
  firmware): listing devices and asking the LVFS work there; installing a
  UEFI capsule is untried.
- Docker: for administrators (sudo). Rootless containers: with podman.
- Shares are mounted with `mount.cifs` (Network share): `smb://` in the
  file manager mounts the whole share in `/media` instead of browsing it
  the gvfs way (too big). (1.16.0) A server that speaks only SMB 1 is
  listed and mounted over SMB 1, which is old and not encrypted (the window
  says so); (1.17.0) one that wants signed SMB 1 messages is listed when
  you sign in as a user (a guest's messages can't be signed), and the SMB 1
  listing, signed and unsigned, was tried against Samba 4.24 (limited to
  SMB 1, also with `server signing = mandatory`) and a pretend server, not
  against an old Windows or NAS (signing without SPNEGO, the NTLMv2 answer
  to the negotiate's challenge, only against the pretend server: Samba
  doesn't sign then). Its
  server list asks each address on networks up to /22 (1024 addresses); on
  bigger ones it asks only about 1024 (servers found before, the ARP table, the addresses nearest to this
  computer's own), so a NetBIOS-only server farther away is found at first
  only if it answers the broadcast or was seen before. (1.9.0) A network
  from /16 up to /22 is then searched on in the background while Network
  share is open (about 22 minutes for a /16, and only as long as the window
  stays open, the place reached is kept), so such a server turns up later
  and is remembered. (1.16.0) A network from /8 up to /16 is searched in
  /16 pieces, the nearest first, so a server in a far piece of a /8 turns
  up only after days of the window being open (about 22 minutes a piece,
  256 pieces); (1.17.0) unless it is on a likely address (a router's
  neighbour, a DNS server, one in the ARP table, or .1, .2, .10, .100 or
  .254 of its /24), which are asked first: within about 2 hours of the
  window being open (9 hours of sessions) for a /8. On a network bigger
  than /8 it is found only if it answers the broadcast or was seen before,
  unless the search is switched on (1.17.0: then such a network is
  searched too, in /16 pieces, nearest first; a /4 has 4096 pieces, so
  months). (1.10.0) Switched on
  (`find_servers = on`; off by default), the same search runs from the session too, without the window, but slowly (10 addresses a second, so about 2 hours for a /16),
  not on battery, and from 45 seconds after login until logout; a laptop
  that is mostly on battery or a network that changes every day may never
  finish a /16 (and a /8 takes about 19 days of sessions). `smb://` links
  with a folder or file path open the folder inside the share only (since 1.12.0 a file in it is selected); since
  1.13.0 they mount only that folder, not the whole share (the whole share
  only if the server refuses the folder, or the link has `..` or odd
  characters in it). (1.15.0) A share or folder with a space, `$` or `%`
  in its name is mounted under a name with `%20`, `%24` or `%25` (before, a
  space and `$` were `_` and clashing names got `-2`); a share mounted under
  the old name stays under it until it is ejected. (1.13.0, 1.15.0) The
  update restarts a PCManFM from before it as soon as it has no window open
  (a watcher looks every 2 seconds, up to 24 hours); until its last window
  closes (or the restart the update asks for) a link to a file opens its
  folder without selecting it. (1.17.0) Without a window manager that
  lists its windows, `my-windows` asks the X server for PCManFM's
  top-level windows instead (before, it was then not restarted before you
  log out); a window manager that hides windows without `WM_STATE`
  (unusual) could make a hidden window not count.

## License

The code in this repository is under the [MIT License](LICENSE).

The built ISO contains many other projects under their own licenses (Linux
and BusyBox under GPL-2.0, Xorg, GTK, Openbox, llama.cpp, Chromium and the
libraries it brings from Debian, ...; their copyright files are in the
Debian packages `desktop/package/my-chromium/debs.mk` lists). Buildroot can
list them and collect their sources: `make -C ~/my-distro-build/buildroot-*
O=~/my-distro-build/desktop-out legal-info`. The search model all-MiniLM-L6-v2
(by sentence-transformers) is Apache-2.0 and downloaded during the build.
