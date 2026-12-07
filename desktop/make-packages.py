#!/usr/bin/env python3
"""make-packages.py: the build machine's half of my-pkg (run by `make packages`).

The extra programs (desktop/packages.fragment) are built in the same
Buildroot tree as the image, so they use exactly the image's libraries. This
script then cuts them apart again.

(1.14.0) In rounds: Buildroot builds Qt 5 or Qt 6, never both, so the Qt 6
programs are in a fragment of their own (desktop/packages-qt6.fragment).
make packages builds, cuts and cleans one fragment after the other in the
same tree; the second round adds its packages to the first one's list.

  check-config OUT WORK FRAGMENT [ROUND]
      Compares the build config with the image's (OUT/.config.last). A program
      may bring new packages, but must not change an option of one that is in
      the image: that package would not be rebuilt, and installed systems have
      the image's version. Options of build tools (host-...) may change: their
      names are printed, so the Makefile can build them again (compared with
      the same round's last build, OUT/.config.ROUND-last; ROUND is
      "packages" if not given). Also writes the list of extra packages
      (OUT/.extra-packages) for "clean".

  cut OUT WORK BUILDROOT UPDATE CATALOG DEST [add]
      One .tar.xz per extra package that has files, with only the files that
      are not in the image (UPDATE = the image's root filesystem as a tar),
      plus the package list my-pkg-index.json. Dependencies on other extra
      packages become the list's dependencies. Buildroot says which package
      installed which file (build/packages-file-list.txt) and what each
      package needs (make show-info, in WORK/info.json). Files get the modes
      of the packages' permission tables (WORK/permissions.txt), e.g.
      setuid, which Buildroot sets only in images.
      add (1.14.0, the later rounds): keeps DEST's packages and list and adds
      to them. A package that is in the list already (a library both rounds
      bring) stays as it is; a file another package of the list has stops it
      (my-pkg could not install both).

  check-catalog CATALOG DEST
      (1.14.0, after the last round) Every program of the catalog is in the
      package list, and every package's dependencies are.

  clean OUT [UPDATE]
      Takes the extra packages out of the build tree again (target and staging
      files, install stamps), so the next `make desktop` builds the image
      without them and the next `make packages` installs them anew. Prints the
      image packages whose files an extra package had overwritten (the
      Makefile installs those again). UPDATE (the image) helps to tell which
      files are the image's when a package list misses them.

  chromium UPDATE WORK DEST [PATCHELF]
      (1.7.0, make chromium-update) The Chromium update: a newer Debian build
      of the image's Chromium, without Buildroot. WORK has debs.mk and
      my-chromium.hash (update-debs.py wrote them for the image UPDATE, the
      release's my-distro-update.tar.xz) and the .deb files in debs/ (missing
      ones are downloaded and checked). They are unpacked and made into
      Chromium's folder as for the image (package/my-chromium/install-tree),
      but at usr/lib/chromium-update/VERSION, packed as
      pkg-chromium-VERSION.tar.xz and put into DEST's package list (the one of
      that release) as the package "chromium" (kind "chromium"), in place of
      an older one. The list must then be signed again (make
      release-packages). my-pkg installs it next to the image's Chromium.
"""
import configparser
import glob
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
# Debian's version comparison, shared with my-pkg (the image's mydistro.py)
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "overlay", "usr", "lib", "my-distro"))
from mydistro import deb_compare  # noqa: E402

# Switches that only show packages in the menu (no package of their own):
# BusyBox's for bash & co.; (1.12.0) Qt 5's menu, for qt5base and qt5tools;
# (1.14.0) Qt 6's, for qt6base and qt6tools (packages-qt6.fragment)
# (1.14.0) and the CMake version the packages need to be built (Qt 6: 3.29;
# Buildroot builds its own CMake if the build machine's is older): a build
# tool's, nothing in the image
ALLOWED = {"BR2_PACKAGE_BUSYBOX_SHOW_OTHERS", "BR2_PACKAGE_QT5", "BR2_PACKAGE_QT6",
           "BR2_HOST_CMAKE_AT_LEAST"}
LIBRARIES = "Libraries"


def die(msg):
    sys.exit("make-packages: " + msg)


def symbol(name):
    """Buildroot package name -> its config symbol (sdl_mixer -> BR2_PACKAGE_SDL_MIXER)"""
    return "BR2_PACKAGE_" + name.upper().replace("-", "_")


def read_config(path):
    """symbol -> value; "n" for '# X is not set'"""
    conf = {}
    with open(path) as f:
        for line in f:
            m = re.match(r"# (BR2_\w+) is not set", line)
            if m:
                conf[m.group(1)] = "n"
            elif line.startswith("BR2_") and "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                conf[k] = v
    return conf


def load_info(path):
    with open(path) as f:
        return json.load(f)


def extra_packages(work):
    """The target packages the package config builds and the image's doesn't."""
    base, info = load_info(os.path.join(work, "base-info.json")), \
        load_info(os.path.join(work, "info.json"))
    return {n: i for n, i in info.items() if i.get("type") == "target" and n not in base}


# --- check-config ---------------------------------------------------------------------

def check_config(out, work, fragment, round_name="packages"):
    base = read_config(os.path.join(out, ".config.last"))
    pkg = read_config(os.path.join(out, ".config"))
    last_path = os.path.join(out, ".config.%s-last" % round_name)
    last = read_config(last_path) if os.path.exists(last_path) else base
    extras = extra_packages(work)
    info = load_info(os.path.join(work, "info.json"))
    new_symbols = {symbol(n) for n in extras}
    errors, host_changed = [], set()

    # What packages.fragment asks for must really be on
    with open(fragment) as f:
        for line in f:
            if re.match(r"BR2_\w+=y\s*$", line):
                k = line.split("=")[0]
                if pkg.get(k) != "y":
                    errors.append("%s can't be turned on (a dependency is missing; see "
                                  "make menuconfig)" % k)

    for k, v in pkg.items():
        b = base.get(k)
        if b is None or b == v or k in new_symbols or k in ALLOWED:
            continue
        if k.startswith("BR2_PACKAGE_HOST_"):
            if last.get(k, b) != v:
                host_changed.add(k)
            continue
        errors.append("%s: %s in the image, %s for the packages" % (k, b, v))
    for k, b in base.items():
        if b != "n" and k not in pkg:
            errors.append("%s (on in the image) is gone in the package config" % k)
    if errors:
        die("the packages change the image's configuration:\n  " + "\n  ".join(errors) +
            "\nPut such options into desktop/buildroot.fragment (the image) instead.")

    # Which build tools to build again: the host package with the longest
    # name the changed symbol starts with
    hosts = sorted((n for n, i in info.items() if i.get("type") == "host"),
                   key=len, reverse=True)
    rebuild = set()
    for k in host_changed:
        for n in hosts:
            if k == symbol(n) or k.startswith(symbol(n) + "_"):
                rebuild.add(n)
                break
    with open(os.path.join(out, ".extra-packages"), "w") as f:
        for n, i in sorted(extras.items()):
            f.write("%s %s\n" % (n, i.get("stamp_dir") or "-"))
    print(" ".join(sorted(rebuild)))


# --- cut --------------------------------------------------------------------------------

def file_lists(out, which=""):
    """package -> [paths] (relative, no ./) from the per-package lists.

    Buildroot writes a package's list when it installs it, as the difference
    to a snapshot taken when it was configured. "clean" makes the extra
    packages install again without configuring again: then there is no
    snapshot and the new list is empty. So "clean" keeps each list as
    .files-list*.my-pkg, and an empty list means: the kept one."""
    lists = {}
    for path in glob.glob(os.path.join(out, "build", "*", ".files-list%s.txt" % which)):
        kept = path[:-4] + ".my-pkg"
        if os.path.getsize(path) == 0 and os.path.exists(kept):
            path = kept
        with open(path, errors="replace") as f:
            for line in f:
                pkg, _, p = line.rstrip("\n").partition(",")
                if p.startswith("./"):
                    p = p[2:]
                if p:
                    lists.setdefault(pkg, []).append(p)
    return lists


def base_listing(update):
    """Files and folders in the image (the update package)"""
    out = subprocess.run(["tar", "-tJf", update], stdout=subprocess.PIPE, check=True,
                         text=True, errors="replace").stdout
    files, dirs = set(), set()
    for line in out.splitlines():
        p = line[2:] if line.startswith("./") else line
        if p.endswith("/"):
            dirs.add(p.rstrip("/"))
        elif p:
            files.add(p)
    return files, dirs


def help_text(buildroot, name):
    """The first paragraph of the help in Buildroot's Config.in"""
    path = os.path.join(buildroot, "package", name, "Config.in")
    try:
        with open(path) as f:
            lines = f.read().split("\n")
    except OSError:
        return ""
    sym = symbol(name)
    for i, line in enumerate(lines):
        if line.strip() in ("config " + sym, "menuconfig " + sym):
            for j in range(i + 1, len(lines)):
                if lines[j].strip() in ("help", "---help---"):
                    words = []
                    for t in lines[j + 1:]:
                        t = t.strip()
                        if not t or t.startswith("http"):
                            break
                        words.append(t)
                    return " ".join(words)
                if lines[j].startswith("config ") or lines[j].startswith("menuconfig "):
                    break
    return ""


def desktop_entry(name, entry):
    """A .desktop file, so the file manager can open files with the program"""
    run = entry.get("run")
    return ("[Desktop Entry]\nType=Application\nName=%s\nComment=%s\nExec=%s\n"
            "Icon=%s\nTerminal=%s\nCategories=%s;\n%s" % (
                entry.get("title", name), entry.get("title", name), run,
                entry.get("icon", "application-x-executable"),
                "true" if entry.get("terminal") == "yes" else "false",
                entry.get("category", "Utility"),
                "MimeType=%s;\n" % entry["mime"].rstrip(";") if entry.get("mime") else ""))


def menu_command(entry):
    """The Start menu's command: in a terminal, or asking for the file first"""
    run, title = entry["run"], entry.get("title", "")
    if "%f" in run:
        prog = run.replace("%f", "").strip()
        mime = " ".join("--mime %s" % m for m in entry.get("mime", "").split(";") if m)
        return "my-pick-file --title '%s' %s %s" % (title.replace("'", ""), mime, prog)
    if entry.get("terminal") == "yes":
        hold = "-hold " if entry.get("hold") == "yes" else ""
        return "xterm %s-T '%s' -e %s" % (hold, title.replace("'", ""), run)
    return run


def permissions(work):
    """path (relative) -> mode, from the packages' permission tables (WORK/
    permissions.txt, make printvars VARS=PACKAGES_PERMISSIONS_TABLE).
    Buildroot applies them only while it makes an image, so in the target
    folder e.g. shadow's newuidmap is not setuid yet. Only files owned by
    root: my-pkg installs every file as root."""
    perms = {}
    try:
        with open(os.path.join(work, "permissions.txt")) as f:
            text = f.read()
    except OSError:
        return perms
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("PACKAGES_PERMISSIONS_TABLE="):
            line = line.split("=", 1)[1].strip()
        f = line.split()
        if len(f) < 5 or not f[0].startswith("/") or f[1] != "f":
            continue
        try:
            mode = int(f[2], 8)
        except ValueError:
            continue
        root = f[3] in ("0", "root", "-") and f[4] in ("0", "root", "-")
        perms[f[0].lstrip("/")] = (mode, root, "%s:%s" % (f[3], f[4]))
    return perms


def safe(v):
    return re.sub(r"[^A-Za-z0-9._-]", "_", v)[:40]


def tarinfo(name, st, kind, link=""):
    ti = tarfile.TarInfo(name)
    ti.type = kind
    ti.mode = st.st_mode & 0o7777
    ti.mtime = int(st.st_mtime)
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = "root"
    ti.linkname = link
    return ti


def packed_files(dest, index):
    """path -> package, the files (no folders) of the packages in the list"""
    owner = {}
    for p in index["packages"]:
        if p.get("kind"):
            continue                             # the Chromium update: its own folder
        with tarfile.open(os.path.join(dest, p["file"])) as tar:
            for m in tar:
                if not m.isdir():
                    owner.setdefault(m.name, p["name"])
    return owner


def cut(out, work, buildroot, update, catalog_path, dest, mode=""):
    if mode not in ("", "add"):
        die("cut: the last argument is 'add' or nothing, not %r" % mode)
    target = os.path.join(out, "target")
    with open(os.path.join(target, "etc", "my-distro", "version")) as f:
        system = f.read().strip()
    extras = extra_packages(work)
    catalog = configparser.ConfigParser(interpolation=None)
    catalog.read(catalog_path)
    # (Whether every catalog program was built: check-catalog, after the
    # last round; a round builds only some of them.)

    # The earlier rounds' packages (add)
    earlier, earlier_files = [], {}
    if mode == "add":
        with open(os.path.join(dest, "my-pkg-index.json")) as f:
            index = json.load(f)
        if index.get("system") != system:
            die("%s/my-pkg-index.json is for my-distro %s, this tree is %s"
                % (dest, index.get("system"), system))
        earlier = index["packages"]
        print("Reading the earlier rounds' %d packages..." % len(earlier), flush=True)
        earlier_files = packed_files(dest, index)
    earlier_names = {p["name"]: p for p in earlier}

    print("Reading the image's file list...", flush=True)
    base_files, base_dirs = base_listing(update)
    lists = file_lists(out)
    perms = permissions(work)

    # Each extra package's files: those not in the image. Finalizing the
    # target removed some (headers, manuals) and turned .py into .pyc.
    owned, files_of = {}, {}
    for n in sorted(extras):
        mine = []
        for p in lists.get(n, []):
            if not os.path.lexists(os.path.join(target, p)):
                if p.endswith(".py") and os.path.exists(os.path.join(target, p + "c")):
                    p += "c"
                else:
                    continue
            if p in base_files:
                print("  note: %s overwrote %s of the image; not packed" % (n, p))
                continue
            if p in owned:
                print("  note: %s is in %s and %s; packed with %s" % (p, owned[p], n, owned[p]))
                continue
            owned[p] = n
            mine.append(p)
        files_of[n] = sorted(mine)

    # Dependencies: the extra packages with files that Buildroot built first
    # (through packages without files, e.g. virtual ones), plus "needs"
    def deps_of(n, seen):
        found = set()
        for d in extras[n].get("dependencies", []):
            if d not in extras or d in seen:
                continue
            if files_of.get(d):
                found.add(d)
            else:
                found |= deps_of(d, seen | {d})
        return found

    # (add) No file of a new package may be another's of the list (checked
    # before anything is packed, so the list stays as it was)
    for n in sorted(extras):
        clash = sorted(p for p in files_of[n] if p in earlier_files) \
            if n not in earlier_names else []
        if clash:
            die("%s has files of the package %s: %s (my-pkg could not install both; take "
                "them out of one, e.g. in external.mk)" % (
                    n, earlier_files[clash[0]], " ".join(clash[:5])))

    os.makedirs(dest, exist_ok=True)
    if mode != "add":
        for old in glob.glob(os.path.join(dest, "pkg-*.tar.xz")):
            os.remove(old)
    packages = []
    for n in sorted(extras):
        entry = dict(catalog[n]) if catalog.has_section(n) else {}
        files = list(files_of[n])
        if n in earlier_names:
            # A library an earlier round brought too (Qt 5's and Qt 6's
            # xcb-util libraries): built in the same tree on the same image,
            # so the same files. Its package stays.
            if earlier_names[n].get("version") != (extras[n].get("version") or
                                                   earlier_names[n].get("version")):
                die("%s: version %s here, %s in an earlier round" % (
                    n, extras[n].get("version"), earlier_names[n].get("version")))
            print("  %-20s (in the list already)" % n)
            continue
        extra_files = {}
        if entry.get("run"):
            extra_files["usr/share/applications/my-pkg-%s.desktop" % n] = \
                desktop_entry(n, entry).encode()
        # A package without files of its own (a virtual one like nodejs, whose
        # files come from nodejs-src) is only listed when the catalog names
        # it: then it is an empty package that brings its dependencies.
        if not files and not extra_files and not entry:
            continue
        if not files and entry and not extras[n].get("virtual"):
            die("%s has no files in %s (not installed there?)" % (n, target))
        deps = deps_of(n, {n}) | set(entry.get("needs", "").split())
        for d in deps:
            if d not in extras:
                die("%s needs %s, which is not an extra package" % (n, d))

        # Folders the image doesn't have
        dirs = set()
        for p in files + list(extra_files):
            d = os.path.dirname(p)
            while d and d not in base_dirs:
                dirs.add(d)
                d = os.path.dirname(d)

        # a virtual package has no version: its provider's
        version = extras[n].get("version") or \
            "-".join(sorted(extras[d].get("version") or "" for d in deps if d in extras)) or "1"
        fname = "pkg-%s-%s.tar.xz" % (n, safe(version))
        path = os.path.join(dest, fname)
        size = 0
        with tarfile.open(path, "w:xz") as tar:
            for d in sorted(dirs):
                st = os.stat(os.path.join(target, d)) if os.path.isdir(os.path.join(target, d)) \
                    else os.stat(target)
                tar.addfile(tarinfo(d, st, tarfile.DIRTYPE))
            for p in files:
                full = os.path.join(target, p)
                st = os.lstat(full)
                if os.path.islink(full):
                    tar.addfile(tarinfo(p, st, tarfile.SYMTYPE, os.readlink(full)))
                elif os.path.isfile(full):
                    ti = tarinfo(p, st, tarfile.REGTYPE)
                    if p in perms and perms[p][1]:
                        ti.mode = perms[p][0]
                        print("  %s: mode %o" % (p, ti.mode))
                    elif p in perms:
                        print("  note: %s should belong to %s; my-pkg installs it as root"
                              % (p, perms[p][2]))
                    ti.size = st.st_size
                    size += st.st_size
                    with open(full, "rb") as f:
                        tar.addfile(ti, f)
            for p, data in extra_files.items():
                st = os.stat(target)
                ti = tarinfo(p, st, tarfile.REGTYPE)
                ti.mode, ti.size, ti.mtime = 0o644, len(data), int(time.time())
                tar.addfile(ti, io.BytesIO(data))
                size += len(data)
        with open(path, "rb") as f:
            sha = hashlib.sha256(f.read()).hexdigest()
        menu = []
        if entry.get("run"):
            menu.append([entry.get("title", n), menu_command(entry),
                         entry.get("icon", "application-x-executable")])
        packages.append({
            "name": n,
            "version": version,
            "title": entry.get("title", n),
            "category": entry.get("category", LIBRARIES),
            "description": " ".join((entry.get("description") or help_text(buildroot, n)
                                     or n).split()),
            "size": os.path.getsize(path),
            "installed_size": size,
            "dependencies": sorted(deps),
            "file": fname,
            "sha256": sha,
            "menu": menu,
        })
        print("  %-20s %-16s %6d files %8.1f MB  %s" % (
            n, version[:16], len(files), os.path.getsize(path) / 1e6,
            ", ".join(sorted(deps))), flush=True)

    if mode == "add":
        packages = sorted(earlier + packages, key=lambda p: p["name"])
    index = {"format": 1, "system": system,
             "made": time.strftime("%Y-%m-%d %H:%M"), "packages": packages}
    with open(os.path.join(dest, "my-pkg-index.json"), "w") as f:
        json.dump(index, f, indent=1)
        f.write("\n")
    for stale in ("my-pkg-index.json.sig",):
        if os.path.exists(os.path.join(dest, stale)):
            os.remove(os.path.join(dest, stale))
    print("%d packages for my-distro %s in %s" % (len(packages), system, dest))


def check_catalog(catalog_path, dest):
    with open(os.path.join(dest, "my-pkg-index.json")) as f:
        names = {p["name"]: p for p in json.load(f)["packages"]}
    catalog = configparser.ConfigParser(interpolation=None)
    catalog.read(catalog_path)
    errors = ["%s is in the catalog but not built (not in packages.fragment or "
              "packages-qt6.fragment?)" % n for n in catalog.sections() if n not in names]
    for n, p in sorted(names.items()):
        errors += ["%s needs %s, which is not in the list" % (n, d)
                   for d in p.get("dependencies", []) if d not in names]
    if errors:
        die("\n  ".join(errors))
    print("%d packages; every catalog program and every dependency is there" % len(names))


# --- clean ------------------------------------------------------------------------------

def clean(out, update=None):
    path = os.path.join(out, ".extra-packages")
    if not os.path.exists(path):
        return
    with open(path) as f:
        extras = dict((line.split() + [""])[:2] for line in f if line.strip())
    # Keep every package's file list (see file_lists): the extra packages and
    # the image packages installed again below come back with empty ones
    for lst in glob.glob(os.path.join(out, "build", "*", ".files-list*.txt")):
        if os.path.getsize(lst) > 0:
            shutil.copyfile(lst, lst[:-4] + ".my-pkg")
    image = base_listing(update)[0] if update and os.path.exists(update) else set()
    reinstall = set()
    for which, folder in (("", "target"), ("-staging", "staging")):
        lists = file_lists(out, which)
        base = {}
        for n, paths in lists.items():
            if n not in extras:
                for p in paths:
                    base[p] = n
        root = os.path.realpath(os.path.join(out, folder))
        for n in extras:
            for p in lists.get(n, []):
                full = os.path.join(root, p)
                owner = base.get(p)
                if owner is None and folder == "target" and p in image:
                    # In the image, but no image package lists it: BusyBox
                    # installs its commands only where no file is yet (vi,
                    # xxd), so when vim came first, its list misses them.
                    owner = "busybox"
                if owner:
                    # an image file the package overwrote: put the original back
                    if folder == "target" and os.path.lexists(full):
                        os.remove(full)
                        reinstall.add(owner)
                    continue
                for f in (full, full + "c"):
                    if os.path.lexists(f) and not os.path.isdir(f):
                        os.remove(f)
                # The folders that are empty now go too (else the image gets
                # empty /usr/share/vim & co), up to the top-level ones
                d = os.path.dirname(p)
                while d.count("/") >= 1:
                    try:
                        os.rmdir(os.path.join(root, d))
                    except OSError:
                        break                    # not empty (or gone already)
                    d = os.path.dirname(d)
    for n, stamp_dir in extras.items():
        if stamp_dir == "-":
            continue
        d = os.path.join(out, stamp_dir)        # relative to OUT, or absolute
        for stamp in (".stamp_installed", ".stamp_target_installed",
                      ".stamp_staging_installed", ".stamp_images_installed"):
            if os.path.exists(os.path.join(d, stamp)):
                os.remove(os.path.join(d, stamp))
    os.remove(path)
    print(" ".join(sorted(reinstall)))


# --- chromium (1.7.0) ----------------------------------------------------------------------

CHROMIUM = "chromium"
CHROMIUM_TOP = "usr/lib/chromium-update"
CHROMIUM_DIR = os.path.join(HERE, "package", "my-chromium")
CHROMIUM_DESCRIPTION = (
    "A newer build of the web browser that came with the system, with Debian's "
    "security fixes. It is used instead of the system's Chromium until a system "
    "update brings one as new; removing it goes back to the system's Chromium.")


def read_debs_mk(path):
    """(Chromium's Debian version, the download links) from a debs.mk"""
    with open(path) as f:
        text = f.read()
    m = re.search(r"^MY_CHROMIUM_DEB_VERSION\s*=\s*(\S+)\s*$", text, re.M)
    urls = re.findall(r"^\s*(https?://\S+\.deb)\b", text, re.M)
    if not m or not urls:
        die("%s has no MY_CHROMIUM_DEB_VERSION or no .deb links (written by an old "
            "update-debs.py?)" % path)
    return m.group(1), urls


def read_hashes(path):
    """file name -> SHA-256, from a my-chromium.hash"""
    sums = {}
    with open(path) as f:
        for line in f:
            w = line.split()
            if len(w) == 3 and w[0] == "sha256":
                sums[w[2]] = w[1].lower()
    return sums


def read_locales(mk):
    """The languages the image's Chromium has (MY_CHROMIUM_LOCALES)"""
    with open(mk) as f:
        m = re.search(r"^MY_CHROMIUM_LOCALES\s*=\s*(.+)$", f.read(), re.M)
    if not m:
        die("no MY_CHROMIUM_LOCALES in " + mk)
    return m.group(1).split()


def deb_data(path):
    """(name, bytes) of the data.tar.* in a .deb (an ar archive)"""
    with open(path, "rb") as f:
        if f.read(8) != b"!<arch>\n":
            die("%s is not a .deb" % path)
        while True:
            head = f.read(60)
            if len(head) < 60:
                break
            name = head[:16].decode("ascii", "replace").strip().rstrip("/")
            size = int(head[48:58])
            data = f.read(size)
            if size % 2:
                f.read(1)                        # members start on even offsets
            if name.startswith("data.tar"):
                return name, data
    die("%s has no data.tar" % path)


def unpack_deb(path, dest):
    name, data = deb_data(path)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as t:
        try:
            t.extractall(dest, filter="tar")     # (no paths out of dest)
        except TypeError:                        # a Python without filters
            t.extractall(dest)


def image_info(update):
    """(system version, the image's Chromium version or "") from the image's
    root filesystem (a release's my-distro-update.tar.xz)"""
    want = {"etc/my-distro/version": "", "usr/lib/chromium/my-version": ""}
    with tarfile.open(update) as t:
        for m in t:
            n = os.path.normpath(m.name).lstrip("/")
            if n in want and m.isfile():
                want[n] = t.extractfile(m).read().decode().strip()
                if all(want.values()):
                    break
    return want["etc/my-distro/version"], want["usr/lib/chromium/my-version"]


def fetch_deb(url, path):
    req = urllib.request.Request(url, headers={"User-Agent": "my-distro-build"})
    with urllib.request.urlopen(req, timeout=300) as r, open(path + ".part", "wb") as f:
        shutil.copyfileobj(r, f, 1 << 20)
    os.replace(path + ".part", path)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def pack_tree(tree, top, path):
    """TOP (relative to TREE) and everything in it into the .tar.xz PATH,
    owned by root. Returns the size of its files."""
    size = 0
    with tarfile.open(path, "w:xz") as tar:
        def add(rel):
            nonlocal size
            full = os.path.join(tree, rel)
            st = os.lstat(full)
            if os.path.islink(full):
                tar.addfile(tarinfo(rel, st, tarfile.SYMTYPE, os.readlink(full)))
            elif os.path.isdir(full):
                ti = tarinfo(rel, st, tarfile.DIRTYPE)
                ti.mode &= 0o755
                tar.addfile(ti)
            elif os.path.isfile(full):
                ti = tarinfo(rel, st, tarfile.REGTYPE)
                ti.mode &= 0o755                 # no setuid, no group/other writing
                ti.size = st.st_size
                size += st.st_size
                with open(full, "rb") as f:
                    tar.addfile(ti, f)
            else:
                die("%s is not a file, folder or link" % full)
        add(top)
        for d, dirs, files in os.walk(os.path.join(tree, top)):
            dirs.sort()
            for n in sorted(dirs) + sorted(files):
                add(os.path.relpath(os.path.join(d, n), tree))
    return size


def chromium(update, work, dest, patchelf="patchelf"):
    system, base = image_info(update)
    if not system:
        die("%s has no etc/my-distro/version: not an image" % update)
    if not base:
        die("the image %s (my-distro %s) has no usr/lib/chromium/my-version: only images "
            "from 1.7.0 on can take a Chromium update" % (update, system))
    version, urls = read_debs_mk(os.path.join(work, "debs.mk"))
    if deb_compare(version, base) <= 0:
        die("Chromium %s is not newer than the image's (%s): nothing to publish. (Debian "
            "has no newer build yet, or SNAPSHOT is too old.)" % (version, base))
    index_path = os.path.join(dest, "my-pkg-index.json")
    if not os.path.exists(index_path):
        die("%s is missing: the package list of the release my-distro %s (make packages, or "
            "download it from the release)" % (index_path, system))
    with open(index_path) as f:
        index = json.load(f)
    if index.get("system") != system:
        die("%s is for my-distro %s, the image is %s" % (index_path, index.get("system"), system))

    # The .deb files, checked against Debian's sums
    sums = read_hashes(os.path.join(work, "my-chromium.hash"))
    root = os.path.join(work, "root")
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(os.path.join(work, "debs"), exist_ok=True)
    for url in urls:
        fn = os.path.basename(url)
        path = os.path.join(work, "debs", fn)
        if fn not in sums:
            die("%s is not in my-chromium.hash" % fn)
        if not os.path.exists(path) or sha256_file(path) != sums[fn]:
            print("  downloading %s" % fn, flush=True)
            fetch_deb(url, path)
        if sha256_file(path) != sums[fn]:
            die("%s: wrong SHA-256 sum (not the file Debian lists)" % fn)
        unpack_deb(path, root)

    # Chromium's folder, as in the image
    sub = os.path.join(CHROMIUM_TOP, safe(version))
    tree = os.path.join(work, "tree")
    shutil.rmtree(tree, ignore_errors=True)
    folder = os.path.join(tree, sub)
    os.makedirs(os.path.dirname(folder))
    subprocess.run(["sh", os.path.join(CHROMIUM_DIR, "install-tree"), root, folder, patchelf]
                   + read_locales(os.path.join(CHROMIUM_DIR, "my-chromium.mk")), check=True)
    if not os.path.isfile(os.path.join(folder, "chromium.bin")):
        die("install-tree made no chromium.bin")
    with open(os.path.join(folder, "my-version"), "w") as f:
        f.write(version + "\n")
    os.chmod(os.path.join(folder, "my-version"), 0o644)

    os.makedirs(dest, exist_ok=True)
    fname = "pkg-%s-%s.tar.xz" % (CHROMIUM, safe(version))
    path = os.path.join(dest, fname)
    print("Packing %s..." % fname, flush=True)
    size = pack_tree(tree, sub, path)
    entry = {
        "name": CHROMIUM,
        "version": version,
        "kind": CHROMIUM,
        "title": "Chromium update",
        "category": "Internet",
        "description": CHROMIUM_DESCRIPTION,
        "size": os.path.getsize(path),
        "installed_size": size,
        "dependencies": [],
        "file": fname,
        "sha256": sha256_file(path),
        "menu": [],
    }
    merge_chromium(index, entry, dest)
    with open(index_path, "w") as f:
        json.dump(index, f, indent=1)
        f.write("\n")
    if os.path.exists(index_path + ".sig"):
        os.remove(index_path + ".sig")           # signed again by make release-packages
    print("Chromium %s for my-distro %s (image: %s): %s, %.1f MB" % (
        version, system, base, fname, os.path.getsize(path) / 1e6))


def merge_chromium(index, entry, dest):
    """The Chromium update into the package list, in place of an older one
    (whose file goes too)."""
    for p in index.get("packages", []):
        if p["name"] == entry["name"]:
            if p.get("kind") != entry["kind"]:
                die("the package list has another package called %s" % entry["name"])
            if p.get("file") != entry["file"] and os.path.exists(os.path.join(dest, p["file"])):
                os.remove(os.path.join(dest, p["file"]))
    index["packages"] = [p for p in index.get("packages", []) if p["name"] != entry["name"]]
    index["packages"].append(entry)
    index["made"] = time.strftime("%Y-%m-%d %H:%M")


def main():
    a = sys.argv[1:]
    if a[:1] == ["check-config"] and len(a) in (4, 5):
        check_config(*a[1:])
    elif a[:1] == ["cut"] and len(a) in (7, 8):
        cut(*a[1:])
    elif a[:1] == ["check-catalog"] and len(a) == 3:
        check_catalog(*a[1:])
    elif a[:1] == ["clean"] and len(a) in (2, 3):
        clean(*a[1:])
    elif a[:1] == ["chromium"] and len(a) in (4, 5):
        chromium(*a[1:])
    else:
        die("usage: check-config OUT WORK FRAGMENT [ROUND] | cut OUT WORK BUILDROOT UPDATE "
            "CATALOG DEST [add] | check-catalog CATALOG DEST | clean OUT [UPDATE] | "
            "chromium UPDATE WORK DEST [PATCHELF]")


if __name__ == "__main__":
    main()
