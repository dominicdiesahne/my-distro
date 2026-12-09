"""The console keymaps (1.16.0) loaded as the image loads them, on the build
machine without a console: tests/t_console_keymap.sh runs this when the build
output is there.  python3 tests/keymap_check.py BUILD_OUTPUT

For each layout of desktop/make-console-keymaps.py: the image's loadkeys
reads kbd's keymap and our file as my-console-keymap gives them ("-u", in
Unicode), once as BusyBox loadkmap's binary (-b: what each key types) and
once as C source (-m: the dead keys' table). Checked: loadkeys says nothing
(no "plus before ... ignored", no unknown names); every character and dead
key of the X layout's first three levels is what the console types; every
combination of a dead key the file adds is the kernel's first match; the
table fits the kernel (255); the German layout's keys by hand (ä ö ü ß,
AltGr+E = €, AltGr+Q = @, the dead keys ´ ` ^ and their é è ê, ´ twice).
Prints PASS/FAIL lines like the shell tests.
"""
import importlib.util
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..")
spec = importlib.util.spec_from_file_location(
    "mck", os.path.join(SRC, "desktop", "make-console-keymaps.py"))
mck = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mck)
KEYMAPS = os.path.join(SRC, "desktop", "overlay", "usr", "share", "my-distro", "keymaps")

fails = 0


def ok(name):
    print("PASS " + name)


def bad(name):
    global fails
    print("FAIL " + name)
    fails += 1


def loadkeys(img, *args):
    r = subprocess.run(img.run_prefix + [os.path.join(img.target, "usr/bin/loadkeys")] +
                       list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.returncode, r.stdout, r.stderr.decode(errors="replace").strip()


def main():
    img = mck.Image(sys.argv[1])
    ks = mck.keysyms(img.keysymdef)
    for layout, base in mck.LAYOUTS.items():
        f = os.path.join(KEYMAPS, layout + ".map")
        first = open(f, encoding="utf-8").read().splitlines()
        named = [l[8:] for l in first if l.startswith("# base: ")]
        if named != [base]:
            bad("%s: the file names kbd's keymap %s (%s)" % (layout, base, named))
            continue
        path = img.keymap(base)
        rc, out, err = loadkeys(img, "-b", "-u", path, f)
        rc2, src, err2 = loadkeys(img, "-m", "-u", path, f)
        if rc or rc2 or err or err2:
            bad("%s: loadkeys -u %s %s: rc %d/%d, said '%s %s'" % (layout, base, f, rc, rc2, err, err2))
            continue
        maps = mck.bkeymap(out)
        table = mck.accent_table(src.decode("latin-1"))
        xkb = mck.xkb_layout(img, layout, ks)
        diffs = []
        for k in mck.KEYS:
            xs = xkb.get(k, [])
            for lv, word in mck.LEVELS:
                x = xs[lv] if lv < len(xs) else None
                if x is None or lv not in maps:
                    continue
                c = mck.decode(maps[lv][k])
                if c != x:
                    diffs.append("%s %d: X %r, console %r" % (word, k, x, c))
        if diffs:
            bad("%s: the console types what X types (%s)" % (layout, "; ".join(diffs[:5])))
        else:
            ok("%s: the console types what X types (plain, Shift, AltGr; %d keys)" % (layout, len(mck.KEYS)))
        if len(table) <= mck.MAX_DIACR:
            ok("%s: the dead keys' table fits the kernel (%d of %d)" % (layout, len(table), mck.MAX_DIACR))
        else:
            bad("%s: the dead keys' table has %d, the kernel takes %d" % (layout, len(table), mck.MAX_DIACR))
        wrong = []
        for l in first:
            if l.startswith("compose "):
                p = l.split()
                d, ch, r = lit(p[1]), lit(p[2]), int(p[4][2:], 16)
                if mck.lookup(table, d, ch) != r:
                    wrong.append(l)
        if wrong:
            bad("%s: the added combinations are the kernel's first match (%s)" % (layout, "; ".join(wrong[:3])))
        else:
            ok("%s: the added combinations are the kernel's first match" % layout)
        if layout == "de":
            german(maps, table)
    sys.exit(1 if fails else 0)


def lit(s):
    return int(s[2:], 16) if s.startswith("U+") else ord(s[1])


def german(maps, table):
    want = [
        ("ä (plain, key 40) is a letter of Caps Lock", 0, 40, 0x0BE4),
        ("Ä (Shift, key 40)", 1, 40, 0x0BC4),
        ("ö (key 39)", 0, 39, 0x0BF6),
        ("ü (key 26)", 0, 26, 0x0BFC),
        ("ß (key 12)", 0, 12, None),
        ("AltGr+E = € as Unicode", 2, 18, 0x20AC ^ 0xF000),
        ("AltGr+Q = @", 2, 16, None),
        ("´ (key 13) is dead_acute", 0, 13, 0x0401),
        ("Shift+´ is dead_grave", 1, 13, 0x0400),
        ("^ (key 41) is dead_circumflex", 0, 41, 0x0402),
    ]
    chars = {12: 0xDF, 16: 0x40}
    for name, lv, k, v in want:
        got = maps[lv][k]
        good = got == v if v is not None else mck.decode(got) == chars[k]
        (ok if good else bad)("de: %s (0x%04x)" % (name, got))
    for name, d, ch, r in [("´ e = é", "'", "e", 0xE9), ("` e = è", "`", "e", 0xE8),
                           ("^ e = ê", "^", "e", 0xEA), ("´ ´ = ´ (as in X)", "'", "'", 0xB4),
                           ("´ space = ' (as in X)", "'", " ", 0x27), ("^ space = ^", "^", " ", 0x5E)]:
        got = mck.lookup(table, ord(d), ord(ch))
        (ok if got == r else bad)("de: %s (%s)" % (name, "U+%04X" % got if got else "nothing"))


if __name__ == "__main__":
    main()
