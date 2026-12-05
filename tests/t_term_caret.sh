#!/bin/bash
# my-term's caret reading on a command line (1.13.0) without a VM: builds
# panel/my-term.c, runs bash through it on a pseudo-terminal (python3's pty)
# with a fake my-reader.say fifo, presses keys and checks what my-term
# sends for each: the character at the cursor, the word moved over, what
# Backspace deleted, the command line from the history, nothing where the
# terminal doesn't echo (a password); typed letters and output as before,
# a review key. Needs gcc, python3 and bash: bash tests/t_term_caret.sh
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
import fcntl, os, pty, select, struct, subprocess, sys, termios, time

term, work = sys.argv[1], sys.argv[2]
fifo = os.path.join(work, 'my-reader.say')
os.mkfifo(fifo, 0o600)
ffd = os.open(fifo, os.O_RDWR | os.O_NONBLOCK)  # (O_RDWR: like my-reader)
m, s = pty.openpty()
fcntl.ioctl(s, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 0, 0))
env = {'PATH': os.environ.get('PATH', '/usr/bin:/bin'), 'HOME': work, 'TERM': 'xterm',
       'XDG_RUNTIME_DIR': work, 'WINDOWID': '42', 'PS1': '$ ', 'LANG': 'C.UTF-8',
       'INPUTRC': os.path.join(work, 'inputrc'), 'HISTFILE': ''}
proc = subprocess.Popen([term, 'bash', '--norc', '--noprofile', '-i'], stdin=s, stdout=s,
                        stderr=s, env=env, cwd=work, start_new_session=True)
os.close(s)
fails = 0
pending = b''

def pump(sec):
    """keeps reading the terminal; what my-term said meanwhile, as
    "text" or "c:char" (a character alone)"""
    global pending
    end = time.time() + sec
    while time.time() < end:
        r, _, _ = select.select([m, ffd], [], [], 0.05)
        if m in r:
            try:
                os.read(m, 65536)
            except OSError:
                pass
        if ffd in r:
            pending += os.read(ffd, 65536)
    *lines, pending = pending.split(b'\n')
    out = []
    for l in lines:
        wid, _, text = l.decode('utf-8', 'replace').partition('\t')
        out.append(('c:' if wid == '42:c' else '' if wid == '42' else wid + '?') + text)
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
# the alternate screen (1.5.0) as before: a typed letter on the cursor's line
key(b"printf '\\033[?1049hfull screen\\n'; read -r a; printf '\\033[?1049l'\r")
check('alternate screen: a typed letter is said (what the key changed)', key(b'q'), ['q'])
check('alternate screen: its output isn\'t read as it comes',
      [g for g in key(b'\r') if 'full screen' in g], [])
check_in('back on the normal screen: output is said', key(b'echo back\r'), 'back')
proc.terminate()
try:
    proc.wait(5)
except subprocess.TimeoutExpired:
    proc.kill()
sys.exit(1 if fails else 0)
EOF
python3 "$W/drive.py" "$W/my-term" "$W"
RC=$?
[ $RC = 0 ] && echo "all passed" || echo "some FAILED"
exit $RC
