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
the four levels (plain, Shift, AltGr and, 1.17.0, Shift+AltGr: kbd's
keymaps mostly have no keymap 3 for it, "keymaps" adds it), and the dead
keys' combinations the kernel's table doesn't have yet (from X's Compose
file: the same character as in X). Everything as Unicode (U+20AC is €).

Caps Lock (1.17.0): the kernel's own Caps Lock gives a key's other case
only for 8-bit letters (KT_LETTER, Latin-1), and only the Shift level's:
no capitals of č ł ő ş, and nothing like X's Caps Lock on the Czech number
row (ě, Shift 2, Caps Lock Ě). So the Caps Lock key is ShiftL_Lock here:
it switches on the kernel's modifier "shiftl" (CAPS, which no keyboard key
holds) and the console then reads the keymaps 16 and up (CAPS + the
others), which this file has: a copy of each keymap, with what X types
with Caps Lock on the four levels (from the key's X type: which level
Caps Lock chooses and whether X makes it a capital). The keyboard's Caps
Lock light follows that lock (its LED trigger kbd-shiftllock, set by
my-console-keymap and a udev rule).

Variants (1.19.0): X's variants of these layouts ("de(nodeadkeys)",
"us(intl)", ...) that are common (VARIANTS) have a file too,
LAYOUT-VARIANT.map ("de-nodeadkeys"). Most change a few keys of their
layout, so their file is loaded after the layout's ("# on: de") and has
only what differs; one whose letters are elsewhere (Dvorak, Bepo) starts
from another keymap of kbd's, and one whose dead keys would not fit into
the layout's full table any more is made whole. Where X's Caps Lock key is
a Backspace (Colemak), the console's is too. Ctrl and Alt with a letter
are the letter's, wherever the variant puts it (Ctrl+Z on Y's key).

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

# X's variants with a file of their own (1.19.0) and the kbd keymap each
# starts from (None: the layout's). Not here, as the console can't do them
# or they are rare: levels beyond Shift and AltGr (neo), other scripts,
# mac and the odd ones; they get the layout without its variant.
VARIANTS = {
    "de": {"nodeadkeys": None, "deadacute": None, "deadgraveacute": None, "deadtilde": None,
           "qwerty": None, "us": None, "e1": None, "e2": None, "dvorak": "i386/dvorak/dvorak-de"},
    "at": {"nodeadkeys": None},
    "ch": {"de_nodeadkeys": None, "fr": None, "fr_nodeadkeys": None},
    "us": {"intl": None, "alt-intl": None, "altgr-intl": None, "euro": None,
           "dvorak": "i386/dvorak/dvorak", "dvorak-intl": "i386/dvorak/dvorak",
           "colemak": None, "colemak_dh": None, "workman": None},
    "gb": {"extd": None, "intl": None, "dvorak": "i386/dvorak/dvorak-uk", "colemak": None},
    "fr": {"nodeadkeys": None, "oss": None, "oss_nodeadkeys": None, "latin9": None,
           "latin9_nodeadkeys": None, "azerty": None, "afnor": None, "bepo": "i386/bepo/fr-bepo",
           "us": "i386/qwerty/us"},
    "it": {"nodeadkeys": None, "winkeys": None, "us": None, "intl": None},
    "es": {"nodeadkeys": None, "winkeys": None, "deadtilde": None, "cat": None},
    "nl": {"us": None, "std": None},
    "pl": {"legacy": None, "qwertz": None, "dvorak": "i386/dvorak/dvorak"},
    "cz": {"bksl": None, "qwerty": None, "qwerty_bksl": None, "ucw": None},
    "hu": {"standard": None, "nodeadkeys": None, "qwerty": None},
    "ro": {"std": None, "winkeys": None},
    "tr": {"f": "i386/fgGIod/trf", "alt": None, "intl": None},
}


def all_maps():
    """(file name, X's name, kbd's keymap, the layout) of each file"""
    for layout, base in LAYOUTS.items():
        yield layout, layout, base, layout
        for v, b in VARIANTS.get(layout, {}).items():
            yield layout + "-" + v, "%s(%s)" % (layout, v), b or base, layout


# The keys that type characters: the number row, the three letter rows and
# the key left of Z on European keyboards (Linux key codes; X's are 8 more)
KEYS = list(range(2, 14)) + list(range(16, 28)) + list(range(30, 42)) + \
    list(range(43, 54)) + [86]
# keymap number (the kernel's modifier bits: 1 Shift, 2 AltGr), kbd's word
LEVELS = [(0, "plain"), (1, "shift"), (2, "altgr"), (3, "shift altgr")]
# Caps Lock's modifier bit (KG_SHIFTL: keymaps 16-31) and its lock key
CAPS = 16
CAPS_LOCK_KEY = 58
K_HOLE = 0x0200          # a key that does nothing on that keymap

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


# X's Caps Lock key when it is another one (Colemak): kbd's word, the value
CAPS_KEYS = {"BackSpace": ("Delete", 0x007F)}


def xkb_layout(img, layout, ks, caps=None):
    """The X layout's levels per Linux key code (xkbcomp, as the X server
    makes it with the evdev rules: pc + LAYOUT + inet(evdev)). CAPS (a
    dict), if given, gets per key code what X types with Caps Lock on the
    four levels (x_caps), and as caps["key"] the symbol of the Caps Lock
    key (1.19.0)."""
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
    types = {}
    for m in re.finditer(r'type "(\w+)" \{(.*?)\};', text, re.S):
        body = m.group(2)
        mods = re.search(r"modifiers\s*=\s*([\w+]+);", body)
        types[m.group(1)] = (
            set(mods.group(1).split("+")) if mods else set(),
            {frozenset(a.split("+")): int(n) - 1
             for a, n in re.findall(r"map\[([\w+]+)\]\s*=\s*Level(\d+);", body)},
            {frozenset(a.split("+")) for a, p in re.findall(r"preserve\[([\w+]+)\]\s*=\s*([\w+]+);", body)
             if "Lock" in p.split("+")})
    keys = {}
    for m in re.finditer(r"key <(\w+)> \{(.*?)\};", text, re.S):
        s = re.search(r"(?:symbols\[\w+\]\s*=|^)\s*\[([^\]]*)\]", m.group(2))
        if s and m.group(1) in codes:
            k = codes[m.group(1)]
            keys[k] = [xsym(x.strip(), ks) for x in s.group(1).split(",")]
            if caps is not None and k == CAPS_LOCK_KEY:
                caps["key"] = s.group(1).split(",")[0].strip()
            t = re.search(r'type(?:\[\w+\])?\s*=\s*"(\w+)"', m.group(2))
            if caps is not None:
                caps[k] = [x_caps(keys[k], types.get(t.group(1)) if t else None, lv)
                           for lv in range(4)]
    return keys


def x_caps(xs, typ, lv):
    """What X types with Caps Lock on level LV (0-3: Shift 1, AltGr 2) of
    the key XS of type TYP (modifiers, map, the maps that keep Lock): the
    level the type's map gives for the modifiers it takes, as a capital if
    the type didn't take Lock (XKB's capitalization). None: nothing."""
    active = {"Lock"} | ({"Shift"} if lv & 1 else set()) | ({"LevelThree"} if lv & 2 else set())
    if typ is None:
        level, upper = lv, True
    else:
        mods, levels, keep = typ
        eff = frozenset(active & mods)
        level = levels.get(eff, 0)
        upper = "Lock" not in mods or eff in keep
    x = xs[level] if level < len(xs) else None
    if upper and isinstance(x, int):
        u = chr(x).upper()
        if len(u) == 1:
            x = ord(u)
    return x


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


def typed(v):
    """What a keymap value does: its character or dead key, else the value
    itself (("raw", v): a function key, Shift, Console_1, ...)"""
    d = decode(v)
    return ("raw", v) if d is None else d


def mods_words(m):
    """kbd's words for keymap M's modifiers ("shiftl shift altgr")"""
    return " ".join(w for bit, w in ((CAPS, "shiftl"), (1, "shift"), (2, "altgr"),
                                     (4, "control"), (8, "alt")) if m & bit) or "plain"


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


def kbd_value(x, m):
    """A character, dead key or other value (typed()) in kbd's words, for
    keymap M ("+": a letter of the kernel's own Caps Lock, as kbd has them)"""
    if isinstance(x, tuple):
        if x[0] == "dead":
            return kbd_dead(x[1])
        return "0x%04X" % (x[1] if x[0] == "raw" else 13 << 8 | x[1])   # KT_DEAD2
    c = chr(x)
    plus = m < 2 and x < 0x100 and c.isalpha() and c.lower() != c.upper()
    return ("+" if plus else "") + "U+%04X" % x


def letter_mods(maps, xkb):
    """(1.19.0) Ctrl and Alt with a letter where keymaps MAPS have another
    key's: (keymap, key, kbd's word, value). Only the letters a to z."""
    out = []
    for k in KEYS:
        x = (xkb.get(k) or [None])[0]
        if not isinstance(x, int) or not 0x61 <= x <= 0x7A:
            continue
        c = chr(x)
        for m, word, v in [(4, "Control_" + c, x - 0x60), (5, "Control_" + c, x - 0x60),
                           (8, "Meta_" + c, 0x0800 | x), (9, "Meta_" + c.upper(), 0x0800 | (x - 0x20)),
                           (12, "Meta_Control_" + c, 0x0800 | (x - 0x60))]:
            if m in maps and maps[m][k] != v and is_letter_mod(maps[m][k]):
                out.append((m, k, word, v))
    return out


def is_letter_mod(v):
    """A keymap value that is Ctrl, Alt or both with a key, or nothing (not:
    a character, as kbd's Polish keymap has on Alt)"""
    return v == K_HOLE or v >> 8 == 8 or v < 0x20


def make(img, layout, base, ks, seqs, xname=None, on=None):
    """LAYOUT's file; (1.19.0) XNAME: X's name of a variant ("de(us)"), ON:
    the layout whose file (already made) is loaded before it. Returns the
    text and how many dead key combinations found no room."""
    paths = [img.keymap(base)] + ([os.path.join(OUT, on + ".map")] if on else [])
    caps = {}
    xkb = xkb_layout(img, xname or layout, ks, caps)
    if not xkb:
        sys.exit("xkbcomp gave no keys for " + layout)
    table = accent_table(img.run("usr/bin/loadkeys", "-m", "-u", *paths).decode("latin-1"))

    def load(lines):
        """the keymaps loadkeys makes of kbd's keymap and these lines"""
        with tempfile.TemporaryDirectory() as d:
            ours = os.path.join(d, layout + ".map")
            with open(ours, "w", encoding="utf-8") as f:
                f.write("\n".join(lines) + "\n")
            return bkeymap(img.run("usr/bin/loadkeys", "-b", "-u", *paths, ours))

    caps_key = CAPS_KEYS.get(caps.get("key"))

    # The keymaps: kbd's, Shift+AltGr's (1.17.0: kbd's keymaps mostly have
    # none), and each of them again with Caps Lock (CAPS). kbd fills the new
    # ones with what its one-value lines say (Shift, Ctrl, a letter's keys).
    have = sorted(load([]))
    if on:                                     # (that layout's file made them)
        have = [m for m in have if not m & CAPS]
    elif any(m & CAPS for m in have):
        sys.exit("%s: kbd's %s has keymaps with shiftl (%s), our Caps Lock's" % (layout, base, have))
    new = []
    if any(len(xkb.get(k, [])) > 3 and xkb[k][3] is not None for k in KEYS) and 3 not in have:
        new = [3]
    have = sorted(have + new)
    lines = []
    if not on or new:
        lines.append("keymaps " + ",".join(str(m) for m in new + [m | CAPS for m in have if not on or m in new]))
    if caps_key:
        lines.append("keycode %d = %s" % (CAPS_LOCK_KEY, caps_key[0]))
    elif not on:
        lines.append("keycode %d = ShiftL_Lock" % CAPS_LOCK_KEY)
    maps = load(lines)
    levels = [(lv, word) for lv, word in LEVELS if lv in maps]

    needs_altgr = any(len(xkb.get(k, [])) > 2 and xkb[k][2] is not None for k in KEYS)
    if needs_altgr and maps[0][100] != 0x0701:            # K(KT_SHIFT, KG_ALTGR)
        lines.append("keycode 100 = AltGr")
    final = {lv: {k: typed(maps[lv][k]) for k in KEYS} for lv, _ in levels}
    for k in KEYS:
        xs = xkb.get(k, [])
        for lv, word in levels:
            x = xs[lv] if lv < len(xs) else None
            if x is None:
                continue                       # nothing in X: keep kbd's
            if final[lv][k] == x:
                continue
            lines.append("%s keycode %3d = %s" % (word, k, kbd_value(x, lv)))
            final[lv][k] = x

    for m, k, word, _ in letter_mods(load(lines), xkb):
        lines.append("%s keycode %3d = %s" % (mods_words(m), k, word))

    # Caps Lock's keymaps: the same as without it, but what X types with
    # Caps Lock on the four levels. Loaded again until nothing differs (a
    # line of ours can change what kbd fills in for a one-value line).
    for _ in range(4):
        maps = load(lines)
        more = []
        for m in have:
            for k in range(128):
                want = typed(maps[m][k])
                xs = xkb.get(k, [])
                if k in KEYS and m < 4 and m < len(xs) and xs[m] is not None and \
                        caps[k][m] is not None:
                    want = caps[k][m]
                # (a hole can't be written: kbd fills it again)
                if not caps_key and typed(maps[m | CAPS][k]) != want and want != ("raw", K_HOLE):
                    more.append("%s keycode %3d = %s" % (mods_words(m | CAPS), k,
                                                         kbd_value(want, m | CAPS)))
        if not more:
            break
        lines += more
    else:
        sys.exit("%s: Caps Lock's keymaps don't come out as wanted: %s" % (layout, more[:5]))

    # The dead keys' combinations, as X makes them, with the characters of
    # this layout's plain and Shift levels, space, and the dead key twice.
    # The kernel takes 255 (MAX_DIACR) and kbd's keymap fills part of it, so
    # first those of the dead keys without AltGr, then AltGr's, then
    # Shift+AltGr's (1.17.0), and letters before the rest.
    typed_chars = {0x20} | {v for lv in (0, 1) for k in KEYS
                            for v in [final[lv][k]] if isinstance(v, int)}
    dead = {}                                  # dead key -> 0 without AltGr, 1, 2
    for lv, _ in levels:
        for k in KEYS:
            v = final[lv][k]
            if isinstance(v, tuple) and v[0] == "dead":
                dead[v[1]] = min(dead.get(v[1], 2), max(lv - 1, 0))
    todo = []
    for i, (n, nxt, r) in enumerate(seqs):
        twice = nxt == "dead_" + DEAD[n]
        d = ord(DEAD_CHAR[n])
        ch = d if twice else xsym(nxt, ks)
        if n not in dead or not isinstance(ch, int) or (not twice and ch not in typed_chars):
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
        "# The text console's keyboard layout \"%s\" (my-distro %s), made by" %
        (layout, "1.19.0" if xname and xname != layout else "1.16.0"),
        "# desktop/make-console-keymaps.py from xkeyboard-config: do not edit.",
        "# my-console-keymap loads it after kbd's keymap below (loadkeys -u).",
        "# base: " + base,
    ] + (["# on: " + on] if on else []) + [
        "# (1.17.0) Shift+AltGr is keymap 3; Caps Lock is ShiftL_Lock: keymaps %d-%d" % (CAPS, CAPS + 15),
        "# are the others with Caps Lock on, as X types then.",
    ] + (["# (1.19.0) The Caps Lock key is X's %s: those keymaps are not used." % caps["key"]] if caps_key else []) + [
    ]
    if clash:
        head.append("# kbd's table has these differently: " + ", ".join(clash))
    if full:
        head.append("# Not in the kernel's full table: " +
                    ", ".join("%d of dead_%s" % (c, n) for n, c in sorted(full.items())))
    return "\n".join(head + lines + added) + "\n", sum(full.values())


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
    for name, xname, base, layout in all_maps():
        # A variant of the layout's own keymap: on the layout's file, unless
        # its dead keys have more room without (that table is full of others)
        if name != layout and base == LAYOUTS[layout]:
            text, left = make(img, name, base, ks, seqs, xname, layout)
            if left:
                whole, left2 = make(img, name, base, ks, seqs, xname)
                if left2 < left:
                    text = whole
        else:
            text, _ = make(img, name, base, ks, seqs, xname)
        path = os.path.join(OUT, name + ".map")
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
