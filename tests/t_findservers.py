#!/usr/bin/python3
"""Host-level test of find-servers' choice of addresses (1.8.0): no VM needed.
python3 tests/t_findservers.py"""
import importlib.machinery, importlib.util, ipaddress, os, subprocess, sys, tempfile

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

sys.exit(1 if bad else 0)
