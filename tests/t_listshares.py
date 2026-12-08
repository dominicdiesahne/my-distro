#!/usr/bin/python3
"""Host-level test of list-shares over SMB 1 (1.16.0), against the pretend
old server tests/smb1_fake.py on a high port of 127.0.0.1: no VM, no root.
python3 tests/t_listshares.py
(The SMB 2 way is checked against a real Samba in tests/t_pkg.py.)"""
import os, socket, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, '..', 'desktop', 'overlay', 'usr', 'lib', 'my-distro', 'list-shares')
FAKE = os.path.join(HERE, 'smb1_fake.py')
bad = 0


def check(name, ok, got=''):
    global bad
    print(('ok   ' if ok else 'FAIL ') + name + ('' if ok else '\n     got: %r' % (got,)))
    bad += not ok


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


def fake(*opts):
    """the pretend server on a free port: (process, port)"""
    port = free_port()
    p = subprocess.Popen([sys.executable, FAKE, '127.0.0.1', str(port), '60'] + list(opts),
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    end = time.time() + 10
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    return p, port


def run(port, *args, password=None):
    """list-shares ARGS against the port: (exit code, stdout lines, stderr)"""
    r = subprocess.run([sys.executable, LIST] + list(args), input=password, capture_output=True, text=True,
                       timeout=60, env=dict(os.environ, MY_SHARES_PORT=str(port)))
    return r.returncode, r.stdout.splitlines(), r.stderr


def stop(p):
    p.terminate()
    try:
        out = p.communicate(timeout=5)[0]
    except subprocess.TimeoutExpired:
        p.kill()
        out = ''
    return out


WANT = ['files', 'Public Docs']

# as a guest, srvsvc over the named pipe
p, port = fake()
rc, out, err = run(port, '127.0.0.1')
check('SMB 1 only, as a guest: the folders (no IPC$, printer, hidden$)', rc == 0 and out == WANT, (rc, out, err))
rc, out, err = run(port, '--with-protocol', '127.0.0.1')
check('--with-protocol: "protocol: SMB 1" first, then the folders', rc == 0 and out == ['protocol: SMB 1'] + WANT,
      (rc, out, err))
rc, out, err = run(port, '--probe', '127.0.0.1')
check('--probe: SMB 1', rc == 0 and out == ['SMB 1'], (rc, out, err))
log = stop(p)
check('the SMB 2 question came first, then SMB 1 (srvsvc)', log.find('SMB 2 question') < log.find('dialects')
      and 'open \\srvsvc' in log, log)

# a user and password (NTLMv2 inside SPNEGO)
p, port = fake('--user', 'anna:Geheim 1')
rc, out, err = run(port, '--with-protocol', '127.0.0.1', 'anna', password='Geheim 1\n')
check('SMB 1 with the right password: the folders', rc == 0 and out == ['protocol: SMB 1'] + WANT, (rc, out, err))
rc, out, err = run(port, '--with-protocol', '127.0.0.1', 'anna', password='wrong\n')
check('... a wrong password: exit code 2, the protocol line still there', rc == 2 and out == ['protocol: SMB 1'],
      (rc, out, err))
rc, out, err = run(port, '127.0.0.1')
check('... as a guest: exit code 2 (wants a user)', rc == 2 and out == [], (rc, out, err))
rc, out, err = run(port, '127.0.0.1', 'WORKGROUP\\anna', password='Geheim 1\n')
check('... with a domain in the user name', rc == 0 and out == WANT, (rc, out, err))
stop(p)

# no SPNEGO: the challenge comes with the negotiate answer
p, port = fake('--plain', '--user', 'bob:pw')
rc, out, err = run(port, '127.0.0.1', 'bob', password='pw\n')
check('SMB 1 without SPNEGO, right password: the folders', rc == 0 and out == WANT, (rc, out, err))
rc, out, err = run(port, '127.0.0.1', 'bob', password='nope\n')
check('... a wrong password: exit code 2', rc == 2, (rc, out, err))
stop(p)
p, port = fake('--plain')
rc, out, err = run(port, '127.0.0.1')
check('SMB 1 without SPNEGO, as a guest', rc == 0 and out == WANT, (rc, out, err))
stop(p)

# no srvsvc: the RAP NetShareEnum of \PIPE\LANMAN (the answer in several messages)
p, port = fake('--rap', '--many', '30')
rc, out, err = run(port, '127.0.0.1')
check('no srvsvc: RAP lists the folders (in several messages)', rc == 0 and out[:2] == WANT and len(out) == 32
      and 'share029' in out, (rc, out[:5], len(out), err))
stop(p)

# a long srvsvc answer: several fragments, the rest read with READ_ANDX
p, port = fake('--many', '300')
rc, out, err = run(port, '127.0.0.1')
check('a long srvsvc answer (300 more folders, several fragments)', rc == 0 and len(out) == 302
      and out[:2] == WANT and out[-1] == 'share299', (rc, out[:3], len(out), err))
log = stop(p)
check('... the rest was read with READ_ANDX', 'command 0x2e' in log, log[-500:])

# an SMB 1 error to the SMB 2 question (instead of closing the connection)
p, port = fake('--smb1-error')
rc, out, err = run(port, '--with-protocol', '127.0.0.1')
check('an SMB 1 answer to SMB 2: listed over SMB 1', rc == 0 and out == ['protocol: SMB 1'] + WANT, (rc, out, err))
stop(p)

# a server that picks SMB 2 when SMB 1 and 2 are on offer is never used over SMB 1
p, port = fake('--smb2')
rc, out, err = run(port, '--with-protocol', '127.0.0.1')
check('it picks SMB 2 when offered both: not listed over SMB 1 (exit 1)', rc == 1 and 'protocol: SMB 1' not in out
      and 'SMB 2' in err, (rc, out, err))
rc, out, err = run(port, '--probe', '127.0.0.1')
check('... --probe says SMB 2 (no vers=1.0 for it)', rc == 0 and out == ['SMB 2'], (rc, out, err))
log = stop(p)
check('... and it never got an SMB 1 sign-in', 'command 0x73' not in log, log)

# signed SMB 1 messages wanted: a user can't be listed (said so), a guest can
p, port = fake('--sign', '--user', 'anna:x')
rc, out, err = run(port, '127.0.0.1', 'anna', password='x\n')
check('the server wants signed SMB 1 messages: exit 1, says so', rc == 1 and 'signed SMB 1' in err, (rc, out, err))
stop(p)

# nobody there
rc, out, err = run(free_port(), '--probe', '127.0.0.1')
check('--probe, nobody listening: exit 1', rc == 1 and out == [], (rc, out, err))
rc, out, err = run(free_port(), '--with-protocol', '127.0.0.1')
check('nobody listening: exit 1, no protocol line', rc == 1 and out == [], (rc, out, err))

sys.exit(1 if bad else 0)
