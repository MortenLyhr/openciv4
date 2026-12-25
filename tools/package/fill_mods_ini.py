#!/usr/bin/env python3
"""A release's mod list: apps/oc4core/mods.ini with the url and sha256 of one entry filled in
(the BULL-x64 core the release workflow built and uploads for this platform).

    fill_mods_ini.py <mods.ini> <id> <platform> <url> <zip> <out mods.ini>"""
import hashlib
import sys

src, mod_id, platform, url, archive, out = sys.argv[1:7]
sha = hashlib.sha256(open(archive, 'rb').read()).hexdigest()
lines = open(src, encoding='utf-8').read().splitlines()
sections = []  # (first line, last line) of each [section]
for i, line in enumerate(lines):
    if line.strip().startswith('['):
        sections.append([i, len(lines)])
        if len(sections) > 1:
            sections[-2][1] = i
filled = 0
for start, end in sections:
    keys = {}
    for i in range(start + 1, end):
        if '=' in lines[i] and not lines[i].lstrip().startswith(';'):
            keys[lines[i].split('=', 1)[0].strip().lower()] = i
    get = lambda k: lines[keys[k]].split('=', 1)[1].strip() if k in keys else ''
    if get('id') == mod_id and get('platform') == platform:
        lines[keys['url']] = 'url = ' + url
        lines[keys['sha256']] = 'sha256 = ' + sha
        if 'core' in keys:  # (the mark of another build's core: this one's zip brings its own, or has none)
            lines[keys['core']] = ''
        filled += 1
if filled != 1:
    sys.exit('%s: %d entries with id %s for %s' % (src, filled, mod_id, platform))
open(out, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
print('%s: %s %s' % (out, platform, sha))
