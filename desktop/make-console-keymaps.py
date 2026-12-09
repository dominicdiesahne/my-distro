"""Makes the text console's keyboard layouts (1.16.0):
overlay/usr/share/my-distro/keymaps/LAYOUT.map, one for each layout the
setup offers (settings/my-setup.c). my-console-keymap loads them with kbd's
loadkeys at the start and when the layout changes, so the console (Ctrl+Alt+F1,
recovery mode) types what the desktop types: the same characters as UTF-8,
with AltGr and dead keys, and a password with ä ö ü ß € can be typed there.

Each file names one of kbd's keymaps ("# base: i386/qwertz/de-latin1"):
it brings everything a console needs (Ctrl, Alt, the function keys,
switching consoles) and has the letters in the right places. Below that
line come the keys where that keymap types something else than the X
layout (xkeyboard-config, what the login screen and the desktop use) on
the first three levels (plain, Shift, AltGr), and the dead keys'
combinations the kernel's table doesn't have yet (from X's Compose file:
the same character as in X). Everything as Unicode (U+20AC is €).

Run on the build machine after a build, when kbd or xkeyboard-config
changed; it uses the image's own programs (loadkeys, xkbcomp) through the
image's dynamic linker, and writes the files into the overlay:
    python3 desktop/make-console-keymaps.py [BUILD_OUTPUT]
BUILD_OUTPUT is Buildroot's output folder (default
~/my-distro-build-hw/desktop-out). --check: only compare, write nothing,
exit 1 if a file would change. tests/t_console_keymap.sh checks the files.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "overlay", "usr", "share", "my-distro", "keymaps")

# The setup's layouts (settings/my-setup.c) and the kbd keymap each starts
# from: the one whose plain and Shift levels are closest to the X layout
LAYOUTS = {
    "de": "i386/qwertz/de-latin1",
    "at": "i386/qwertz/de-latin1",
    "ch": "i386/qwertz/de_CH-latin1",
    "us": "i386/qwerty/us",
    "gb": "i386/qwerty/uk",
    "fr": "i386/azerty/fr-latin1",
    "it": "i386/qwerty/it",
    "es": "i386/qwerty/es",
    "nl": "i386/qwerty/nl2",
    "pl": "i386/qwerty/pl",
    "cz": "i386/qwertz/cz-us-qwertz",
    "hu": "i386/qwertz/hu",
    "ro": "i386/qwerty/ro",
    "tr": "i386/qwerty/trq",
}

# The keys that type characters: the number row, the three letter rows and
# the key left of Z on European keyboards (Linux key codes; X's are 8 more)
KEYS = list(range(2, 14)) + list(range(16, 28)) + list(range(30, 42)) + \
    list(range(43, 54)) + [86]
LEVELS = [(0, "plain"), (1, "shift"), (2, "altgr")]   # keymap number, kbd's word

# The kernel's dead keys (KT_DEAD 0-26, drivers/tty/vt/keyboard.c): X's
# name, and the character the kernel's table knows each one by (ret_diacr)
DEAD = ["grave", "acute", "circumflex", "tilde", "diaeresis", "cedilla",
        "macron", "breve", "abovedot", "abovering", "doubleacute", "caron",
        "ogonek", "iota", "voiced_sound", "semivoiced_sound", "belowdot",
        "hook", "horn", "stroke", "abovecomma", "abovereversedcomma",
        "doublegrave", "invertedbreve", "belowcomma", "currency", "greek"]
DEAD_CHAR = "`'^~\",_U.*=cki#o!?+-)(:n;$@"
# kbd calls four of them dead_k... (its dead_caron etc. are old aliases)
KBD_DEAD = {"breve": "dead_kbreve", "doubleacute": "dead_kdoubleacute",
            "caron": "dead_kcaron", "ogonek": "dead_kogonek"}
# The kernel's table has room for 256 combinations, but KDSKBDIACRUC takes
# fewer only (vt_do_diacrit: "ct >= MAX_DIACR" is EINVAL): with 256 loadkeys
# fails ("KDSKBDIACRUC: Invalid argument") and the table stays the old one
MAX_DIACR = 255
NR_TYPES = 15            # key types below this are the kernel's own (KT_*)


def kbd_dead(n):
    return KBD_DEAD.get(DEAD[n], "dead_" + DEAD[n])


class Image:
    """The image's files and programs (run through its dynamic linker)"""

    def __init__(self, out):
        self.target = os.path.join(out, "target")
        self.keysymdef = os.path.join(out, "staging", "usr", "include", "X11", "keysymdef.h")
        t = self.target
        self.run_prefix = [os.path.join(t, "lib", "ld-linux-x86-64.so.2"), "--library-path",
                           os.path.join(t, "lib") + ":" + os.path.join(t, "usr", "lib")]

    def run(self, prog, *args):
        r = subprocess.run(self.run_prefix + [os.path.join(self.target, prog)] + list(args),
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if r.returncode != 0:
            sys.exit("%s %s: %s" % (prog, " ".join(args), r.stderr.decode(errors="replace")))
        return r.stdout

    def keymap(self, base):
        for ext in (".map.gz", ".map"):
            p = os.path.join(self.target, "usr", "share", "keymaps", base + ext)
            if os.path.exists(p):
                return p
        sys.exit("no kbd keymap " + base)


def keysyms(path):
    """X keysym names -> Unicode (keysymdef.h)"""
    ks = {}
    for line in open(path, encoding="latin-1"):
        m = re.match(r"#define XK_(\w+)\s+0x([0-9a-fA-F]+)\s*/\*[ (]*U\+([0-9A-Fa-f]+)", line)
        if m:
            ks.setdefault(m.group(1), int(m.group(3), 16))
            continue
        m = re.match(r"#define XK_(\w+)\s+0x([0-9a-fA-F]+)", line)
        if m:
            v = int(m.group(2), 16)
            if 0x20 <= v <= 0x7E or 0xA0 <= v <= 0xFF:
                ks.setdefault(m.group(1), v)
    return ks


def xsym(name, ks):
    """An X keysym: a character (int), ("dead", n) or None"""
    if name.startswith("dead_"):
        return ("dead", DEAD.index(name[5:])) if name[5:] in DEAD else None
    if name in ks:
        return ks[name]
    m = re.match(r"U([0-9A-Fa-f]{4,6})$", name)
    if m:
        return int(m.group(1), 16)
    return None


def xkb_layout(img, layout, ks):
    """The X layout's levels per Linux key code (xkbcomp, as the X server
    makes it with the evdev rules: pc + LAYOUT + inet(evdev))"""
    with tempfile.TemporaryDirectory() as d:
        src = os.path.join(d, "in.xkb")
        with open(src, "w") as f:
            f.write('xkb_keymap {\n'
                    ' xkb_keycodes { include "evdev+aliases(qwerty)" };\n'
                    ' xkb_types { include "complete" };\n'
                    ' xkb_compat { include "complete" };\n'
                    ' xkb_symbols { include "pc+%s+inet(evdev)" };\n};\n' % layout)
        dst = os.path.join(d, "out.xkb")
        img.run("usr/bin/xkbcomp", "-w0", "-I" + os.path.join(img.target, "usr/share/X11/xkb"),
                "-xkb", src, dst)
        text = open(dst).read()
    codes = {m.group(1): int(m.group(2)) - 8
             for m in re.finditer(r"<(\w+)>\s*=\s*(\d+);", text)}
    keys = {}
    for m in re.finditer(r"key <(\w+)> \{(.*?)\};", text, re.S):
        s = re.search(r"(?:symbols\[\w+\]\s*=|^)\s*\[([^\]]*)\]", m.group(2))
        if s and m.group(1) in codes:
            keys[codes[m.group(1)]] = [xsym(x.strip(), ks) for x in s.group(1).split(",")]
    return keys


def bkeymap(data):
    """loadkeys -b's file: "bkeymap", a flag per keymap, 128 u16 per map"""
    assert data[:7] == b"bkeymap"
    maps, off = {}, 7 + 256
    for i in range(256):
        if data[7 + i]:
            maps[i] = list(struct.unpack("<128H", data[off:off + 256]))
            off += 256
    return maps


def decode(v):
    """A keymap value as the console types it in Unicode mode: a character,
    ("dead", n) or None (a function key, Shift, ...)"""
    t = v >> 8
    if t >= NR_TYPES:
        return v ^ 0xF000                      # Unicode (U+0000-U+EFFF)
    if t in (0, 11):                           # KT_LATIN, KT_LETTER: Latin-1
        return v & 0xFF
    if t == 4:                                 # KT_DEAD
        return ("dead", v & 0xFF)
    if t == 13:                                # KT_DEAD2: the character itself
        return ("dead2", v & 0xFF)
    return None


def c_char(s):
    """A number or C character literal of loadkeys -m's table"""
    if s.startswith("'"):
        body = s[1:-1]
        if body.startswith("\\"):
            if re.match(r"\\[0-7]{1,3}$", body):
                return int(body[1:], 8)
            return ord({"n": "\n", "t": "\t", "0": "\0"}.get(body[1], body[1]))
        return ord(body)
    return int(s, 0)


def accent_table(text):
    lit = r"('(?:\\[0-7]{1,3}|\\.|[^'\\])'|0x[0-9a-fA-F]+|\d+)"
    return [(c_char(a), c_char(b), c_char(r)) for a, b, r in
            re.findall(r"\{" + lit + r",\s*" + lit + r",\s*" + lit + r"\}", text)]


def compose_seqs(path, ks):
    """X's Compose file: (dead key number, the next keysym, result) for the
    sequences of a dead key and one more key that make one character"""
    seqs = []
    for line in open(path, encoding="utf-8"):
        m = re.match(r'<dead_(\w+)>\s+<(\w+)>\s*:\s*"((?:\\.|[^"\\])*)"', line)
        if not m or m.group(1) not in DEAD:
            continue
        r = re.sub(r"\\(.)", r"\1", m.group(3))
        if len(r) != 1:
            continue
        seqs.append((DEAD.index(m.group(1)), m.group(2), ord(r)))
    return seqs


def lookup(table, d, ch):
    """What the kernel types for dead key character D and then CH
    (handle_diacr: the first match, else D for space or D again)"""
    for a, b, r in table:
        if a == d and b == ch:
            return r
    if ch == 0x20 or ch == d:
        return d
    return None


def kbd_value(x, level):
    """X's character or dead key in kbd's words"""
    if isinstance(x, tuple):
        return kbd_dead(x[1])
    c = chr(x)
    plus = level < 2 and x < 0x100 and c.isalpha() and c.lower() != c.upper()
    return ("+" if plus else "") + "U+%04X" % x


def make(img, layout, base, ks, seqs):
    path = img.keymap(base)
    maps = bkeymap(img.run("usr/bin/loadkeys", "-b", "-u", path))
    table = accent_table(img.run("usr/bin/loadkeys", "-m", "-u", path).decode("latin-1"))
    xkb = xkb_layout(img, layout, ks)
    lines, final = [], {lv: {k: decode(maps[lv][k]) for k in range(128)} for lv, _ in LEVELS}
    if not xkb:
        sys.exit("xkbcomp gave no keys for " + layout)

    needs_altgr = any(len(xkb.get(k, [])) > 2 and xkb[k][2] is not None for k in KEYS)
    if needs_altgr and maps[0][100] != 0x0701:            # K(KT_SHIFT, KG_ALTGR)
        lines.append("keycode 100 = AltGr")
    for k in KEYS:
        xs = xkb.get(k, [])
        for lv, word in LEVELS:
            x = xs[lv] if lv < len(xs) else None
            if x is None or lv not in maps:
                continue                       # nothing in X: keep kbd's
            if final[lv][k] == x:
                continue
            lines.append("%s keycode %3d = %s" % (word, k, kbd_value(x, lv)))
            final[lv][k] = x

    # The dead keys' combinations, as X makes them, with the characters of
    # this layout's plain and Shift levels, space, and the dead key twice.
    # The kernel takes 255 (MAX_DIACR) and kbd's keymap fills part of it, so
    # first those of the dead keys without AltGr, and letters before the rest.
    typed = {0x20} | {v for lv in (0, 1) for k in KEYS
                      for v in [final[lv][k]] if isinstance(v, int)}
    dead = {}                                  # dead key -> 0 without AltGr, 1 with
    for lv, _ in LEVELS:
        for k in KEYS:
            v = final[lv][k]
            if isinstance(v, tuple) and v[0] == "dead":
                dead[v[1]] = min(dead.get(v[1], 1), 1 if lv == 2 else 0)
    todo = []
    for i, (n, nxt, r) in enumerate(seqs):
        twice = nxt == "dead_" + DEAD[n]
        d = ord(DEAD_CHAR[n])
        ch = d if twice else xsym(nxt, ks)
        if n not in dead or not isinstance(ch, int) or (not twice and ch not in typed):
            continue
        other = not (twice or ch == 0x20 or chr(ch).isalpha())
        todo.append(((dead[n], other, twice, i), n, nxt, d, ch, r))
    added, clash, full = [], [], {}
    for _, n, nxt, d, ch, r in sorted(todo):
        if lookup(table, d, ch) == r:
            continue
        if any(a == d and b == ch for a, b, _ in table):
            clash.append("%s %s" % (DEAD[n], nxt))
        elif len(table) >= MAX_DIACR:
            full[DEAD[n]] = full.get(DEAD[n], 0) + 1
        else:
            table.append((d, ch, r))
            added.append("compose %s %s to U+%04X" % (lit(d), lit(ch), r))

    head = [
        "# The text console's keyboard layout \"%s\" (my-distro 1.16.0), made by" % layout,
        "# desktop/make-console-keymaps.py from xkeyboard-config: do not edit.",
        "# my-console-keymap loads it after kbd's keymap below (loadkeys -u).",
        "# base: " + base,
    ]
    if clash:
        head.append("# kbd's table has these differently: " + ", ".join(clash))
    if full:
        head.append("# Not in the kernel's full table: " +
                    ", ".join("%d of dead_%s" % (c, n) for n, c in sorted(full.items())))
    return "\n".join(head + lines + added) + "\n"


def lit(c):
    """A character for loadkeys' compose line"""
    if 0x20 < c < 0x7F and chr(c) not in "'\\":
        return "'%s'" % chr(c)
    return "U+%04X" % c


def main():
    args = [a for a in sys.argv[1:] if a != "--check"]
    check = "--check" in sys.argv[1:]
    out = args[0] if args else os.path.expanduser("~/my-distro-build-hw/desktop-out")
    img = Image(out)
    ks = keysyms(img.keysymdef)
    seqs = compose_seqs(os.path.join(img.target, "usr/share/X11/locale/en_US.UTF-8/Compose"), ks)
    os.makedirs(OUT, exist_ok=True)
    changed = 0
    for layout, base in LAYOUTS.items():
        text = make(img, layout, base, ks, seqs)
        path = os.path.join(OUT, layout + ".map")
        old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
        if old == text:
            continue
        changed += 1
        print(("differs: " if check else "wrote ") + path)
        if not check:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)
    sys.exit(1 if check and changed else 0)


if __name__ == "__main__":
    main()
