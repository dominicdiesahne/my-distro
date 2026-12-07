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
import fcntl, os, pty, select, stat, struct, subprocess, sys, termios, time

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
elif mode == 'zsh':
    # (1.15.0) zsh with the image's /etc/zshrc and a PS1 of the user's own
    # in ~/.zshrc; the inherited bash-style PS1 becomes zsh's
    with open(os.path.join(work, '.zshrc'), 'w') as f:
        f.write('. "%s"\nPS1="own %%~%%# "\n' % os.path.join(work, 'zshrc'))
    env['ZDOTDIR'] = work
    env['PS1'] = r'\[\e]133;A\a\]\u@\h:\w\$ \[\e]133;B\a\]'
    shell = ['zsh', '--no-globalrcs', '-i']
proc = subprocess.Popen([term] + shell, stdin=s, stdout=s,
                        stderr=s, env=env, cwd=work, start_new_session=True)
os.close(s)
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
    # no markers, after Ctrl+L: the command line can't be told from the prompt (1.13.0)
    key(b'\x03')                     # (Ctrl+C: the history starts again)
    key(b'\x0c')
    check('no markers: after Ctrl+L Up reads the whole row, prompt and all', key(UP), ['$ echo done'])
    key(b'\x15')
    # the alternate screen (1.5.0) as before: a typed letter on the cursor's line
    key(b"printf '\\033[?1049hfull screen\\n'; read -r a; printf '\\033[?1049l'\r")
    check('alternate screen: a typed letter is said (what the key changed)', key(b'q'), ['q'])
    check('alternate screen: its output isn\'t read as it comes',
          [g for g in key(b'\r') if 'full screen' in g], [])
    check_in('back on the normal screen: output is said', key(b'echo back\r'), 'back')
elif mode == 'click':
    # (1.15.0) clicks: what my-reader writes to my-term's fifo (the pointer in
    # xterm's text window: cells of 9 x 18, a border of 2) and what my-term says
    cfifo = os.path.join(work, 'my-term.42')
    clock = [100000]                 # (the X server's time, ms)

    def click(row, col, n=1, row2=None, col2=None, state=0, w=80 * 9 + 4, wait=0.8):
        """N clicks at ROW, COL (the last one let go at ROW2, COL2: a drag)"""
        def send(what, r, c):
            fd = os.open(cfifo, os.O_WRONLY | os.O_NONBLOCK)
            os.write(fd, ('%s %d %d %d %d %d %d\n' % (what, 2 + c * 9 + 4, 2 + r * 18 + 9, w,
                                                     24 * 18 + 4, clock[0], state)).encode())
            os.close(fd)
        for i in range(n):
            clock[0] += 60
            send('P', row, col)
            clock[0] += 60
            last = i == n - 1 and row2 is not None
            send('R', row2 if last else row, col2 if last else col)
        clock[0] += 1000             # (the next click is a click of its own)
        return pump(wait)

    pump(2.5)
    check('the click fifo is there while my-term runs', [stat.S_ISFIFO(os.stat(cfifo).st_mode)], [True])
    key(b"printf '\\033[H\\033[2J'; printf 'alpha beta_1 gamma\\nsecond line here\\n'\r", 1.5)
    check('a click reads the line clicked', click(1, 3), ['second line here'])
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
          click(1, 3, w=14), [])
    key(b"printf '\\033[?1000h'\r")
    check('the program takes the mouse (mouse tracking): a click says nothing', click(1, 3), [])
    check('... with Shift (xterm selects then) it is read', click(1, 3, state=1), ['second line here'])
    key(b"printf '\\033[?1000l'\r")
    check('mouse tracking off again: read', click(1, 3), ['second line here'])
    check('the shell\'s cursor didn\'t move (Ctrl+Shift+End: the prompt line)',
          [g.startswith('$') for g in key(b'\x1b[1;6F')], [True])
    proc.terminate()
    proc.wait(5)
    check('the fifo goes when my-term ends (SIGTERM, as when xterm closes: SIGHUP)',
          [os.path.exists(cfifo)], [False])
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
mkdir "$W/b" "$W/m" "$W/a" "$W/c" "$W/r" "$W/y" "$W/e" "$W/z"
for d in b m a c r y e z; do
	cp "$W/inputrc" "$W/prompt.sh" "$SRC/desktop/overlay/usr/lib/my-distro/prompt-marks.bash" \
		"$SRC/desktop/overlay/usr/lib/my-distro/prompt-marks.sh" "$SRC/desktop/overlay/etc/zshrc" "$W/$d/"
done
echo "--- bash with the image's prompt"
python3 "$W/drive.py" "$W/my-term" "$W/b" bash || RC=1
echo "--- bash with a two-line prompt in colours"
python3 "$W/drive.py" "$W/my-term" "$W/m" multi || RC=1
echo "--- (1.15.0) clicks: the line, a word, lines, a drag"
python3 "$W/drive.py" "$W/my-term" "$W/c" click || RC=1
echo "--- (1.15.0) bash with a PS1 of the user's own, PROMPT_COMMAND appended after ours"
python3 "$W/drive.py" "$W/my-term" "$W/r" bashrc || RC=1
if bash -c '((BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] >= 501))'; then
	echo "--- (1.15.0) the same with PROMPT_COMMAND as an array (bash 5.1)"
	python3 "$W/drive.py" "$W/my-term" "$W/y" bashrc-array || RC=1
else
	echo "SKIP PROMPT_COMMAND as an array (bash before 5.1)"
fi
if command -v zsh >/dev/null; then
	echo "--- (1.15.0) zsh with /etc/zshrc and a PS1 of the user's own"
	python3 "$W/drive.py" "$W/my-term" "$W/z" zsh || RC=1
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
else
	echo "SKIP BusyBox ash (no busybox: set BUSYBOX=/path/to/busybox)"
fi
[ $RC = 0 ] && echo "all passed" || echo "some FAILED"
exit $RC
