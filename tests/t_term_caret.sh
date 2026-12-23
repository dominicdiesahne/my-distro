#!/bin/bash
# my-term's caret reading on a command line (1.13.0) without a VM: builds
# panel/my-term.c, runs bash through it on a pseudo-terminal (python3's pty)
# with a fake my-reader.say fifo, presses keys and checks what my-term
# sends for each: the character at the cursor, the word moved over, what
# Backspace deleted, the command line from the history, nothing where the
# terminal doesn't echo (a password); typed letters and output as before,
# a review key. Needs gcc, python3 and bash: bash tests/t_term_caret.sh
# (1.14.0) The same with the image's prompt.sh markers (OSC 133) in bash and, if
# there is a busybox (BUSYBOX=path, or the build's), in ash; Ctrl+L, multi-line prompt.
# (1.15.0) The marks put back around a PS1 of the user's own (prompt-marks.bash
# with PROMPT_COMMAND as a string and an array, prompt-marks.sh as ash's ENV,
# /etc/zshrc if there is a zsh); clicks as my-reader hands them to my-term's
# fifo: the line clicked, a double / triple click, a drag, mouse tracking.
# (1.16.0) Clicks in xterm's scrollback (the wheel, Shift+Page Up, the scroll
# bar's buttons, output, ESC [3J, Alt+middle), a scroll bar on the left,
# another border, the right button, charClass; the prompt without marks
# found by my-term (Ctrl+L in bash and in ash after a PS1 set at the prompt);
# bash's DEBUG trap for a PROMPT_COMMAND that drops ours; ash with an ENV of
# the user's own.
# (1.17.0) A zsh prompt without marks that changes as Ctrl+L draws it again; a
# DEBUG trap of the user's (ours chained in front); a line that wraps (triple
# and double click, a drag over the wrap); 5000 saved lines; scrollTtyOutput
# off; my-term under a program named xterm (-sl, -cc, -xrm from its command
# line); the questions to xterm after a Ctrl click and a reset in its answers.
# (1.19.0) What the image's xterm says itself (a socket, as desktop/patches/xterm
# makes it: scrolled back, resets, "Show Alternate Screen"); a dash whose
# /proc files my-term may not read (as under su) waiting for a line; prompts
# of another width after Ctrl+L (zsh); the image's bash, which puts the marks
# in itself (desktop/patches/bash; MYBASH=path, or the build's).
# The same in xterm with BusyBox ash and the real reader: tests/t_live.py.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
if ! gcc -Wall -Wextra -Werror -o "$W/my-term" "$SRC/panel/my-term.c" -lutil; then
	echo "FAIL my-term doesn't build"
	exit 1
fi
# bash without the user's settings; the keys as Debian's /etc/inputrc has them
cat > "$W/inputrc" <<'EOF'
set bell-style none
set enable-bracketed-paste off
"\e[1;5C": forward-word
"\e[1;5D": backward-word
"\e[1;3C": forward-word
"\e[1;3D": backward-word
"\e[H": beginning-of-line
"\e[F": end-of-line
"\e[3~": delete-char
EOF
cat > "$W/drive.py" <<'EOF'
import fcntl, os, pty, select, signal, socket, stat, struct, subprocess, sys, termios, time

term, work, mode = sys.argv[1], sys.argv[2], sys.argv[3]
# mode: plain (PS1 "$ ", no markers: the 1.13.0 fallback), bash / ash (the
# image's prompt.sh, with the OSC 133 markers, 1.14.0), multi (a prompt of
# two lines with colours and markers)
prompt_sh = os.path.join(work, 'prompt.sh')
fifo = os.path.join(work, 'my-reader.say')
os.mkfifo(fifo, 0o600)
ffd = os.open(fifo, os.O_RDWR | os.O_NONBLOCK)  # (O_RDWR: like my-reader)
m, s = pty.openpty()
# (1.15.0: the size in pixels as xterm gives it: cells of 9 x 18)
fcntl.ioctl(s, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 80 * 9, 24 * 18))
env = {'PATH': os.environ.get('PATH', '/usr/bin:/bin'), 'HOME': work, 'TERM': 'xterm',
       'XDG_RUNTIME_DIR': work, 'WINDOWID': '42', 'PS1': '$ ', 'LANG': 'C.UTF-8',
       'INPUTRC': os.path.join(work, 'inputrc'), 'HISTFILE': ''}
shell = ['bash', '--norc', '--noprofile', '-i']
if mode in ('bash', 'ash'):
    # the real /etc/profile.d/prompt.sh of the image (TERM=xterm: with markers)
    sh = [sys.argv[4], 'sh'] if mode == 'ash' else ['bash']
    env['PS1'] = subprocess.run(sh + ['-c', '. "$1"; printf %s "$PS1"', 'x', prompt_sh], env=env,
                                capture_output=True).stdout.decode()
    if mode == 'ash':
        shell = [sys.argv[4], 'ash', '-i']
elif mode == 'multi':
    env['PS1'] = (r'\[\e]133;D;$?\a\e]133;A\a\]\[\e[1;32m\]first line of the prompt\[\e[0m\]\n'
                  r'\[\e[1;36m\]user\[\e[0m\]:\w\$ \[\e]133;B\a\]')
elif mode in ('bashrc', 'bashrc-array'):
    # (1.15.0) a PS1 of the user's own, set anew before each prompt by a
    # PROMPT_COMMAND of the user's that comes after ours (a string, or bash
    # 5.1's array): prompt-marks.bash (as /etc/bash.bashrc sources it) puts
    # the marks back around it
    rc = os.path.join(work, 'rc')
    with open(rc, 'w') as f:
        f.write('. "%s"\n' % os.path.join(work, 'prompt-marks.bash'))
        f.write("PROMPT_COMMAND+=( \"PS1='own \\w\\$ '\" )\n" if mode == 'bashrc-array' else
                "PROMPT_COMMAND=\"$PROMPT_COMMAND; PS1='own \\w\\$ '\"\n")
    shell = ['bash', '--rcfile', rc, '--noprofile', '-i']
elif mode == 'ashenv':
    # (1.15.0) BusyBox ash with a PS1 without marks (the user's own, or
    # inherited) and ENV as prompt.sh sets it: prompt-marks.sh puts them in
    env['PS1'] = 'mine \\w> '
    env['ENV'] = os.path.join(work, 'prompt-marks.sh')
    shell = [sys.argv[4], 'ash', '-i']
elif mode == 'bashpc':
    # (1.16.0) a PS1 of the user's own and a PROMPT_COMMAND set in ~/.bashrc
    # without keeping ours: the DEBUG trap of prompt-marks.bash puts it back
    rc = os.path.join(work, 'rc')
    with open(rc, 'w') as f:
        f.write('. "%s"\n' % os.path.join(work, 'prompt-marks.bash'))
        f.write("PS1='own \\w\\$ '\nPROMPT_COMMAND='true'\n")
    shell = ['bash', '--rcfile', rc, '--noprofile', '-i']
elif mode == 'ashps1':
    # (1.16.0) BusyBox ash with the image's prompt, a PS1 set at the prompt later
    sh = [sys.argv[4], 'sh']
    env['PS1'] = subprocess.run(sh + ['-c', '. "$1"; printf %s "$PS1"', 'x', prompt_sh], env=env,
                                capture_output=True).stdout.decode()
    env['ENV'] = os.path.join(work, 'prompt-marks.sh')
    shell = [sys.argv[4], 'ash', '-i']
elif mode == 'ashuserenv':
    # (1.16.0) an ENV of the user's own, set before prompt.sh ran: prompt.sh
    # (its paths to this folder) keeps it in MY_USER_ENV, ours reads it
    user = os.path.join(work, 'userenv')
    with open(user, 'w') as f:
        f.write("PS1='userenv> '\nUSERENV=yes\n")
    sed = os.path.join(work, 'prompt-here.sh')
    with open(prompt_sh) as f, open(sed, 'w') as g:
        g.write(f.read().replace('/usr/lib/my-distro/', work + '/'))
    env['ENV'] = user
    out = subprocess.run([sys.argv[4], 'sh', '-c', '. "$1"; printf "%s\\n%s" "$ENV" "$MY_USER_ENV"', 'x', sed],
                         env=env, capture_output=True).stdout.decode().split('\n')
    env['ENV'], env['MY_USER_ENV'] = out[0], out[1]
    env['PS1'] = '$ '
    shell = [sys.argv[4], 'ash', '-i']
elif mode == 'zsh':
    # (1.15.0) zsh with the image's /etc/zshrc and a PS1 of the user's own
    # in ~/.zshrc; the inherited bash-style PS1 becomes zsh's
    with open(os.path.join(work, '.zshrc'), 'w') as f:
        f.write('. "%s"\nPS1="own %%~%%# "\n' % os.path.join(work, 'zshrc'))
    env['ZDOTDIR'] = work
    env['PS1'] = r'\[\e]133;A\a\]\u@\h:\w\$ \[\e]133;B\a\]'
    shell = ['zsh', '--no-globalrcs', '-i']
elif mode == 'zshclock':
    # (1.17.0) zsh without marks whose prompt changes as Ctrl+L draws it
    # again (letters: not the digits 1.16.0's prompt matching passes over)
    with open(os.path.join(work, '.zshrc'), 'w') as f:
        f.write("setopt promptsubst\np=(aa bb cc); n=0\nPS1='${p[$((n++ % 3 + 1))]} %# '\n"
                "my-clear() { zle clear-screen; zle reset-prompt }\nzle -N my-clear\nbindkey '^L' my-clear\n")
    env['ZDOTDIR'] = work
    shell = ['zsh', '--no-globalrcs', '-i']
elif mode in ('zshwidth', 'zshdigits', 'zshfolder'):
    # (1.19.0) prompts without marks that are wider or narrower as Ctrl+L
    # draws them again: with the cursor put elsewhere in the command line;
    # with another command line and a longer number; ... another folder
    ps1, widget = {
        'zshwidth': ('p=(a bbbbbb cccc); n=0\nPS1=\'${p[$((n++ % 3 + 1))]} %# \'\n', 'zle beginning-of-line'),
        'zshdigits': ('t="it is 9:59"\nPS1=\'$t %# \'\n', 't="it is 10:00"; BUFFER="other words"; CURSOR=0'),
        'zshfolder': ('w=/usr\nPS1=\'at $w %# \'\n', 'w=/var/lib/dpkg; BUFFER="other words"; CURSOR=0'),
    }[mode]
    with open(os.path.join(work, '.zshrc'), 'w') as f:
        f.write('setopt promptsubst\n%smy-clear() { %s; zle clear-screen; zle reset-prompt }\n'
                "zle -N my-clear\nbindkey '^L' my-clear\n" % (ps1, widget))
    env['ZDOTDIR'] = work
    shell = ['zsh', '--no-globalrcs', '-i']
elif mode == 'dash':
    # (1.19.0) a program that may only be run, not read: like another user's
    # (su) its /proc/PID/syscall can't be read
    shell = [sys.argv[4], '-i']
elif mode == 'mybash':
    # (1.19.0) the image's bash: a PROMPT_COMMAND that drops ours and sets
    # PS1 itself, and a DEBUG trap of the user's
    rc = os.path.join(work, 'rc')
    with open(rc, 'w') as f:
        f.write('. "%s"\n' % os.path.join(work, 'prompt-marks.bash'))
        f.write("PROMPT_COMMAND=\"PS1='first> '\"\ntrap 'ut=$((ut+1))' DEBUG\n")
    shell = [sys.argv[4], '--rcfile', rc, '--noprofile', '-i']
argv, exe = [term] + shell, None
kw = {}
if mode == 'chan':
    # (1.19.0) as desktop/patches/xterm: a pair of connected sockets, one for my-term
    xt, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    env['MY_TERM_CHANNEL'] = str(theirs.fileno())
    kw['pass_fds'] = [theirs.fileno()]
elif mode == 'plain':
    # (one that isn't from the xterm that runs my-term: not taken)
    pr, pw = os.pipe()
    env['MY_TERM_CHANNEL'] = str(pr)
    kw['pass_fds'] = [pr]
if mode == 'opts':
    # (1.17.0) my-term run by a program named xterm with xterm's options
    # (/proc/PPID/cmdline): -sl, -cc and -xrm win over my-reader's C line
    fake = os.path.join(work, 'fakexterm.py')
    with open(fake, 'w') as f:
        f.write('import subprocess, sys\ni = sys.argv.index("-e")\n'
                'sys.exit(subprocess.call(sys.argv[i + 1:]))\n')
    argv = ['xterm', fake, '-geometry', '80x24', '-sl', '3', '-cc', '45-47:48',
            '-xrm', 'XTerm*vt100.multiClickTime: 900', '-e'] + argv
    exe = sys.executable
proc = subprocess.Popen(argv, executable=exe, stdin=s, stdout=s,
                        stderr=s, env=env, cwd=work, start_new_session=True, **kw)
os.close(s)
if mode == 'chan':
    theirs.close()
fails = 0
pending = b''
raw = b''                            # everything my-term wrote to the terminal

def pump(sec):
    """keeps reading the terminal; what my-term said meanwhile, as
    "text" or "c:char" (a character alone)"""
    global pending, raw
    end = time.time() + sec
    while time.time() < end:
        r, _, _ = select.select([m, ffd], [], [], 0.05)
        if m in r:
            try:
                global_raw = os.read(m, 65536)
                raw += global_raw
            except OSError:
                pass
        if ffd in r:
            pending += os.read(ffd, 65536)
    *lines, pending = pending.split(b'\n')
    out = []
    for l in lines:
        wid, _, text = l.decode('utf-8', 'replace').partition('\t')
        out.append({'42:c': 'c:', '42:s': 's:', '42': ''}.get(wid, wid + '?') + text)
    return out

def key(seq, wait=1.2):
    os.write(m, seq)
    return pump(wait)

def held(seq, times):
    for _ in range(times):           # (closer together than the 150 ms quiet)
        os.write(m, seq)
        pump(0.04)
    return pump(1.2)

def check(name, got, want):
    global fails
    ok = got == want
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else ' (got %r, want %r)' % (got, want)))
    fails += not ok

def check_in(name, got, want):
    global fails
    ok = any(want in g for g in got)
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else ' (got %r, want %r in it)' % (got, want)))
    fails += not ok

LEFT, RIGHT, UP, DOWN = b'\x1b[D', b'\x1b[C', b'\x1b[A', b'\x1b[B'
HOME, END, DELETE = b'\x1b[H', b'\x1b[F', b'\x1b[3~'
CLEFT, CRIGHT = b'\x1b[1;5D', b'\x1b[1;5C'

if mode == 'plain':
    check_in('the prompt is said', pump(2.5), '$')
    # output reading as before
    check_in('output is said', key(b'echo one\r'), 'one')
    key(b'echo two\r')
    # the history: the new command line once, without the prompt
    check('Up: the command line from the history', key(UP), ['echo two'])
    check('Up again: the one before (bash redraws only "one")', key(UP), ['echo one'])
    check('Down', key(DOWN), ['echo two'])
    check('Down past the newest: an empty line, "blank"', key(DOWN), [''])
    check('Down with nothing more: nothing changes, nothing said', key(DOWN), [])
    # typed letters: once, as the echo
    check('a typed letter is said once', key(b'x'), ['x'])
    check('Backspace: the character it deleted', key(b'\x7f'), ['c:x'])
    check('Backspace at the start: nothing', key(b'\x7f'), [])
    key(b'echo hello world')
    check('Home: the character at the cursor', key(HOME), ['c:e'])
    check('Left at the start: nothing (the cursor stays)', key(LEFT), [])
    check('Right: the character now at the cursor', key(RIGHT), ['c:c'])
    check('End: blank past the end', key(END), ['c:'])
    check('Right at the end: nothing', key(RIGHT), [])
    check('Ctrl+Left: the word moved over', key(CLEFT), ['world'])
    check('Ctrl+Left again', key(CLEFT), ['hello'])
    check('Left onto a space: "space"', key(LEFT), ['c:space'])
    check('Ctrl+Right: the word moved over', key(CRIGHT), ['hello'])
    check('Alt+F (forward-word)', key(b'\x1bf'), ['world'])
    check('Alt+B (backward-word)', key(b'\x1bb'), ['world'])
    check('Ctrl+A: the character at the cursor', key(b'\x01'), ['c:e'])
    check('Ctrl+F: the next one', key(b'\x06'), ['c:c'])
    check('Ctrl+E: blank', key(b'\x05'), ['c:'])
    check('Backspace: the deleted character', key(b'\x7f'), ['c:d'])
    check('Left held down: read once, when it stops', held(LEFT, 3), ['c:o'])
    check('Delete: the character now at the cursor', key(DELETE), ['c:r'])
    check('... the line is right on the screen too (Ctrl+Shift+End)', key(b'\x1b[1;6F'), ['$ echo hello wrl'])
    key(END)
    check('Delete at the end: nothing', key(DELETE), [])
    check('Backspace held down: what it deleted, once', held(b'\x7f', 3), ['wrl'])
    key(b'\x15')                         # (Ctrl+U: an empty line)
    # no echo (a password): the keys say nothing
    key(b'read -s pw\r')
    check('no echo: Left says nothing', key(LEFT), [])
    check('no echo: Backspace says nothing', key(b'\x7f'), [])
    check('no echo: typed letters say nothing', key(b'secret'), [])
    key(b'\r')
    check_in('output after that is said again', key(b'echo done\r'), 'done')
    check('Up after a command: its line', key(UP), ['echo done'])
    key(b'\x15')
    # no markers, after Ctrl+L: until 1.15.0 the whole row was read, prompt and
    # all; (1.16.0) my-term kept the prompt it saw when bash waited for a line
    key(b'\x03')                     # (Ctrl+C: the history starts again)
    key(b'\x0c')
    check('(1.16.0) no markers: after Ctrl+L the prompt seen before is found again, Up reads only the command',
          key(UP), ['echo done'])
    key(b'\x15')
    # the alternate screen (1.5.0) as before: a typed letter on the cursor's line
    key(b"printf '\\033[?1049hfull screen\\n'; read -r a; printf '\\033[?1049l'\r")
    check('alternate screen: a typed letter is said (what the key changed)', key(b'q'), ['q'])
    check('alternate screen: its output isn\'t read as it comes',
          [g for g in key(b'\r') if 'full screen' in g], [])
    check_in('back on the normal screen: output is said', key(b'echo back\r'), 'back')
    check('(1.19.0) a MY_TERM_CHANNEL that isn\'t the xterm\'s is not taken: xterm is asked (DECRQM)',
          [b'\x1b[?1010$p' in raw], [True])
elif mode in ('click', 'opts', 'chan'):
    # (1.15.0) clicks: what my-reader writes to my-term's fifo (the pointer in
    # xterm's text window: cells of 9 x 18, a border of 2) and what my-term says
    cfifo = os.path.join(work, 'my-term.42')
    clock = [100000]                 # (the X server's time, ms)

    # (1.16.0) the text window as my-reader sees it: its size, where the text
    # starts (OX, OY), where in a cell the pointer is (DX, DY), xterm's scroll
    # bar (SBX, SBY, SBW, SBH; 0: none)
    geo = {}
    def plain():
        geo.update(w=80 * 9 + 4, h=24 * 18 + 4, ox=2, oy=2, dx=4, dy=9, sb=(0, 0, 0, 0))
    plain()

    def line(text):
        fd = os.open(cfifo, os.O_WRONLY | os.O_NONBLOCK)
        os.write(fd, (text + '\n').encode())
        os.close(fd)

    def send(what, r, c, button=1, state=0, x=None, old=False):
        x = geo['ox'] + c * 9 + geo['dx'] if x is None else x
        y = geo['oy'] + r * 18 + geo['dy']
        l = '%s %d %d %d %d %d %d' % (what, x, y, geo['w'], geo['h'], clock[0], state)
        line(l if old else l + ' %d %d %d %d %d' % ((button,) + geo['sb']))

    def click(row, col, n=1, row2=None, col2=None, state=0, button=1, x=None, old=False, wait=0.8):
        """N clicks at ROW, COL (the last one let go at ROW2, COL2: a drag)"""
        for i in range(n):
            clock[0] += 60
            send('P', row, col, button, state, x, old)
            clock[0] += 60
            last = i == n - 1 and row2 is not None
            send('R', row2 if last else row, col2 if last else col, button, state, x, old)
        clock[0] += 1000             # (the next click is a click of its own)
        return pump(wait)

    def config(border=2, save=1024, tty_output=1, key_=0, multi=250, cc='-'):
        line('C %d %d %d %d %d %s' % (border, save, tty_output, key_, multi, cc))

    def bar(button, y):
        """BUTTON pressed and let go on the scroll bar, Y pixels down in it"""
        for what in 'PR':
            clock[0] += 60
            line('%s 5 %d %d %d %d 0 %d %d %d %d %d' % ((what, y, geo['w'], geo['h'], clock[0], button) + geo['sb']))
        clock[0] += 1000
        return pump(0.3)

    screen60 = b"printf '\\033[H\\033[2J'; seq -f 'line %g' 1 60; "
    pump(2.5)
    check('the click fifo is there while my-term runs', [stat.S_ISFIFO(os.stat(cfifo).st_mode)], [True])
    if mode == 'opts':
        config()                     # (xrdb's: saveLines 1024, no charClass, 250 ms)
        # (40 lines, the path line and the prompt: lines 1 to 18 scrolled off, 3 kept)
        key(b"printf '\\033[H\\033[2J\\033[3J'; seq -f 'line %g' 1 40; printf 'path/to-file.txt end\\n'\r", 2)
        # (a click is read after -xrm's 900 ms: waits of 1.5 s)
        check('(1.17.0) xterm -cc from its command line wins over xrdb\'s', click(22, 6, n=2, wait=1.5),
              ['s:path/to-file.txt'])
        click(5, 5, button=4)
        check('... -sl 3: the wheel goes back only 3 lines', click(0, 2, wait=1.5), ['line 16'])
        for i in range(2):           # (two clicks 700 ms apart: a double click with -xrm's 900 ms)
            clock[0] += 60
            send('P', 0, 2)
            clock[0] += 60
            send('R', 0, 2)
            clock[0] += 640
        clock[0] += 2000
        check('... -xrm "XTerm*vt100.multiClickTime: 900": clicks 700 ms apart are a double click',
              pump(1.5), ['s:line'])
        os.killpg(proc.pid, signal.SIGTERM)  # (the fake xterm and my-term)
        proc.wait(5)
        sys.exit(1 if fails else 0)
    if mode == 'chan':
        def say(text):
            xt.send(text.encode())
            pump(0.3)
        say('V 0 1024 0')
        check('(1.19.0) with xterm\'s channel my-term doesn\'t ask it (DECRQM)', [b'$p' in raw], [False])
        check_in('... the program gets no MY_TERM_CHANNEL', key(b'echo ch=${MY_TERM_CHANNEL-none}\r'), 'ch=none')
        check_in('... nor the socket', key(b'echo so=$(ls -l /proc/$$/fd | grep -c socket)\r'), 'so=0')
        screen = b"printf '\\033[H\\033[2J\\033[3J'; seq -f 'line %g' 1 60\r"
        key(screen, 2)               # (the screen shows from line 38 on)
        click(5, 5, button=4)
        check('... the wheel isn\'t counted (xterm didn\'t say it scrolled)', click(0, 2), ['line 38'])
        say('V -7 1024 0')
        check('... scrolled back 7 lines, as xterm says', click(0, 2), ['line 31'])
        say('V 0 1024 0')
        check('... at the bottom again', click(0, 2), ['line 38'])
        say('V -30 20 0')
        check('... saveLines 20 as xterm says: a line further back isn\'t there, nothing said', click(0, 2), [])
        check('... one that is, is read', click(12, 2), ['line 20'])
        say('V 0 1024 0')
        # soft reset: only the modes (the scrolling region)
        key(b"printf '\\033[2;5r\\033[H'\r")
        say('R s %d' % len(raw))
        check('... "Do Soft Reset": the text stays', click(10, 2), ['line 49'])
        key(b"seq -f 'soft %g' 1 40\r", 2)
        check('... the scrolling region is gone (all the screen scrolled)', click(10, 2), ['soft 28'])
        # full reset with the cursor at the top: the case that couldn't be seen
        key(screen, 2)
        key(b"printf '\\033[H'; read -r a\r")
        say('R h %d' % len(raw))
        check('... "Do Full Reset" with the cursor at the top: the copy is cleared', click(5, 2), [''])
        say('V -7 1024 0')
        check('... the lines saved before it are still read', click(0, 2), ['line 32'])
        say('V 0 1024 0')
        key(b'\r')
        # output xterm got to only after the reset
        key(screen, 2)
        key(b"printf '\\033[Hold text'; read -r a\r")
        n0 = len(raw)
        key(b"\r")
        key(b"printf '\\033[Hnew text\\033[K'; read -r a\r")
        said = (xt.send(('R h %d' % n0).encode()), pump(0.5))[1]
        check('... a reset while output was on its way: what came after it is there',
              click(0, 2), ['new text'])
        check('... what was before it is not', click(12, 2), [''])
        check('... and it isn\'t said again', said, [])
        key(b'\r')
        key(screen, 2)
        say('R c %d' % len(raw))
        say('V -7 1024 0')
        check('... "Reset and Clear Saved Lines": the saved lines are gone', click(0, 2), [])
        say('V 0 1024 0')
        check('... the screen is blank', click(10, 2), [''])
        # the alternate screen
        key(b"printf '\\033[?1049h\\033[Hleft on it'; sleep 0.3; printf '\\033[?1049l\\033[H\\033[2Jnormal one\\n'\r", 2)
        check('... after a full-screen program: the normal screen', click(0, 2), ['normal one'])
        say('A 1 %d' % len(raw))
        check('... "Show Alternate Screen": what the program left there', click(0, 2), ['left on it'])
        say('A 0 %d' % len(raw))
        check('... and the normal one again', click(0, 2), ['normal one'])
        say('V 0 1024 1')
        check_in('... "Enable Alternate Screen Switching" off: a program stays on the normal screen, its output is said',
                 key(b"printf '\\033[?1049hstill normal\\033[?1049l\\n'\r"), 'still normal')
        say('V 0 1024 0')
        xt.close()                   # (as if it had gone: worked out as without it)
        pump(0.3)
        key(screen, 2)
        click(5, 5, button=4)
        check('... the channel gone: the wheel is counted again', click(0, 2), ['line 33'])
        proc.terminate()
        proc.wait(5)
        sys.exit(1 if fails else 0)
    key(b"printf '\\033[H\\033[2J'; printf 'alpha beta_1 gamma\\nsecond line here\\npath/to-file.txt end\\n'\r", 1.5)
    check('a click reads the line clicked', click(1, 3), ['second line here'])
    check('(1.16.0) a line of the 1.15.0 reader (7 fields: the left button) is read too',
          click(1, 3, old=True), ['second line here'])
    check('... the review line went there (Ctrl+Shift+Up: the one above)', key(b'\x1b[1;6A'), ['alpha beta_1 gamma'])
    check('a click past the end of a line reads that line', click(0, 60), ['alpha beta_1 gamma'])
    check('a click on an empty line: an empty text ("blank")', click(10, 5), [''])
    check('a double click: the word, selected (not the line first)', click(0, 8, n=2), ['s:beta_1'])
    check('a triple click: the line, selected', click(0, 2, n=3), ['s:alpha beta_1 gamma'])
    check('a drag over two lines: what it selected', click(0, 6, row2=1, col2=5), ['s:beta_1 gamma second'])
    check('a drag to the left: the same', click(1, 10, row2=1, col2=7), ['s:line'])
    check('a double click on blanks: "space"', click(12, 30, n=2), ['s:space'])
    check('a double click, dragged: whole words', click(0, 8, n=2, row2=1, col2=8),
          ['s:beta_1 gamma second line'])
    check('a click in another window (narrower than the text: a scroll bar): nothing',
          geo.update(w=14) or click(1, 0, x=5), [])
    plain()
    key(b"printf '\\033[?1000h'\r")
    check('the program takes the mouse (mouse tracking): a click says nothing', click(1, 3), [])
    check('... with Shift (xterm selects then) it is read', click(1, 3, state=1), ['second line here'])
    click(1, 3, button=4)            # (1.16.0) the wheel goes to the program: no scrolling
    check('(1.16.0) ... the wheel doesn\'t scroll xterm then', click(1, 3, state=1), ['second line here'])
    key(b"printf '\\033[?1000l'\r")
    check('mouse tracking off again: read', click(1, 3), ['second line here'])
    check('the shell\'s cursor didn\'t move (Ctrl+Shift+End: the prompt line)',
          [g.startswith('$') for g in key(b'\x1b[1;6F')], [True])
    # (1.16.0) the right button extends xterm's selection
    click(0, 8, n=2)
    check('(1.16.0) the right button after a double click: the selection to there, by words',
          click(0, 15, button=3), ['s:beta_1 gamma'])
    check('... before the selection: its start goes there', click(0, 1, button=3), ['s:alpha beta_1 gamma'])
    click(1, 0)
    check('... after a click: from there, by characters', click(1, 5, button=3), ['s:second'])
    check('... with Ctrl (xterm\'s menu): nothing', click(1, 9, button=3, state=4), [])
    # (1.16.0) xterm's character classes: the charClass resource
    check('(1.16.0) a double click by xterm\'s default classes', click(2, 6, n=2), ['s:to'])
    config(cc='45-47:48')
    check('... with charClass 45-47:48 (- . / in words)', click(2, 6, n=2), ['s:path/to-file.txt'])
    config(cc='0x2d:48,46,47:48')
    check('... hexadecimal, a class of its own (.)', click(2, 6, n=2), ['s:path/to-file'])
    config()
    # (1.16.0) another internalBorder (the pointer late in its cell: a border
    # off by 4 pixels would be the next cell)
    geo.update(w=80 * 9 + 10, h=24 * 18 + 10, ox=5, oy=5, dx=7, dy=16)
    config(border=5)
    check('(1.16.0) internalBorder 5 (the resource): the line clicked', click(1, 3), ['second line here'])
    geo.update(w=80 * 9 + 12, h=24 * 18 + 12, ox=6, oy=6)
    config(border=2)
    check('... a border of 6 the resource doesn\'t know (xterm -b 6): from the window\'s size',
          click(1, 3), ['second line here'])
    geo.update(w=80 * 9 + 4 + 5, h=24 * 18 + 4 + 11, ox=2, oy=2)
    check('... a window that isn\'t whole cells (5 and 11 pixels over): the border stays 2',
          click(1, 3), ['second line here'])
    # (1.16.0) xterm's scroll bar on the left (14 pixels and a border of 1 at x -1)
    geo.update(w=15 + 80 * 9 + 4, h=24 * 18 + 4, ox=17, oy=2, sb=(-1, 0, 16, 24 * 18 + 4))
    check('(1.16.0) a scroll bar on the left: the columns are right', click(1, 9), ['second line here'])
    check('... a double click there', click(0, 8, n=2), ['s:beta_1'])
    check('... a click on the scroll bar itself says nothing', click(1, 0, x=5), [])
    plain()
    # (1.16.0) the scrollback: 60 lines, 37 of them scrolled off
    key(b"printf '\\033[H\\033[2J'; seq -f 'line %g' 1 60\r", 2)
    check('(1.16.0) scrollback: at the bottom the screen\'s line', click(0, 2), ['line 38'])
    click(5, 5, button=4)
    check('... the wheel up (5 lines): the line xterm shows there', click(0, 2), ['line 33'])
    line('K U 1')
    check('... Shift+Page Up (half a screen more)', click(0, 2), ['line 21'])
    click(5, 5, button=5, state=4)
    check('... Ctrl+wheel down (half a screen)', click(0, 2), ['line 33'])
    check('... a double click there', click(0, 1, n=2), ['s:line'])
    check('... a drag there', click(0, 0, row2=1, col2=6), ['s:line 33 line 34'])
    check('... the right button there', click(1, 7, button=3), ['s:line 33 line 34'])
    click(5, 5, button=5)
    click(5, 5, button=5)
    check('... the wheel down to the bottom (not past it)', click(0, 2), ['line 38'])
    click(5, 5, button=4)
    key(b'\r')
    check('... output brings xterm to the bottom', click(0, 2), ['line 39'])
    geo.update(w=15 + 80 * 9 + 4, ox=17, sb=(-1, 0, 16, 24 * 18 + 4))
    bar(3, 180)
    check('... the scroll bar\'s right button: 10 lines back (180 pixels, rows of 18)', click(0, 2), ['line 29'])
    bar(1, 90)
    check('... its left button: 5 forward', click(0, 2), ['line 34'])
    bar(2, 0)
    check('... its middle button at the top: the first line', click(0, 2), ['line 1'])
    bar(2, 24 * 18 + 4)
    check('... at the bottom: the screen', click(0, 2), ['line 39'])
    plain()
    config(tty_output=0)
    click(5, 5, button=4)
    key(b'\r')
    check('(1.17.0) ... without scrollTtyOutput, scrolled back (5) and output came: still 5 back, the lines moved on',
          click(0, 2), ['line 35'])
    config()
    key(b'\r')
    check('... output (scrollTtyOutput again): the bottom, read again', click(0, 2), ['line 41'])
    click(5, 5, button=2, state=8)
    click(5, 5, button=4)
    check('... Alt+middle click (clear-saved-lines): no scrollback any more, the screen blank (1.19.0: xterm resets it too)',
          click(0, 2) + click(9, 2), ['', ''])
    # (1.19.0) RIS clears the saved lines too, DECSTR only the modes
    key(screen60 + b"printf '\\033c'; echo after ris\r", 2)
    click(5, 5, button=4)
    check('(1.19.0) ... ESC c (reset): the saved lines are gone too', click(0, 2), ['after ris'])
    key(b"printf '\\033[2;4r\\033[!p'; " + screen60 + b'\r', 2)
    check('... ESC [ ! p (soft reset): the scrolling region is gone', click(0, 2), ['line 38'])
    config()
    key(b"seq -f 'more %g' 1 30; printf '\\033[3J'\r", 2)
    click(5, 5, button=4)
    check('... ESC [3J erases it too: the wheel stays at the bottom',
          [g.startswith('more') for g in click(0, 2)], [True])
    # (1.17.0) a line that wraps over two rows (alpha, 95 zeros, omega: 107
    # cells), a row of 80 that doesn't (a new line after it), then "next"
    key(b"printf '\\033[H\\033[2J'; printf 'alpha %095d omega\\n%080d\\nnext\\n' 0 0\r", 1.5)
    whole = 'alpha ' + '0' * 95 + ' omega'
    check('(1.17.0) a triple click on the second row of a line that wraps: the whole line, as xterm selects it',
          click(1, 3, n=3), ['s:' + whole])
    check('... on its first row too', click(0, 2, n=3), ['s:' + whole])
    check('... a double click\'s word goes on over the wrap', click(1, 2, n=2), ['s:' + '0' * 95])
    check('... a drag over the wrap: no space put in', click(0, 78, row2=1, col2=1), ['s:0000'])
    check('... a full row that didn\'t wrap: a triple click only that row', click(2, 5, n=3), ['s:' + '0' * 80])
    check('... a drag from it to the next row: a space between', click(2, 78, row2=3, col2=1), ['s:00 ne'])
    # (1.17.0) more than 4096 saved lines (until 1.16.0 the most kept)
    config(save=5000)
    key(b"printf '\\033[H\\033[2J\\033[3J'; seq -f 'n%g' 1 5100\r", 6)
    geo.update(w=15 + 80 * 9 + 4, ox=17, sb=(-1, 0, 16, 24 * 18 + 4))
    bar(2, 0)
    check('(1.17.0) saveLines 5000: the scroll bar\'s middle button at the top shows the first of 5000 kept',
          click(0, 2), ['n78'])
    plain()
    config()
    check('(1.17.0) as it starts my-term asks xterm whether scrollTtyOutput and scrollKey are on (DECRQM)',
          [b'\x1b[?1010$p\x1b[?1011$p' in raw], [True])
    # (1.17.0) xterm's menus (a Ctrl click): my-term asks xterm what they
    # changed; here the answers of an xterm that was reset ("Do Full Reset")
    # with scrollTtyOutput turned off
    key(b"printf '\\033[H\\033[2J'; echo before reset\r", 1.5)
    n0 = len(raw)
    click(5, 5, state=4, wait=1.3)
    check('(1.17.0) after a Ctrl click (a menu) my-term asks xterm its modes, the screen shown, its cursor',
          [b'\x1b[?1010$p' in raw[n0:], b'\x1b[?47$p' in raw[n0:], b'\x1b[?6n' in raw[n0:]], [True, True, True])
    n0 = len(raw)
    os.write(m, b'\x1b[?1010;2$y\x1b[?1011;2$y\x1b[?47;2$y\x1b[?1;1R')
    pump(0.8)
    check('... the answers don\'t reach the shell', [b'$y' in raw[n0:], b'1R' in raw[n0:]], [False, False])
    check('... xterm\'s cursor at the top, ours not: it was reset, the copy is cleared', click(1, 2), [''])
    click(5, 5, button=4)
    check('... scrolled back over lines from before the reset: nothing said (they may be gone)', click(0, 2), [])
    click(5, 5, button=5)
    check_in('... back at the bottom: read again', key(b'echo after reset\r'), 'after reset')
    key(b'seq 1 30\r', 1.5)
    click(5, 5, button=4)
    key(b'\r')
    check('... scrollTtyOutput off as xterm said (not as the C line): output leaves it 5 lines back',
          click(0, 2), ['4'])
    proc.terminate()
    proc.wait(5)
    check('the fifo goes when my-term ends (SIGTERM, as when xterm closes: SIGHUP)',
          [os.path.exists(cfifo)], [False])
elif mode in ('bashpc', 'ashps1', 'ashuserenv'):
    def marked(word):
        """the last WORD (the prompt) between the last 133;A and 133;B"""
        a, o, b = raw.rfind(b'\x1b]133;A'), raw.rfind(word), raw.rfind(b'\x1b]133;B')
        return 0 <= a < o < b
    pump(2.5)
    if mode == 'bashpc':
        check('(1.16.0) bash: PROMPT_COMMAND set in ~/.bashrc without ours: the marks around the own prompt',
              [marked(b'own ')], [True])
        key(b'echo one\r')
        key(b'\x0c')
        check('... after Ctrl+L Up reads only the command', key(UP), ['echo one'])
        key(b'\x03')
        key(b"PROMPT_COMMAND=\"PS1='late> '\"\r")
        key(b'\r')
        check('... PROMPT_COMMAND set at the prompt (it sets PS1): marks again from the next prompt on',
              [marked(b'late> ')], [True])
        check_in('... the DEBUG trap keeps $?', key(b'false; echo st=$?\r'), 'st=1')
        check_in('... and $_', key(b'echo a b >/dev/null; echo last=$_\r'), 'last=b')
        # (1.17.0) a DEBUG trap of the user's: ours goes in front of it
        key(b"trap 'ut=$((ut+1))' DEBUG\r")
        key(b'true\r')
        key(b'true\r')
        check_in('(1.17.0) ... a DEBUG trap set at the prompt: ours is put in front of it',
                 key(b'trap -p DEBUG\r'), '__my_prompt_marks_trap')
        check_in('... the user\'s still runs', key(b'echo ut=$((ut>0))x\r'), 'ut=1x')
        check_in('... $? kept through both', key(b'false; echo st2=$?\r'), 'st2=1')
        check_in('... and $_', key(b'echo c d >/dev/null; echo last2=$_\r'), 'last2=d')
        key(b"PROMPT_COMMAND=\"PS1='late2> '\"\r")
        key(b'\r')
        key(b'\r')
        check('... PROMPT_COMMAND dropped as well: the chained trap puts the marks back',
              [marked(b'late2> ')], [True])
        check_in('... a DEBUG trap the user sets in ~/.bashrc (bash-preexec) is kept',
                 key(b"bash --rcfile rc2 -i\r", 2.5), 'mine')
        key(b'exit\r')
    elif mode == 'ashps1':
        key(b"PS1='late> '\r")
        key(b'echo one\r')
        check('(1.16.0) ash: a PS1 set at the prompt is without marks',
              [raw.rfind(b'late> ') > raw.rfind(b'\x1b]133;B')], [True])
        key(b'\x0c')
        check('... after Ctrl+L my-term finds the prompt itself: Up reads only the command', key(UP), ['echo one'])
        key(b'\x03')
        key(b'echo two\r')
        key(b'\x0c')
        key(b'abc')
        check('... Home after Ctrl+L: the command line\'s first character', key(HOME), ['c:a'])
        key(b'\x03')
    else:
        check('(1.16.0) ash: an ENV of the user\'s own set before is read from ours (its PS1, with the marks)',
              [marked(b'userenv> ')], [True])
        check_in('... its variables are there', key(b'echo got=$USERENV\r'), 'got=yes')
elif mode == 'zsh':
    first = pump(3)
    key(b'echo one\r')
    key(b'echo two\r')
    key(b'\x0c')
    check('zsh: after Ctrl+L Up reads only the command (the marks around the own prompt)',
          key(UP), ['echo two'])
    check('zsh: the own prompt is there with the marks', [b'own ' in raw, b'\x1b]133;B\x07' in raw], [True, True])
    key(b'\x03')
    zps1 = subprocess.run(['zsh', '-f', '-c', '. "$1"; print -r -- "$PS1"', 'x', os.path.join(work, 'zshrc')],
                          env=env, capture_output=True).stdout.decode()
    check('zsh: an inherited bash-style PS1 becomes a zsh prompt', ['%n@%m' in zps1, '\\u' in zps1], [True, False])
elif mode == 'zshclock':
    pump(3)
    key(b'echo one\r')
    key(b'\x0c')
    check('(1.17.0) a prompt without marks that changes as Ctrl+L draws it again: Up reads only the command',
          key(UP), ['echo one'])
    key(b'\x03')
    key(b'abc')
    key(b'\x0c')
    check('... Ctrl+A after Ctrl+L with a command line typed: its first character', key(b'\x01'), ['c:a'])
    check('... the prompt did change', [b'aa %' in raw and b'bb %' in raw], [True])
    key(b'\x03')
elif mode in ('zshwidth', 'zshdigits', 'zshfolder'):
    pump(3)
    key(b'echo one\r')
    if mode == 'zshfolder':
        key(b'w=/home\r')            # (two prompts seen: "at " and " % " the same)
    key(b'abc def')
    key(b'\x0c')
    check('(1.19.0) ' + {
        'zshwidth': 'a prompt of another width, the cursor elsewhere in the command line: Up reads only the command',
        'zshdigits': 'a prompt with a longer number (9:59, 10:00), another command line: Up reads only the command',
        'zshfolder': 'a prompt with another folder, another command line: Up reads only the command'}[mode],
          key(UP), ['w=/home' if mode == 'zshfolder' else 'echo one'])
    key(b'\x03')
elif mode == 'dash':
    pump(2)
    pid = [p for p in os.listdir('/proc') if p.isdigit() and
           os.path.exists('/proc/%s/stat' % p) and open('/proc/%s/stat' % p).read().rsplit(')', 1)[1].split()[1] == str(proc.pid)]
    try:
        open('/proc/%s/syscall' % pid[0]).read()
        hidden = False
    except PermissionError:
        hidden = True
    check('(1.19.0) dash: its /proc/PID/syscall can\'t be read (as another user\'s)', [hidden], [True])
    # output, a pause, more output and the prompt on the same line: the
    # pause isn't the shell waiting (until 1.18.0 the command line was taken
    # to start at the cursor there)
    key(b"printf abc; sleep 2; printf 'def '\r", 3.5)
    check('... a command that pauses isn\'t taken for the shell waiting: Up reads what is after the prompt',
          key(UP), ['^[[A'])
    key(b'\x03')
    check('... and the next prompt too', key(UP), ['^[[A'])
    key(b'\x03')
elif mode == 'mybash':
    first = pump(2.5)
    a, o, b = raw.find(b'\x1b]133;A'), raw.find(b'first> '), raw.find(b'\x1b]133;B')
    check('(1.19.0) the image\'s bash: the first prompt has the marks, with a PROMPT_COMMAND that drops ours and sets PS1 '
          'and a DEBUG trap of the user\'s', [0 <= a < o < b], [True])
    key(b'echo one\r')
    key(b'\x0c')
    check('... after Ctrl+L Up reads only the command', key(UP), ['echo one'])
    key(b'\x03')
    key(b'false\r')
    check_in('... $? stays the command\'s', key(b'echo st=$?\r'), 'st=1')
    n0 = len(raw)
    key(b"PROMPT_COMMAND=\"PS1='late> '\"\r")
    got = raw[n0:]
    check('... set at the prompt: the very next prompt has them',
          [0 <= got.find(b'\x1b]133;A') < got.rfind(b'late> ') < got.rfind(b'\x1b]133;B')], [True])
    n0 = len(raw)
    key(b'readonly PS1; PROMPT_COMMAND=\r')
    key(b'\r')
    check('... a readonly PS1: no error', [b'readonly variable' in raw[n0:]], [False])
    n0 = len(raw)
    key(b"unset -f __my_prompt_marks_ps1; trap - DEBUG; " + sys.argv[4].encode() + b" --norc --noprofile\r", 2)
    key(b"PS1='bare> '\r")
    check('... a bash without prompt-marks.bash: PS1 as it is, no marks',
          [b'bare> ' in raw[n0:], b'133;B' in raw[n0:].split(b"PS1='bare> '", 1)[1]], [True, False])
else:
    # (1.14.0) the prompt is marked (OSC 133): the command line starts where 133;B arrives
    def clean(name, lines):
        check(name, [g for g in lines if '133' in g or '\x1b' in g or '\x07' in g], [])
    first = pump(2.5)
    check('the prompt is said (some text)', [bool(first)], [True])
    clean('the markers are not said', first)
    check_in('output is said', key(b'echo one\r'), 'one')
    key(b'echo two\r')
    check('Up: the command only, without the prompt', key(UP), ['echo two'])
    key(b'\x03')                     # (Ctrl+C: the history starts again)
    key(b'\x0c')                     # (Ctrl+L: the screen is cleared)
    check('after Ctrl+L Up reads only the command', key(UP), ['echo two'])
    check('... Up again', key(UP), ['echo one'])
    check('... Down', key(DOWN), ['echo two'])
    key(b'\x03')
    key(b'\x0c')
    key(b'echo hello world')
    check('after Ctrl+L: Home says the character at the cursor (prompt width right)', key(HOME), ['c:e'])
    check('... End says blank', key(END), ['c:'])
    check('... Ctrl+Left says the word', key(CLEFT), ['world'])
    key(b'\x03')
    key(b'seq 1 40\r', 2)
    check('after the screen scrolled Up still reads only the command', key(UP), ['seq 1 40'])
    key(b'\x03')
    key(b'abc')
    key(b'\x03')                     # (Ctrl+C: a new prompt)
    pump(1)
    check('after Ctrl+C Up reads only the command', key(UP), ['seq 1 40'])
    key(b'\x03')
    whole = key(b'\x1b[1;6H')
    check_in('Ctrl+Shift+Home: the screen copy has the commands', whole, 'seq')
    clean('... and no marker bytes in it', whole)
    if mode in ('bashrc', 'bashrc-array', 'ashenv'):
        check_in('... with the user\'s own prompt (1.15.0)', whole, 'mine' if mode == 'ashenv' else 'own')
    check('the markers reach the terminal unchanged (xterm ignores them)', [b'\x1b]133;B' in raw], [True])
proc.terminate()
try:
    proc.wait(5)
except subprocess.TimeoutExpired:
    proc.kill()
sys.exit(1 if fails else 0)
EOF
# the image's prompt (with the markers) in bash, in BusyBox ash if there is one, and a prompt of two lines
cp "$SRC/desktop/overlay/etc/profile.d/prompt.sh" "$W/prompt.sh"
RC=0
python3 "$W/drive.py" "$W/my-term" "$W" plain || RC=1
mkdir "$W/b" "$W/m" "$W/a" "$W/c" "$W/r" "$W/y" "$W/e" "$W/z" "$W/p" "$W/l" "$W/u" "$W/o" "$W/k" \
	"$W/n" "$W/d" "$W/q" "$W/w1" "$W/w2" "$W/w3"
for d in b m a c r y e z p l u o k n d q w1 w2 w3; do
	cp "$W/inputrc" "$W/prompt.sh" "$SRC/desktop/overlay/usr/lib/my-distro/prompt-marks.bash" \
		"$SRC/desktop/overlay/usr/lib/my-distro/prompt-marks.sh" "$SRC/desktop/overlay/etc/zshrc" "$W/$d/"
done
echo "--- bash with the image's prompt"
python3 "$W/drive.py" "$W/my-term" "$W/b" bash || RC=1
echo "--- bash with a two-line prompt in colours"
python3 "$W/drive.py" "$W/my-term" "$W/m" multi || RC=1
echo "--- (1.15.0) clicks: the line, a word, lines, a drag"
python3 "$W/drive.py" "$W/my-term" "$W/c" click || RC=1
echo "--- (1.19.0) what the image's xterm says itself"
python3 "$W/drive.py" "$W/my-term" "$W/n" chan || RC=1
DASH=$(command -v dash)
if [ -n "$DASH" ] && [ "$(id -u)" != 0 ]; then
	echo "--- (1.19.0) dash, its /proc files closed to my-term (as another user's)"
	install -m 111 "$DASH" "$W/d/dash-closed"
	python3 "$W/drive.py" "$W/my-term" "$W/d" dash "$W/d/dash-closed" || RC=1
else
	echo "SKIP dash (not installed, or run as root)"
fi
MB=${MYBASH:-$HOME/my-distro-build-hw/desktop-out/build/bash-5.2.37/bash}
if [ -x "$MB" ] && grep -q '133;D' "$MB" && "$MB" -c 'exit 0' 2>/dev/null; then
	echo "--- (1.19.0) the image's bash ($MB): it puts the marks in itself"
	python3 "$W/drive.py" "$W/my-term" "$W/q" mybash "$MB" || RC=1
else
	echo "SKIP the image's bash (not built with desktop/patches/bash/0002: set MYBASH=/path/to/bash)"
fi
echo "--- (1.17.0) my-term under a program named xterm with -sl, -cc, -xrm"
python3 "$W/drive.py" "$W/my-term" "$W/o" opts || RC=1
echo "--- (1.15.0) bash with a PS1 of the user's own, PROMPT_COMMAND appended after ours"
python3 "$W/drive.py" "$W/my-term" "$W/r" bashrc || RC=1
# (a bash with a DEBUG trap of the user's own after ours, as bash-preexec in
# ~/.bashrc: the user's is kept; 1.17.0: ours goes in front of it later)
printf '. "%s"\ntrap "echo mine >/dev/null" DEBUG\nt=$(trap -p DEBUG)\ncase $t in *mine*) echo "mine kept" ;; esac\n' \
	"$W/p/prompt-marks.bash" > "$W/p/rc2"
echo "--- (1.16.0) bash with a PROMPT_COMMAND that doesn't keep ours"
python3 "$W/drive.py" "$W/my-term" "$W/p" bashpc || RC=1
if bash -c '((BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] >= 501))'; then
	echo "--- (1.15.0) the same with PROMPT_COMMAND as an array (bash 5.1)"
	python3 "$W/drive.py" "$W/my-term" "$W/y" bashrc-array || RC=1
else
	echo "SKIP PROMPT_COMMAND as an array (bash before 5.1)"
fi
if command -v zsh >/dev/null; then
	echo "--- (1.15.0) zsh with /etc/zshrc and a PS1 of the user's own"
	python3 "$W/drive.py" "$W/my-term" "$W/z" zsh || RC=1
	echo "--- (1.17.0) zsh without marks, a prompt that changes as Ctrl+L draws it again"
	python3 "$W/drive.py" "$W/my-term" "$W/k" zshclock || RC=1
	echo "--- (1.19.0) zsh without marks, prompts of another width as Ctrl+L draws them again"
	python3 "$W/drive.py" "$W/my-term" "$W/w1" zshwidth || RC=1
	python3 "$W/drive.py" "$W/my-term" "$W/w2" zshdigits || RC=1
	python3 "$W/drive.py" "$W/my-term" "$W/w3" zshfolder || RC=1
else
	echo "SKIP zsh (not installed)"
fi
BB=${BUSYBOX:-}
[ -z "$BB" ] && for c in "$(command -v busybox)" "$HOME/my-distro-build-hw/desktop-out/target/bin/busybox"; do
	[ -x "$c" ] && BB=$c && break
done
if [ -n "$BB" ] && "$BB" ash -c 'exit 0' 2>/dev/null; then
	echo "--- BusyBox ash ($BB) with the image's prompt"
	python3 "$W/drive.py" "$W/my-term" "$W/a" ash "$BB" || RC=1
	echo "--- (1.15.0) BusyBox ash with a PS1 without marks and prompt.sh's ENV"
	python3 "$W/drive.py" "$W/my-term" "$W/e" ashenv "$BB" || RC=1
	echo "--- (1.16.0) BusyBox ash with a PS1 set at the prompt (no marks: my-term finds the prompt)"
	python3 "$W/drive.py" "$W/my-term" "$W/l" ashps1 "$BB" || RC=1
	echo "--- (1.16.0) BusyBox ash with an ENV of the user's own"
	python3 "$W/drive.py" "$W/my-term" "$W/u" ashuserenv "$BB" || RC=1
else
	echo "SKIP BusyBox ash (no busybox: set BUSYBOX=/path/to/busybox)"
fi
[ $RC = 0 ] && echo "all passed" || echo "some FAILED"
exit $RC
