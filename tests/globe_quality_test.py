# Checks Globe Quality on the options' Graphics tab (apps/oc4core/python/oc4options.py): its rows are
# no longer greyed out (Render Quality's still are), a choice goes to the host at once
# (set_globe_quality: the far ground's picture, MapView) and into profile.ini, and a restart
# sends it again.
#
# oc4options runs with player_options_test's stand-ins for the host and the modules it imports.
#   python3 globe_quality_test.py <apps/oc4core/python>

import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import player_options_test as po

check = po.check


def start(folder):
	host, options = po.start(folder)
	host.globe = []
	host.set_globe_quality = lambda level: host.globe.append(level)
	options._applyGraphics() # (as at the program's start, the host's stand-in in place now)
	return host, options


def main():
	sys.path.insert(0, sys.argv[1])
	folder = tempfile.mkdtemp()
	try:
		# No profile: High.
		host, options = start(folder)
		check(host.globe[-1:] == [0], "High to the host until chosen: %s" % host.globe)

		# The rows: Globe Quality's can be used, Render Quality's are greyed with the tip.
		ctrl = po.optionsScreen(options)
		for name in ('GlobeViewLabel', 'GlobeViewDropdownBox', 'GraphicsQualityLabel', 'RenderQualityDropdownBox'):
			ctrl.attachLabel('GraphicsForm', name, u'') if name.endswith('Label') else \
				ctrl.attachDropDown('GraphicsForm', name, u'', (u'High', u'Medium', u'Low'), 'optionscallbacks', 'x', name, 0)
		check(not ctrl._byName['GlobeViewDropdownBox'].disabled and not ctrl._byName['GlobeViewLabel'].disabled, "Globe Quality's row can be used")
		check(ctrl._byName['RenderQualityDropdownBox'].disabled and ctrl._byName['GraphicsQualityLabel'].disabled, "Render Quality's row is greyed out")
		check(ctrl._byName['RenderQualityDropdownBox'].tip == options._NOT_DONE_TIP, "with the tip saying so")

		# Chosen as the game's callback does (UserProfile.setGlobeViewRenderLevel): at once, and kept.
		profile = options._UserProfile()
		for level in (2, 1):
			profile.setGlobeViewRenderLevel(level)
			check(host.globe[-1] == level, "level %d to the host at once: %s" % (level, host.globe))
			check(('globeView=%d' % level) in po.profileLines(folder), "and in profile.ini")
		check(profile.getGlobeViewRenderLevel() == 1, "the profile reads it back")

		# A restart: the profile's again.
		host, options = start(folder)
		check(host.globe[-1:] == [1], "after a restart: %s" % host.globe)

		# Out of range (an edited profile.ini): clamped for the host.
		options._UserProfile().setGlobeViewRenderLevel(7)
		check(host.globe[-1] == 2, "7 sent as Low: %s" % host.globe)
	finally:
		shutil.rmtree(folder, ignore_errors=True)

	if po.failures:
		print("globe_quality_test: %d failed" % len(po.failures))
		return 1
	print("globe_quality_test: all passed")
	return 0


if __name__ == '__main__':
	sys.exit(main())
