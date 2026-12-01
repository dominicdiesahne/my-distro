#!/usr/bin/python3
"""Host-level test of find-servers' choice of addresses (1.8.0): no VM needed.
python3 tests/t_findservers.py"""
import fcntl, importlib.machinery, importlib.util, ipaddress, os, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
PATH = os.path.join(HERE, '..', 'desktop', 'overlay', 'usr', 'lib', 'my-distro', 'find-servers')
loader = importlib.machinery.SourceFileLoader('find_servers', PATH)
fs = importlib.util.module_from_spec(importlib.util.spec_from_loader('find_servers', loader))
sys.argv = ['find-servers']
loader.exec_module(fs)

I = ipaddress.IPv4Interface
A = ipaddress.IPv4Address
bad = 0


def check(name, ok):
    global bad
    print(('ok   ' if ok else 'FAIL ') + name)
    bad += not ok


# /24: every other address, in order, none of its own
r = fs.addresses_to_ask([I('192.168.1.10/24')])
check('/24: all 253 other hosts', len(r) == 253 and A('192.168.1.10') not in r and A('192.168.1.255') not in r
      and A('192.168.1.0') not in r and set(r) == set(ipaddress.ip_network('192.168.1.0/24').hosts()) - {A('192.168.1.10')})
r = fs.addresses_to_ask([I('10.0.0.5/22')])
check('/22: all 1021 other hosts', len(r) == 1021)

# /16: the budget, nearest first
r = fs.addresses_to_ask([I('10.1.77.9/16')])
check('/16: 1024 addresses', len(r) == 1024 and len(set(r)) == 1024)
check('/16: nearest first (+1, -1, +2, -2)', r[:4] == [A('10.1.77.10'), A('10.1.77.8'), A('10.1.77.11'), A('10.1.77.7')])
check('/16: all inside the net, none own, none broadcast', all(a in ipaddress.ip_network('10.1.0.0/16') for a in r)
      and A('10.1.77.9') not in r)
check('/16: the farthest is about 512 away', max(abs(int(a) - int(A('10.1.77.9'))) for a in r) <= 512)
# at the edge of the network: only the inside, still the budget
r = fs.addresses_to_ask([I('10.1.0.1/16')])
check('/16 at the edge: 1024 addresses from .0.2 upward', len(r) == 1024 and r[0] == A('10.1.0.2')
      and all(a in ipaddress.ip_network('10.1.0.0/16') for a in r))
r = fs.addresses_to_ask([I('10.0.0.9/8')], budget=100)
check('/8 with a budget of 100', len(r) == 100)

# ARP entries and remembered servers first (also far away), remembered before ARP
known, arp = [A('10.1.200.200')], [A('10.1.3.3'), A('10.9.9.9'), A('10.1.77.9')]
r = fs.addresses_to_ask([I('10.1.77.9/16')], known, arp)
check('/16: remembered first, then ARP', r[:2] == [A('10.1.200.200'), A('10.1.3.3')])
check('/16: other net and own address left out', A('10.9.9.9') not in r and A('10.1.77.9') not in r)
check('/16: budget holds with them, no duplicates', len(r) == 1024 and len(set(r)) == 1024)
r = fs.addresses_to_ask([I('192.168.1.10/24')], [A('192.168.1.99')], [A('192.168.1.5')])
check('/24: remembered and ARP first, still all', r[:2] == [A('192.168.1.99'), A('192.168.1.5')] and len(r) == 253)

# the files: ARP table and the cache
with tempfile.TemporaryDirectory() as d:
    arpf = os.path.join(d, 'arp')
    open(arpf, 'w').write('IP address       HW type     Flags       HW address            Mask     Device\n'
                          '10.1.5.5         0x1         0x2         aa:bb:cc:dd:ee:ff     *        eth0\n'
                          '10.1.6.6         0x1         0x0         00:00:00:00:00:00     *        eth0\n')
    cache = os.path.join(d, 'sub', 'servers')
    fs.CACHE = cache
    os.environ['MY_FIND_ARP'] = arpf
    check('ARP table: complete entries only', fs.arp_neighbours() == [A('10.1.5.5')])
    check('cache missing: nothing remembered', fs.remembered() == [])
    fs.found.update({'10.1.9.9': 'NAS', '10.1.9.10': '10.1.9.10'})
    fs.remember()
    check('cache written and read back', fs.remembered() == [A('10.1.9.9'), A('10.1.9.10')])
    fs.found.clear()
    fs.found['10.1.9.11'] = 'NEW'
    fs.remember()
    check('older ones stay behind the new', fs.remembered() == [A('10.1.9.11'), A('10.1.9.9'), A('10.1.9.10')])
    # the hook, as the VM test uses it
    env = dict(os.environ, MY_FIND_IFACE='10.1.77.9/16', MY_FIND_CACHE=cache)
    out = subprocess.run([sys.executable, PATH, '--targets'], env=env, capture_output=True, text=True).stdout.split()
    check('--targets: remembered, ARP, then nearest', out[:4] == ['10.1.9.11', '10.1.9.9', '10.1.9.10', '10.1.5.5']
          and out[4] == '10.1.77.10' and len(out) == 1024)

# 1.9.0: the background walk of the rest of a big network
with tempfile.TemporaryDirectory() as d:
    fs.CACHE = os.path.join(d, 'c', 'servers')
    fs.found.clear()
    big, mid = [I('10.1.77.9/16')], [I('10.2.0.9/20')]
    t = fs.background_targets(big + [I('192.168.1.5/24'), I('10.0.0.1/8')])
    check('background: only /16 up to /22 (not /24, not /8)', [str(n) for n, _ in t] == ['10.1.0.0/16'])
    addrs = t[0][1]
    check('background: all 65533 other hosts, ascending, none own',
          len(addrs) == 65533 and addrs == sorted(addrs) and A('10.1.77.9') not in addrs)
    check('background: reaches beyond the 1024 of the quick pass',
          set(fs.addresses_to_ask(big)) < set(addrs) and A('10.1.250.250') in addrs)

    # the rate, on a fake clock: 25 addresses, then 0.5 s
    clock, sent = [0.0], []

    def send(a):
        sent.append((a, clock[0]))
        return True

    def pause(secs):
        clock[0] += secs

    n = fs.background_walk(send, pause, big, limit=1000, clock=lambda: clock[0])
    check('rate: 1000 addresses took 20 s (50 per second)', n == 1000 and abs(clock[0] - 20.0) < 0.01)
    check('rate: 25 in one go, never more',
          max(sum(1 for a in sent if a[1] == t0) for t0 in {a[1] for a in sent}) == 25)
    check('walk starts at the network start', sent[0][0] == '10.1.0.1')
    check('progress stored after each chunk', fs.load_progress()['10.1.0.0/16']['done'] == 1000)

    # resume where it stopped
    sent.clear()
    n = fs.background_walk(send, pause, big, limit=50, clock=lambda: clock[0])
    check('resume: goes on after the stored place', n == 50 and sent[0][0] == str(addrs[1000])
          and fs.load_progress()['10.1.0.0/16']['done'] == 1050)
    sent.clear()
    fs.background_walk(send, pause, big + mid, limit=1, clock=lambda: clock[0])
    check('resume: another network has its own place', sent[0][0] == str(addrs[1050]))
    # a full buffer: wait, then ask the same address again
    sent.clear()
    full, t0 = [True], clock[0]

    def send2(a):
        if full[0]:
            full[0] = False
            return False
        sent.append((a, clock[0]))
        return True

    fs.background_walk(send2, pause, big, limit=1, clock=lambda: clock[0])
    check('full send buffer: waits, then asks the same address', len(sent) == 1
          and sent[0][0] == str(addrs[1051]) and sent[0][1] > t0)
    sent.clear()
    check('stops when the starter is gone', fs.background_walk(send, pause, big, alive=lambda: False,
                                                               clock=lambda: clock[0]) == 0 and not sent)
    # a finished network: left alone for 7 days, then walked again
    fs.save_progress({'10.2.0.0/20': {'done': 4093, 'time': int(clock[0])}})
    check('finished lately: nothing to do',
          fs.background_walk(send, pause, mid, limit=5, clock=lambda: clock[0]) == 0)
    sent.clear()
    fs.background_walk(send, pause, mid, limit=1, clock=lambda: clock[0] + 8 * 86400)
    check('finished 8 days ago: again from the start', sent[0][0] == '10.2.0.1')

    # an answer from far away goes into the cache at once, and is asked first next time
    names = b'FARNAS         \x20' + b'\x04\x00'
    rdata = bytes([1]) + names + b'\0' * 46
    pkt = (b'\0\1' + struct.pack('>HHHHH', 0x8400, 0, 1, 0, 0) + b'\x20' + b'CK' + b'A' * 30 + b'\0' +
           struct.pack('>HHIH', 0x21, 1, 0, len(rdata)) + rdata)
    fs.found.clear()
    check('answer from the own address is ignored', not fs.handle_answer(pkt, '10.1.77.9', 137, {'10.1.77.9'}))
    check('answer from the wrong port is ignored', not fs.handle_answer(pkt, '10.1.200.7', 5000, set()))
    check('answer handled', fs.handle_answer(pkt, '10.1.200.7', 137, set()))
    check('found server is in the cache, asked first next time', fs.remembered() == [A('10.1.200.7')]
          and fs.addresses_to_ask(big, fs.remembered())[0] == A('10.1.200.7'))
    fs.found.clear()

# the real command, with the hooks (the addresses go to a file instead of the network)
with tempfile.TemporaryDirectory() as d:
    cache = os.path.join(d, 'sub', 'servers')
    wl = os.path.join(d, 'asked')
    env = dict(os.environ, MY_FIND_IFACE='10.1.77.9/16', MY_FIND_CACHE=cache, MY_FIND_ARP='/dev/null',
               MY_FIND_BG_LOG=wl, MY_FIND_BG_RATE='5000', MY_FIND_BG_LIMIT='3000')

    def bg(**kw):
        return subprocess.run([sys.executable, PATH, '--background'], env=dict(env, **kw),
                              capture_output=True, text=True, timeout=60)

    r = bg()
    asked = open(wl).read().split()
    check('--background: asks 3000 addresses, beyond the first 1024',
          r.returncode == 0 and len(asked) == 3000 and asked[0] == '10.1.0.1' and '10.1.11.100' in asked)
    bg()
    asked2 = open(wl).read().split()
    check('--background again: goes on right after', len(asked2) == 6000
          and ipaddress.ip_address(asked2[3000]) == ipaddress.ip_address(asked[-1]) + 1)
    # the lock: held by someone else, it asks nothing
    open(wl, 'w').close()
    held = open(os.path.join(d, 'sub', 'scan.lock'), 'w')
    fcntl.flock(held, fcntl.LOCK_EX | fcntl.LOCK_NB)
    t0 = time.time()
    r = bg()
    check('lock held: asks nothing, ends at once', r.returncode == 0 and open(wl).read() == ''
          and time.time() - t0 < 10)
    fcntl.flock(held, fcntl.LOCK_UN)
    held.close()
    bg(MY_FIND_BG_LIMIT='10')
    check('lock free again: it walks', len(open(wl).read().split()) == 10)
    # the rate in real time: 200 addresses at 200 per second take about a second
    os.remove(os.path.join(d, 'sub', 'scan-progress'))
    t0 = time.time()
    bg(MY_FIND_BG_RATE='200', MY_FIND_BG_LIMIT='200')
    check('real rate: 200 addresses at 200 per second take 0.8 s or more', time.time() - t0 >= 0.8)

sys.exit(1 if bad else 0)
