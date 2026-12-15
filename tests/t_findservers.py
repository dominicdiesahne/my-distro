#!/usr/bin/python3
"""Host-level test of find-servers' choice of addresses (1.8.0): no VM needed.
The background walk (1.9.0), the session walk (1.10.0), and (1.16.0) the
walk of a network bigger than /16 in /16 pieces, on pretend networks.
python3 tests/t_findservers.py"""
import fcntl, importlib.machinery, importlib.util, ipaddress, json, os, struct, subprocess, sys, tempfile, time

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
    t = fs.background_targets(big + [I('192.168.1.5/24'), I('10.0.0.1/7')])
    check('background: only /8 up to /22 (not /24, not /7)', [str(n) for n, _ in t] == ['10.1.0.0/16'])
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

# 1.16.0: a network bigger than /16 (up to /8) is walked in /16 pieces: the one
# around this computer first, then outward; each piece keeps its own place
with tempfile.TemporaryDirectory() as d:
    fs.CACHE = os.path.join(d, 'c', 'servers')
    N = ipaddress.ip_network
    t0 = time.time()
    t = fs.background_targets([I('10.77.5.9/8')])
    names = [str(n) for n, _ in t]
    check('/8: 256 pieces of a /16, each once (in %.2f s)' % (time.time() - t0),
          len(t) == 256 and set(names) == {str(n) for n in N('10.0.0.0/8').subnets(new_prefix=16)}
          and time.time() - t0 < 2)
    check('/8: the /16 around this computer first, then outward (above, below, ...)',
          names[:5] == ['10.77.0.0/16', '10.78.0.0/16', '10.76.0.0/16', '10.79.0.0/16', '10.75.0.0/16'])
    check('/8: past the lower end only upward', names[-1] == '10.255.0.0/16' and names.index('10.0.0.0/16') < 160)
    a = t[0][1]
    check('/8 piece: all 65536 but the own address, ascending', len(a) == 65535 and a[0] == A('10.77.0.0')
          and a[-1] == A('10.77.255.255') and A('10.77.5.9') not in a and A('10.77.5.10') in a)
    check('/8 piece: around the own address', a[5 * 256 + 8] == A('10.77.5.8') and a[5 * 256 + 9] == A('10.77.5.10')
          and a[5 * 256 + 7:5 * 256 + 11] == [A('10.77.5.7'), A('10.77.5.8'), A('10.77.5.10'), A('10.77.5.11')])
    check('/8 piece: the list and its slices agree', list(a)[1000:1100] == a[1000:1100] and list(a) == sorted(a))
    first_piece = dict(t)[N('10.0.0.0/16')]
    last_piece = dict(t)[N('10.255.0.0/16')]
    check('/8: not the network\'s own first and last address', first_piece[0] == A('10.0.0.1')
          and last_piece[-1] == A('10.255.255.254') and len(first_piece) == 65535)
    t = fs.background_targets([I('172.20.1.1/12')])
    check('/12: 16 pieces, the own one first', len(t) == 16 and str(t[0][0]) == '172.20.0.0/16'
          and str(t[1][0]) == '172.21.0.0/16')
    t = fs.background_targets([I('10.77.5.9/8'), I('10.78.1.1/16')])
    check('a /16 of its own inside the /8: walked once', len(t) == 256
          and [str(n) for n, _ in t].count('10.78.0.0/16') == 1)
    check('nothing bigger than /8', fs.background_targets([I('10.0.0.1/7')]) == [])

    clock, sent = [0.0], []

    def send(a):
        sent.append(a)
        return True

    def pause(secs):
        clock[0] += secs

    wide = [I('10.77.5.9/8')]
    n = fs.background_walk(send, pause, wide, limit=1000, clock=lambda: clock[0])
    check('/8 walk: starts at the start of the own /16 piece, 50 per second', n == 1000 and sent[0] == '10.77.0.0'
          and abs(clock[0] - 20.0) < 0.01 and fs.load_progress()['10.77.0.0/16']['done'] == 1000)
    sent.clear()
    fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0])
    check('/8 walk: goes on where it stopped', sent[0] == str(a[1000]))
    # the own piece walked to the end: the next one outward
    fs.save_progress({'10.77.0.0/16': {'done': 65535, 'time': int(clock[0])}})
    sent.clear()
    fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0])
    check('/8 walk: own piece done, the next one outward (10.78)', sent[0] == '10.78.0.0')
    # half way in the third one: that one goes on
    fs.save_progress({'10.77.0.0/16': {'done': 65535, 'time': int(clock[0])},
                      '10.78.0.0/16': {'done': 65536, 'time': int(clock[0])},
                      '10.76.0.0/16': {'done': 300, 'time': int(clock[0])}})
    sent.clear()
    fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0])
    check('/8 walk: a piece walked in part goes on there', sent[0] == '10.76.1.44')
    # the own piece walked 8 days ago, the next not at all: the new ground first
    fs.save_progress({'10.77.0.0/16': {'done': 65535, 'time': int(clock[0]) - 8 * 86400}})
    sent.clear()
    fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0])
    check('/8 walk: pieces not walked yet before one walked 8 days ago', sent[0] == '10.78.0.0')
    # all walked lately: nothing; all walked 8 days ago: again from the own piece
    every = {str(n): {'done': len(x), 'time': int(clock[0])} for n, x in fs.background_targets(wide)}
    fs.save_progress(every)
    sent.clear()
    check('/8 walk: every piece walked lately: nothing to do',
          fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0]) == 0 and not sent)
    fs.background_walk(send, pause, wide, limit=5, clock=lambda: clock[0] + 8 * 86400)
    check('/8 walk: every piece walked 8 days ago: again, the own one first', sent[0] == '10.77.0.0')
    # a /16 walked before as a network of its own: the /8 goes on where it stopped
    fs.save_progress({'10.77.0.0/16': {'done': 40000, 'time': int(clock[0])}})
    sent.clear()
    fs.background_walk(send, pause, wide, limit=1, clock=lambda: clock[0])
    check('/8 walk: the place of the same /16 walked on its own is kept', sent[0] == str(a[40000]))
    fs.found.clear()

# 1.17.0: likely addresses first on a network walked in pieces; networks
# bigger than /8 only when switched on (big=True)
with tempfile.TemporaryDirectory() as d:
    fs.CACHE = os.path.join(d, 'c', 'servers')
    os.makedirs(os.path.join(d, 'c'))
    open(fs.CACHE, 'w').write('OLD\t10.20.30.40\nFAR\t192.168.9.9\n')
    rf, cf, af = os.path.join(d, 'route'), os.path.join(d, 'resolv'), os.path.join(d, 'arp')
    # a default route through 10.77.0.1 and one through 192.168.1.1 (another net), a route without a router
    open(rf, 'w').write('Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\n'
                        'eth0\t00000000\t01004D0A\t0003\t0\t0\t0\t00000000\n'
                        'eth0\t0000000A\t00000000\t0001\t0\t0\t0\t000000FF\n'
                        'eth1\t0001A8C0\t0101A8C0\t0003\t0\t0\t0\t00FFFFFF\n')
    open(cf, 'w').write('# from DHCP\nnameserver 10.9.8.7\nnameserver 1.1.1.1\nnameserver 10.77.0.1\n')
    open(af, 'w').write('IP address       HW type     Flags       HW address            Mask     Device\n'
                        '10.200.1.1       0x1         0x2         aa:bb:cc:dd:ee:ff     *        eth0\n')
    os.environ.update(MY_FIND_ROUTE=rf, MY_FIND_RESOLV=cf, MY_FIND_ARP=af)
    check('routers from the routing table (with a router only)', fs.gateways() == [A('10.77.0.1'), A('192.168.1.1')])
    check('DNS servers from resolv.conf', fs.name_servers() == [A('10.9.8.7'), A('1.1.1.1'), A('10.77.0.1')])
    wide = [I('10.77.5.9/8')]
    now = fs.likely_now(ipaddress.ip_network('10.0.0.0/8'), {int(A('10.77.5.9'))})
    check('likely now: router, DNS server, found before, ARP, then the router\'s neighbours (no duplicates, '
          'nothing outside)', now[:6] == [A('10.77.0.1'), A('10.9.8.7'), A('10.20.30.40'), A('10.200.1.1'),
                                          A('10.77.0.2'), A('10.77.0.0')]
          and len(now) == 4 + 32 and A('1.1.1.1') not in now and A('192.168.9.9') not in now)
    plan = fs.walk_plan(wide, likely=True)
    keys = [k for k, _ in plan]
    check('/8 plan: likely now, likely of the own /16, the own /16, likely of the rest, the other pieces',
          keys[:5] == [None, 'likely 10.77.0.0/16', '10.77.0.0/16', 'likely 10.0.0.0/8', '10.78.0.0/16']
          and len(keys) == 3 + 256)
    own_l, rest_l = plan[1][1], plan[3][1]
    check('likely of the own /16: 1280, the own /24 first, then outward (6, 4, 7 ...)', len(own_l) == 1280
          and own_l[:6] == [A('10.77.5.1'), A('10.77.5.2'), A('10.77.5.10'), A('10.77.5.100'), A('10.77.5.254'),
                            A('10.77.6.1')] and own_l[10] == A('10.77.4.1') and own_l[-1] == A('10.77.255.254'))
    check('likely of the rest: 255 pieces of 1280, the nearest piece first, never the own piece',
          len(rest_l) == 255 * 1280 and rest_l[0] == A('10.78.0.1') and rest_l[1280] == A('10.76.0.1')
          and all(a is None or not a in ipaddress.ip_network('10.77.0.0/16') for a in rest_l[:20000:7]))
    p2 = fs.walk_plan([I('10.77.5.10/8')], likely=True)
    check('likely: the own address is a gap (None), not asked', p2[1][1][2] is None)
    check('likely: never the network\'s first address', fs.walk_plan([I('10.0.0.9/8')], likely=True)[1][1][0] ==
          A('10.0.0.1') and A('10.0.0.0') not in [a for a in fs.walk_plan([I('10.0.0.9/8')], likely=True)[0][1]])
    check('no likely ones for a /16 (walked whole in 22 minutes)',
          [k for k, _ in fs.walk_plan([I('10.1.77.9/16')], likely=True)] == ['10.1.0.0/16'])

    clock, sent = [0.0], []

    def send(a):
        sent.append(a)
        return True

    def pause(secs):
        clock[0] += secs

    n = fs.background_walk(send, pause, wide, limit=1000, clock=lambda: clock[0], likely=True)
    check('likely walk: router first, the same rate (1000 in 20 s)', n == 1000 and sent[0] == '10.77.0.1'
          and abs(clock[0] - 20.0) < 0.01)
    prog = fs.load_progress()
    check('likely walk: the list of the own /16 keeps its place, the ones of now none',
          prog['likely 10.77.0.0/16']['done'] == 1000 - 36 and None not in prog and 'None' not in prog)
    sent.clear()
    fs.background_walk(send, pause, wide, limit=40, clock=lambda: clock[0], likely=True)
    check('likely walk again: the ones of now again, then on where it stopped',
          sent[0] == '10.77.0.1' and sent[36] == str(own_l[1000 - 36]))
    every = {k: {'done': len(x), 'time': int(clock[0])} for k, x in plan if k}
    fs.save_progress(every)
    sent.clear()
    check('likely walk: everything walked lately: nothing, not even the ones of now',
          fs.background_walk(send, pause, wide, limit=40, clock=lambda: clock[0], likely=True) == 0 and not sent)
    fs.save_progress({})
    sent.clear()
    fs.background_walk(send, pause, [I('10.77.5.10/8')], limit=40, clock=lambda: clock[0], likely=True)
    check('likely walk: a gap is skipped, not asked', '10.77.5.10' not in sent and '10.77.5.100' in sent)

    # bigger than /8: nothing unless big (switched on); in /16 pieces, nearest first, no reserved ones
    check('/7: nothing by default', fs.background_targets([I('10.77.5.9/7')]) == [])
    t0 = time.time()
    t = fs.background_targets([I('10.77.5.9/7')], big=True)
    check('/7 switched on: 512 pieces, the own one first, then outward', len(t) == 512
          and [str(n) for n, _ in t[:3]] == ['10.77.0.0/16', '10.78.0.0/16', '10.76.0.0/16']
          and str(t[-1][0]) == '11.255.0.0/16')
    t = fs.background_targets([I('100.64.0.9/1')], big=True)
    check('/1 switched on: 32768 pieces but 0.x and 127.x (in %.1f s)' % (time.time() - t0),
          len(t) == 32768 - 512 and str(t[0][0]) == '100.64.0.0/16'
          and not any(str(n).startswith(('0.', '127.')) for n, _ in t) and time.time() - t0 < 20)
    t = fs.background_targets([I('192.168.0.9/2')], big=True)
    check('192.0.0.0/2 switched on: not multicast and above', len(t) == 32 * 256
          and not any(int(n.network_address) >> 24 >= 224 for n, _ in t))
    sent.clear()
    fs.save_progress({})
    fs.background_walk(send, pause, [I('10.77.5.9/7')], limit=10, clock=lambda: clock[0])
    check('/7 walk by default: asks nothing', not sent)
    fs.background_walk(send, pause, [I('10.77.5.9/7')], limit=10, clock=lambda: clock[0], big=True)
    check('/7 walk switched on: the own /16 from its start', sent[0] == '10.77.0.0')
    sent.clear()
    fs.save_progress({})
    fs.background_walk(send, pause, [I('10.77.5.9/7')], limit=40, clock=lambda: clock[0], big=True, likely=True)
    check('/7 walk switched on, likely first: router first, then the own /24\'s likely ones',
          sent[0] == '10.77.0.1' and sent[36] == '10.77.5.1')
    del os.environ['MY_FIND_ROUTE'], os.environ['MY_FIND_RESOLV']
    os.environ['MY_FIND_ARP'] = '/dev/null'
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
    # 1.16.0: a pretend /8: the own /16 piece, then the next one outward
    os.remove(os.path.join(d, 'sub', 'scan-progress'))
    open(wl, 'w').close()
    r = bg(MY_FIND_IFACE='10.77.5.9/8', MY_FIND_BG_RATE='50000', MY_FIND_BG_LIMIT='65600', MY_FIND_LIKELY='0')
    asked = open(wl).read().split()
    check('--background on a /8 (no likely addresses first): the own /16 (65535 addresses), then 10.78.0.0/16',
          r.returncode == 0 and len(asked) == 65600 and asked[0] == '10.77.0.0' and asked[65534] == '10.77.255.255'
          and asked[65535] == '10.78.0.0' and '10.77.5.9' not in asked)
    prog = json.load(open(os.path.join(d, 'sub', 'scan-progress')))
    check('... each piece keeps its place', prog['10.77.0.0/16']['done'] == 65535 and prog['10.78.0.0/16']['done'] == 65)
    # 1.17.0: likely addresses first (the default): the router, the DNS server, then .1 .2 .10 .100 .254
    os.remove(os.path.join(d, 'sub', 'scan-progress'))
    open(wl, 'w').close()
    rf, cf = os.path.join(d, 'route'), os.path.join(d, 'resolv')
    open(rf, 'w').write('Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\n'
                        'eth0\t00000000\t01004D0A\t0003\t0\t0\t0\t00000000\n')
    open(cf, 'w').write('nameserver 10.77.0.53\n')
    r = bg(MY_FIND_IFACE='10.77.5.9/8', MY_FIND_BG_RATE='50000', MY_FIND_BG_LIMIT='2000', MY_FIND_ROUTE=rf,
           MY_FIND_RESOLV=cf)
    asked = open(wl).read().split()
    check('(1.17.0) --background on a /8: router, DNS server, router\'s neighbours, then .1 .2 .10 .100 .254 '
          'of the own /24', r.returncode == 0 and asked[:3] == ['10.77.0.1', '10.77.0.53', '10.77.0.2']
          and asked[34:39] == ['10.77.5.1', '10.77.5.2', '10.77.5.10', '10.77.5.100', '10.77.5.254'])
    check('(1.17.0) ... after the 1280 likely ones of the own /16 its plain walk',
          asked[34 + 1280 - 1] == '10.77.255.254' and asked[34 + 1280] == '10.77.0.0' and len(asked) == 2000)
    prog = json.load(open(os.path.join(d, 'sub', 'scan-progress')))
    check('(1.17.0) ... each list keeps its place', prog['likely 10.77.0.0/16']['done'] == 1280
          and prog['10.77.0.0/16']['done'] == 2000 - 34 - 1280)
    # 1.17.0: a network bigger than /8: only when switched on
    os.remove(os.path.join(d, 'sub', 'scan-progress'))
    open(wl, 'w').close()
    sf = os.path.join(d, 'settings')
    open(sf, 'w').write('')
    r = bg(MY_FIND_IFACE='10.77.5.9/7', MY_FIND_SETTINGS=sf, MY_FIND_BG_LIMIT='100')
    check('(1.17.0) --background on a /7, not switched on (the default): asks nothing',
          r.returncode == 0 and open(wl).read() == '')
    open(sf, 'w').write('find_servers = on\n')
    r = bg(MY_FIND_IFACE='10.77.5.9/7', MY_FIND_SETTINGS=sf, MY_FIND_BG_LIMIT='100', MY_FIND_LIKELY='0')
    asked = open(wl).read().split()
    check('(1.17.0) ... switched on (find_servers = on): walks it, the own /16 first',
          r.returncode == 0 and len(asked) == 100 and asked[0] == '10.77.0.0')

# 1.10.0: the walk from the session (--session): off switch, battery, network change,
# the low rate, and stepping aside for the window's walk
with tempfile.TemporaryDirectory() as d:
    sf = os.path.join(d, 'settings')
    for text, want, what in (('', False, 'no line: off'), ('find_servers = off\n', False, 'off'),
                             ('find_servers = on\n', True, 'on'), ('  find_servers=Yes \n', True, 'yes, with spaces'),
                             ('find_servers = off\nfind_servers = on\n', True, 'the last line wins'),
                             ('find_servers = on\nfind_servers = no\n', False, 'the last line wins (no)'),
                             ('find_servers =\n', False, 'empty value: off'), ('theme = teal\n', False, 'other keys only')):
        open(sf, 'w').write(text)
        os.environ['MY_FIND_SETTINGS'] = sf
        os.environ.pop('MY_FIND_AUTO', None)
        check('auto_enabled: %s' % what, fs.auto_enabled() == want)
    os.environ['MY_FIND_AUTO'] = '0'
    open(sf, 'w').write('')
    check('auto_enabled: MY_FIND_AUTO=0 switches it off', not fs.auto_enabled())
    open(sf, 'w').write('find_servers = on\n')
    check('auto_enabled: MY_FIND_AUTO=0 wins over "on" in the settings', not fs.auto_enabled())
    open(sf, 'w').write('')
    os.environ['MY_FIND_AUTO'] = '1'
    check('auto_enabled: MY_FIND_AUTO=1 switches it on', fs.auto_enabled())
    del os.environ['MY_FIND_AUTO']
    del os.environ['MY_FIND_SETTINGS']
    pw = os.path.join(d, 'power')
    for name, typ, status in (('AC', 'Mains', 'Unknown'), ('BAT0', 'Battery', 'Charging')):
        os.makedirs(os.path.join(pw, name))
        open(os.path.join(pw, name, 'type'), 'w').write(typ + '\n')
        open(os.path.join(pw, name, 'status'), 'w').write(status + '\n')
    os.environ['MY_FIND_POWER'] = pw
    check('battery charging: not on battery', not fs.on_battery())
    open(os.path.join(pw, 'BAT0', 'status'), 'w').write('Discharging\n')
    check('battery discharging: on battery', fs.on_battery())
    open(os.path.join(pw, 'BAT0', 'status'), 'w').write('Full\n')
    check('battery full: not on battery', not fs.on_battery())
    os.environ['MY_FIND_POWER'] = os.path.join(d, 'nothing')
    check('no power supplies (a desktop): not on battery', not fs.on_battery())
    del os.environ['MY_FIND_POWER']
    check('network_key changes with the address', fs.network_key([I('10.1.0.9/16')]) != fs.network_key([I('10.1.0.10/16')]))

    state = os.path.join(d, 'st')
    cache = os.path.join(state, 'servers')
    asked_log = os.path.join(d, 'asked')
    win_log = os.path.join(d, 'win')
    ifile = os.path.join(d, 'ifaces')
    base = dict(os.environ, MY_FIND_CACHE=cache, MY_FIND_ARP='/dev/null', MY_FIND_BG_LOG=asked_log,
                MY_FIND_SETTINGS=sf, MY_FIND_POWER=os.path.join(d, 'nothing'), MY_FIND_NET_CHECK='0.2',
                MY_FIND_ROUTE='/dev/null', MY_FIND_RESOLV='/dev/null')
    base.pop('DISPLAY', None)
    base['MY_FIND_AUTO'] = '1'     # (1.10.0: off by default; the tests below switch it on)
    open(sf, 'w').write('')

    def lines(path):
        try:
            return open(path).read().split()
        except OSError:
            return []

    def start(args=('--session',), **kw):
        return subprocess.Popen([sys.executable, PATH] + list(args), env=dict(base, **kw),
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    def until(f, secs=15):
        end = time.time() + secs
        while time.time() < end:
            if f():
                return True
            time.sleep(0.1)
        return False

    def stop(p):
        p.terminate()
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()

    # switched off: it ends at once and asks nothing
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_AUTO='')
    p.wait(10)
    check('--session without "on" anywhere (the default): ends at once, asks nothing',
          p.returncode == 0 and not lines(asked_log))
    open(sf, 'w').write('find_servers = off\n')
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_AUTO='')
    p.wait(10)
    check('--session off in the settings: ends at once, asks nothing', p.returncode == 0 and not lines(asked_log))
    open(sf, 'w').write('')
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_AUTO='0')
    p.wait(10)
    check('--session with MY_FIND_AUTO=0: ends at once, asks nothing', p.returncode == 0 and not lines(asked_log))

    # a network that is too small: nothing, but it stays (the network may change)
    p = start(MY_FIND_IFACE='192.168.1.5/24')
    time.sleep(1.5)
    check('--session on 192.168.1.5/24: asks nothing', p.poll() is None and not lines(asked_log))
    stop(p)
    # (1.17.0) switched on, a network bigger than /8 is walked too (before: nothing)
    p = start(MY_FIND_IFACE='10.0.0.1/7', MY_FIND_BG_RATE='100')
    check('(1.17.0) --session on 10.0.0.1/7, switched on: walks it, the own /16 first',
          until(lambda: len(lines(asked_log)) > 5) and lines(asked_log)[0] == '10.0.0.2')
    stop(p)
    open(asked_log, 'w').close()
    if os.path.exists(os.path.join(state, 'scan-progress')):
        os.remove(os.path.join(state, 'scan-progress'))
    p = start(MY_FIND_IFACE='10.0.0.1/7', MY_FIND_AUTO='')
    p.wait(10)
    check('(1.17.0) --session on 10.0.0.1/7 without "on" (the default): ends at once, asks nothing',
          p.returncode == 0 and not lines(asked_log))
    # 1.16.0: a /8, switched off (the default): still nothing; switched on: the own /16 first
    p = start(MY_FIND_IFACE='10.0.0.1/8', MY_FIND_AUTO='')
    p.wait(10)
    check('--session on a /8 without "on" (the default): ends at once, asks nothing',
          p.returncode == 0 and not lines(asked_log))
    p = start(MY_FIND_IFACE='10.0.0.1/8', MY_FIND_BG_RATE='100')
    check('--session on a /8, switched on: walks the own /16 from its start (not the own address)',
          until(lambda: len(lines(asked_log)) > 5) and lines(asked_log)[0] == '10.0.0.2')
    stop(p)
    open(asked_log, 'w').close()
    if os.path.exists(os.path.join(state, 'scan-progress')):
        os.remove(os.path.join(state, 'scan-progress'))

    # on the battery: pauses
    os.makedirs(os.path.join(d, 'bp', 'BAT0'))
    open(os.path.join(d, 'bp', 'BAT0', 'type'), 'w').write('Battery\n')
    open(os.path.join(d, 'bp', 'BAT0', 'status'), 'w').write('Discharging\n')
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_POWER=os.path.join(d, 'bp'))
    time.sleep(2)
    check('--session on battery: asks nothing', p.poll() is None and not lines(asked_log))
    stop(p)

    # the low rate: 10 per second in chunks of 5, from the network start
    p = start(MY_FIND_IFACE='10.1.77.9/16')
    time.sleep(4)
    stop(p)
    n = len(lines(asked_log))
    check('--session rate: about 10 addresses a second (got %d in 4 s)' % n, 25 <= n <= 50
          and lines(asked_log)[0] == '10.1.0.1')
    check('--session keeps the place', True and
          json.load(open(os.path.join(state, 'scan-progress')))['10.1.0.0/16']['done'] >= 25)

    # pausing on the battery in the middle, going on when it is mains again
    open(asked_log, 'w').close()
    bp = os.path.join(d, 'bp')
    open(os.path.join(bp, 'BAT0', 'status'), 'w').write('Charging\n')
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_POWER=bp, MY_FIND_BG_RATE='100')
    until(lambda: len(lines(asked_log)) > 20)
    open(os.path.join(bp, 'BAT0', 'status'), 'w').write('Discharging\n')
    time.sleep(1)
    n1 = len(lines(asked_log))
    time.sleep(1.5)
    check('--session: stops asking when the battery discharges', len(lines(asked_log)) == n1 and p.poll() is None)
    open(os.path.join(bp, 'BAT0', 'status'), 'w').write('Charging\n')
    check('--session: goes on when on mains again (within 30 s)', until(lambda: len(lines(asked_log)) > n1 + 20, 40))
    stop(p)

    # the network changes: it goes on with the new one; the old one keeps its place
    os.remove(os.path.join(state, 'scan-progress'))
    open(asked_log, 'w').close()
    open(ifile, 'w').write('10.1.77.9/16')
    p = start(MY_FIND_IFACE='@' + ifile, MY_FIND_BG_RATE='100')
    check('--session: walks the first network', until(lambda: len(lines(asked_log)) > 30))
    open(ifile, 'w').write('10.2.0.9/20')
    check('--session: the network changed, it walks the new one from its start',
          until(lambda: '10.2.0.1' in lines(asked_log)))
    prog = json.load(open(os.path.join(state, 'scan-progress')))
    check('--session: the old network keeps its place', prog['10.1.0.0/16']['done'] >= 25)
    stop(p)
    n_old = prog['10.1.0.0/16']['done']
    open(asked_log, 'w').close()
    open(ifile, 'w').write('10.1.77.9/16')
    p = start(MY_FIND_IFACE='@' + ifile, MY_FIND_BG_RATE='100')
    until(lambda: len(lines(asked_log)) > 5)
    stop(p)
    check('--session: back on the first network it goes on where it stopped',
          lines(asked_log)[0] == str(ipaddress.ip_network('10.1.0.0/16')[n_old + 1]))

    # the window takes over: the session walk steps aside, the window walks faster, the session goes on after
    for f in (asked_log, win_log):
        open(f, 'w').close()
    p = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_BG_RATE='100')
    until(lambda: len(lines(asked_log)) > 20)
    check('lock file names the session walk', open(os.path.join(state, 'scan.lock')).read().endswith(' session\n'))
    w = start(('--background',), MY_FIND_IFACE='10.1.77.9/16', MY_FIND_BG_LOG=win_log, MY_FIND_BG_RATE='1000',
              MY_FIND_BG_LIMIT='300')
    w.wait(30)
    check('window: walks although the session walk had the lock (300 addresses)', w.returncode == 0
          and len(lines(win_log)) == 300)
    s1 = len(lines(asked_log))
    check('session goes on after the window closed', until(lambda: len(lines(asked_log)) > s1 + 20, 30))
    check('session is the only one left, holds the lock', p.poll() is None
          and open(os.path.join(state, 'scan.lock')).read().endswith(' session\n'))
    # a second session walk does not start
    p2 = start(MY_FIND_IFACE='10.1.77.9/16', MY_FIND_BG_LOG=os.path.join(d, 'second'))
    p2.wait(10)
    check('a second --session ends at once', p2.returncode == 0 and not lines(os.path.join(d, 'second')))
    stop(p)

sys.exit(1 if bad else 0)
