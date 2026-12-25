# Checks the options screen's Blue Marble tab (apps/oc4core/python/oc4options.py): there only while the art
# pack is installed, a check box for each part it has, all off at first; a choice goes to the host and into
# profile.ini at once, and a restart reads it back.
#
#   python3 art_options_test.py <apps/oc4core/python>

import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import player_options_test as po

check = po.check


def start(folder, there):
	class Host(po.Host):
		on = None

		def art_parts(self):
			return list(there)

		def set_art_parts(self, on):
			self.on = sorted(on)
	return po.start(folder, Host)


def main():
	sys.path.insert(0, sys.argv[1])
	folder = tempfile.mkdtemp()
	try:
		host, options = start(folder, [])
		check(options.ART_FORM not in po.optionsScreen(options)._byName, "no pack: no tab")
		check(not host.on, "no pack: nothing on: %s" % host.on)

		host, options = start(folder, ['artGround', 'artClouds'])
		ctrl = po.optionsScreen(options)
		check(options.ART_FORM in ctrl._byName, "the pack: its tab")
		boxes = sorted(n for n in ctrl._byName if n.startswith('Oc4Artart'))
		check(boxes == ['Oc4ArtartClouds', 'Oc4ArtartGround'], "a box for each part it has: %s" % boxes)
		check(host.on == [], "all off at first: %s" % host.on)
		po.click(options, ctrl, 'Oc4ArtartGround')
		check(host.on == ['artGround'], "a part on, at once: %s" % host.on)
		check('artGround=1' in po.profileLines(folder), "in profile.ini at once")

		host, options = start(folder, ['artGround', 'artClouds'])
		check(host.on == ['artGround'], "after a restart: %s" % host.on)
		po.optionsScreen(options)
		options.handleArtAll(('Oc4ArtAll',))
		check(host.on == ['artClouds', 'artGround'], "all the parts there are: %s" % host.on)
		options.handleArtReset(('x',))
		check(host.on == [], "Restore Defaults, all off: %s" % host.on)
	finally:
		shutil.rmtree(folder, ignore_errors=True)
	if po.failures:
		print("art_options_test: %d failed" % len(po.failures))
		return 1
	print("art_options_test: all passed")
	return 0


if __name__ == '__main__':
	sys.exit(main())
