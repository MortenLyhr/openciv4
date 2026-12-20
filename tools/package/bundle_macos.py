#!/usr/bin/env python3
"""Makes an app bundle's code self-contained: every library its Mach-O files (in Contents/MacOS and
Contents/Resources) load from outside the system (/usr/lib, /System) is copied into
Contents/MacOS and loaded through @rpath, which each file points there (@loader_path/...). Then
every file is signed ad hoc, as Apple Silicon needs for any code whose load commands changed.

    bundle_macos.py <app>/Contents [folders to look for @rpath libraries in ...]

Python's own extension modules that need readline, gdbm, curses or Tk are dropped instead: the
game does not use them. (_hashlib stays, with its OpenSSL: pyenv's Python has no other md5/sha.)"""

import os
import shutil
import subprocess
import sys

SYSTEM = ('/usr/lib/', '/System/')
UNWANTED = ('libreadline', 'libgdbm', 'libncurses', 'libpanel', 'libform', 'libmenu', 'libtcl', 'libtk')


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout


def is_macho(path):
    with open(path, 'rb') as f:
        magic = f.read(4)
    return magic in (b'\xcf\xfa\xed\xfe', b'\xce\xfa\xed\xfe', b'\xca\xfe\xba\xbe')


def deps(path):
    """The libraries a file loads (otool -L), without its own install name."""
    lines = run('otool', '-L', path).splitlines()[1:]
    out = [l.strip().split(' (')[0] for l in lines]
    own = run('otool', '-D', path).splitlines()[1:]
    return [d for d in out if d not in own]


def rpaths(path):
    lines = run('otool', '-l', path).splitlines()
    out = []
    for i, l in enumerate(lines):
        if l.strip() == 'cmd LC_RPATH':
            out.append(lines[i + 2].strip().split(' ')[1])
    return out


def resolve(dep, path, search):
    """A dependency's file: absolute, or @rpath / @loader_path / @executable_path against the
    file's own rpaths and the search folders."""
    if dep.startswith('/'):
        return dep
    name = dep.split('/', 1)[1] if '/' in dep else dep
    dirs = [os.path.dirname(path)] + search
    for r in rpaths(path):
        if not r.startswith('@'):
            dirs.append(r)
    for d in dirs:
        if os.path.exists(os.path.join(d, name)):
            return os.path.join(d, name)
    return None


def minos(path):
    """The oldest macOS a file was built for, as numbers ((13, 3)); () when it does not say."""
    words = run('otool', '-l', path).split()
    for key in ('minos', 'LC_VERSION_MIN_MACOSX'):
        if key in words:
            i = words.index(key)
            value = words[i + 1] if key == 'minos' else words[words.index('version', i) + 1]
            return tuple(int(v) for v in value.split('.'))
    return ()


def main():
    contents = os.path.abspath(sys.argv[1])
    folder = os.path.join(contents, 'MacOS')
    search = [os.path.abspath(p) for p in sys.argv[2:]]
    files = []
    for root, _, names in os.walk(contents):
        for n in names:
            p = os.path.join(root, n)
            if not os.path.islink(p) and os.path.isfile(p) and is_macho(p):
                files.append(p)
    done = set()
    queue = list(files)
    while queue:
        path = queue.pop()
        if path in done:
            continue
        done.add(path)
        os.chmod(path, 0o755)
        changes = []
        for dep in deps(path):
            if dep.startswith(SYSTEM):
                continue
            src = resolve(dep, path, search)
            if not src:
                if path.endswith('.so'):
                    print('dropping %s (needs %s)' % (os.path.relpath(path, contents), dep))
                    os.remove(path)
                    break
                sys.exit('%s needs %s, which is not found' % (path, dep))
            if path.endswith('.so') and os.path.basename(src).startswith(UNWANTED):
                print('dropping %s (needs %s)' % (os.path.relpath(path, contents), dep))
                os.remove(path)
                break
            name = os.path.basename(src)
            target = os.path.join(folder, name)
            if not os.path.exists(target):
                shutil.copy2(os.path.realpath(src), target)
                os.chmod(target, 0o755)
                run('install_name_tool', '-id', '@rpath/' + name, target)
                queue.append(target)
            changes += ['-change', dep, '@rpath/' + name]
        else:
            if changes:
                run('install_name_tool', *changes, path)
            for r in rpaths(path):
                if not r.startswith('@'):
                    run('install_name_tool', '-delete_rpath', r, path)
            rel = os.path.relpath(folder, os.path.dirname(path))
            want = '@loader_path' if rel == '.' else '@loader_path/' + rel
            if want not in rpaths(path):
                run('install_name_tool', '-add_rpath', want, path)
    for root, _, names in os.walk(contents):
        for n in names:
            p = os.path.join(root, n)
            if not os.path.islink(p) and os.path.isfile(p) and is_macho(p):
                run('codesign', '--force', '--sign', '-', p)
                for dep in deps(p):
                    if not dep.startswith(SYSTEM) and not dep.startswith('@rpath/'):
                        sys.exit('%s still loads %s' % (p, dep))
                # (a library built for a newer macOS than the program, as Homebrew's are, may not load on the oldest)
                if minos(p) > minos(os.path.join(folder, 'oc4core')):
                    sys.exit('%s is built for macOS %s, newer than oc4core' % (p, '.'.join(map(str, minos(p)))))


if __name__ == '__main__':
    main()
