"""The console keymaps (1.16.0) loaded as the image loads them, on the build
machine without a console: tests/t_console_keymap.sh runs this when the build
output is there.  python3 tests/keymap_check.py BUILD_OUTPUT

For each layout of desktop/make-console-keymaps.py: the image's loadkeys
reads kbd's keymap and our file as my-console-keymap gives them ("-u", in
Unicode), once as BusyBox loadkmap's binary (-b: what each key types) and
once as C source (-m: the dead keys' table). Checked: loadkeys says nothing
(no "plus before ... ignored", no unknown names); every character and dead
key of the X layout's four levels is what the console types (1.17.0:
Shift+AltGr too); (1.17.0) Caps Lock is ShiftL_Lock on every keymap, each
keymap has its Caps Lock keymap (16 more), which types what X types with
Caps Lock on the four levels and is the same as without on everything
else (Ctrl, Alt, the function keys); every combination of a dead key the
file adds is the kernel's first match; the table fits the kernel (255);
(1.17.0) loadkeys -t's compose lines alone (the passphrase prompt's, see
my-console-keymap --initramfs) make the same table;
the German layout's keys by hand (ä ö ü ß, AltGr+E = €, AltGr+Q = @, the
dead keys ´ ` ^ and their é è ê, ´ twice, Shift+AltGr+S = ẞ, Caps Lock
with ä, AltGr+L and F1), Caps Lock's capitals of č ě ł ő ş ș ț ă on the
layouts that have them, and the Czech number row (Caps Lock ě is Ě, with
Shift 2, as in X).
(1.19.0) The same for the variants (de-nodeadkeys, us-intl, ...: with the
layout's file before, as "# on:" says), some of their keys by hand, and
Ctrl and Alt with the letters a to z where the layout has them.
Prints PASS/FAIL lines like the shell tests.
"""
import importlib.util
import os
import subprocess
import sys
import tempfile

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
    for layout, xname, base, parent in mck.all_maps():
        f = os.path.join(KEYMAPS, layout + ".map")
        first = open(f, encoding="utf-8").read().splitlines()
        named = [l[8:] for l in first if l.startswith("# base: ")]
        if named != [base]:
            bad("%s: the file names kbd's keymap %s (%s)" % (layout, base, named))
            continue
        on = [l[6:] for l in first if l.startswith("# on: ")]
        if on not in ([], [parent]) or (on and layout == parent):
            bad("%s: loaded on its own layout's file (%s)" % (layout, on))
            continue
        path = [img.keymap(base)] + [os.path.join(KEYMAPS, o + ".map") for o in on]
        rc, out, err = loadkeys(img, "-b", "-u", *path, f)
        rc2, src, err2 = loadkeys(img, "-m", "-u", *path, f)
        if rc or rc2 or err or err2:
            bad("%s: loadkeys -u %s %s: rc %d/%d, said '%s %s'" % (layout, base, f, rc, rc2, err, err2))
            continue
        maps = mck.bkeymap(out)
        table = mck.accent_table(src.decode("latin-1"))
        caps = {}
        xkb = mck.xkb_layout(img, xname, ks, caps)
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
        elif 3 not in maps and any(len(xs) > 3 and xs[3] is not None for k, xs in xkb.items() if k in mck.KEYS):
            bad("%s: no keymap 3 (Shift+AltGr)" % layout)
        else:
            ok("%s: the console types what X types (plain, Shift, AltGr, Shift+AltGr; %d keys)" %
               (layout, len(mck.KEYS)))
        if caps.get("key") in mck.CAPS_KEYS:
            v = mck.CAPS_KEYS[caps["key"]][1]
            (ok if all(maps[m][mck.CAPS_LOCK_KEY] == v for m in (0, 1)) else bad)(
                "%s: the Caps Lock key is a %s, as in X" % (layout, caps["key"]))
        else:
            caps_check(layout, maps, xkb, caps)
        wrong = []
        for k in mck.KEYS:
            x = (xkb.get(k) or [None])[0]
            if isinstance(x, int) and 0x61 <= x <= 0x7A:
                for m, v in ((4, x - 0x60), (8, 0x800 | x)):
                    if m not in maps or maps[m][k] == v:
                        continue
                    if m == 8 and isinstance(mck.decode(maps[m][k]), int):
                        continue                   # (pl: kbd has the AltGr characters on Alt too)
                    wrong.append("keymap %d %s: 0x%04x" % (m, chr(x), maps[m][k]))
        (bad if wrong else ok)("%s: Ctrl and Alt with a letter are its letter's%s" %
                               (layout, " (%s)" % "; ".join(wrong[:4]) if wrong else ""))
        # (1.17.0) the passphrase prompt's table: my-console-keymap
        # --initramfs keeps the compose lines of loadkeys -t, loaded alone
        rc3, text, err3 = loadkeys(img, "-t", "-u", *path, f)
        comp = [l for l in text.decode("latin-1").splitlines() if l.startswith("compose ")]
        with tempfile.TemporaryDirectory() as d:
            cf = os.path.join(d, "keymap.compose")
            with open(cf, "w", encoding="latin-1") as fh:
                fh.write("\n".join(comp) + "\n")
            rc4, src2, err4 = loadkeys(img, "-m", "-u", cf)
        if rc3 or rc4 or err3 or err4:
            bad("%s: the compose lines alone: loadkeys rc %d/%d, said '%s %s'" % (layout, rc3, rc4, err3, err4))
        else:
            t2 = mck.accent_table(src2.decode("latin-1"))
            # (loadkeys -t cuts a second character beyond Latin-1 to 8 bits and
            # names the Greek mu like the micro sign: a few rare pairs of the
            # variants, which the prompt then doesn't have)
            same = len(t2) == len(table) and all(
                x == y or x[1] > 0xFF or x[2] == 0x3BC for x, y in zip(table, t2))
            (ok if (t2 == table if layout in mck.LAYOUTS else same) else bad)(
                "%s: the compose lines of loadkeys -t alone make the same table (%d, the initramfs')" %
                (layout, len(t2)))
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
        for name, m, k, want in VARIANT_KEYS.get(layout, []):
            got = mck.decode(maps[m][k]) if m in maps else None
            (ok if got == want else bad)("%s: %s (%r)" % (layout, name, got))
        if layout == "cz":
            for name, m, c in [("ě", 0, 0x11B), ("Shift: 2", 1, 0x32),
                               ("Caps Lock: Ě", 16, 0x11A), ("Caps Lock + Shift: 2", 17, 0x32)]:
                got = mck.decode(maps[m][3]) if m in maps else None
                (ok if got == c else bad)("cz: key 3 %s (%r)" % (name, got))
    sys.exit(1 if fails else 0)


# (1.19.0) variants' keys by hand: name, keymap, key, what it types
VARIANT_KEYS = {
    "de-nodeadkeys": [("the key right of ß types ´, not a dead key", 0, 13, 0xB4),
                      ("^ types ^", 0, 41, 0x5E), ("AltGr+E = €", 2, 18, 0x20AC), ("ö", 0, 39, 0xF6)],
    "de-qwerty": [("Y on Y's place", 0, 21, 0x79), ("Z on Z's place", 0, 44, 0x7A)],
    "us-intl": [("' is dead_acute", 0, 40, ("dead", 1)), ("AltGr+S = ß", 2, 31, 0xDF)],
    "us-dvorak": [("the S key types o", 0, 31, 0x6F), ("Ctrl with it is Ctrl+O", 4, 31, 0x0F)],
    "us-colemak": [("the S key types r", 0, 31, 0x72)],
    "ch-fr": [("the ü key types è", 0, 26, 0xE8)],
    "cz-qwerty": [("Y on Y's place", 0, 21, 0x79), ("Ctrl with it is Ctrl+Y", 4, 21, 0x19)],
    "tr-f": [("the F key types a", 0, 33, 0x61)],
}


def caps_check(layout, maps, xkb, caps):
    """Caps Lock (1.17.0): ShiftL_Lock everywhere; keymap M + 16 is M with
    X's Caps Lock characters"""
    lock = [m for m in maps if maps[m][mck.CAPS_LOCK_KEY] != 0x0A04]   # K(KT_LOCK, KG_SHIFTL)
    (bad if lock else ok)("%s: Caps Lock is ShiftL_Lock on every keymap%s" %
                          (layout, " (not on %s)" % lock if lock else ""))
    base = [m for m in maps if not m & mck.CAPS]
    missing = [m for m in base if m | mck.CAPS not in maps]
    extra = [m for m in maps if m & mck.CAPS and m & ~mck.CAPS not in maps]
    if missing or extra:
        bad("%s: each keymap has its Caps Lock keymap (missing for %s, extra %s)" % (layout, missing, extra))
        return
    diffs, n = [], 0
    for m in base:
        for k in range(128):
            want = mck.typed(maps[m][k])
            xs = xkb.get(k, [])
            if k in mck.KEYS and m < 4 and m < len(xs) and xs[m] is not None and caps[k][m] is not None:
                want = caps[k][m]
                n += 1
            got = mck.typed(maps[m | mck.CAPS][k])
            if got != want and want != ("raw", mck.K_HOLE):
                diffs.append("keymap %d key %d: want %r, console %r" % (m | mck.CAPS, k, want, got))
    if diffs:
        bad("%s: Caps Lock's keymaps (%s)" % (layout, "; ".join(diffs[:5])))
    else:
        ok("%s: Caps Lock's %d keymaps type what X types with Caps Lock (%d levels of keys), "
           "the rest as without" % (layout, len(base), n))
    # the capitals beyond Latin-1, where the layout has the letter
    for c in "čěłőşșță":
        for k in mck.KEYS:
            xs = xkb.get(k, [])
            for lv in range(min(len(xs), 4)):
                if xs[lv] == ord(c) and lv in maps:
                    got = mck.decode(maps[lv | mck.CAPS][k])
                    (ok if got == ord(c.upper()) else bad)(
                        "%s: Caps Lock + %s (key %d, level %d) is %s (%s)" %
                        (layout, c, k, lv + 1, c.upper(), "U+%04X" % got if isinstance(got, int) else got))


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
    # 1.17.0: Shift+AltGr (keymap 3), Caps Lock (keymaps 16 and up)
    for name, m, k, c in [("Shift+AltGr+S = ẞ (U+1E9E)", 3, 31, 0x1E9E),
                          ("Shift+AltGr+Q = Ω", 3, 16, 0x3A9),
                          ("Caps Lock + ä = Ä", 16, 40, 0xC4),
                          ("Caps Lock + Shift + ä = ä", 17, 40, 0xE4),
                          ("Caps Lock + 1 = 1", 16, 2, 0x31),
                          ("Caps Lock + AltGr+L = Ł", 18, 38, 0x141),
                          ("Caps Lock + Shift + AltGr+L = ł (FOUR_LEVEL_ALPHABETIC)", 19, 38, 0x142)]:
        got = mck.decode(maps[m][k]) if m in maps else None
        (ok if got == c else bad)("de: %s (%r)" % (name, got))
    f1 = [maps[m][59] for m in (0, 16, 12, 28) if m in maps]
    (ok if len(f1) == 4 and f1[0] == f1[1] and f1[2] == f1[3] else bad)(
        "de: F1 and Ctrl+Alt+F1 are the same with Caps Lock (%s)" % " ".join("0x%04x" % v for v in f1))
    for name, d, ch, r in [("´ e = é", "'", "e", 0xE9), ("` e = è", "`", "e", 0xE8),
                           ("^ e = ê", "^", "e", 0xEA), ("´ ´ = ´ (as in X)", "'", "'", 0xB4),
                           ("´ space = ' (as in X)", "'", " ", 0x27), ("^ space = ^", "^", " ", 0x5E)]:
        got = mck.lookup(table, ord(d), ord(ch))
        (ok if got == r else bad)("de: %s (%s)" % (name, "U+%04X" % got if got else "nothing"))


if __name__ == "__main__":
    main()
