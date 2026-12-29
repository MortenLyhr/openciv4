# Checks High Detail Terrain on the options screen's Graphics tab (apps/oc4core/python/oc4options.py):
# on until turned off (OpenCiv4's choice, as the original's High graphics level leaves it), the
# check box no longer greyed, a change goes to the host and into the profile, Graphics Level Low
# turns it off (as the original's preset, measured in Wine), High leaves it, Restore Defaults puts
# it back on.
#
# oc4options runs with player_options_test's stand-ins for the host and the modules it imports.
#   python3 terrain_option_test.py <apps/oc4core/python>

import os
import shutil
import sys
import tempfile
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import player_options_test as po

check = po.check
HIRES, FULLSCREEN = 10, 8 # (CIV4GraphicOptionInfos.xml's order)
NAMES = ('SINGLE_UNIT_GRAPHICS', 'HEALTH_BARS', 'CITY_DETAIL', 'NO_COMBAT_ZOOM', 'NO_ENEMY_GLOW', 'FROZEN_ANIMATIONS', 'EFFECTS_DISABLED',
	'GLOBE_VIEW_BUILDINGS_DISABLED', 'FULLSCREEN', 'LOWRES_TEXTURES', 'HIRES_TERRAIN', 'NO_MOVIES', 'CITY_RADIUS')


class Host(po.Host):
	def __init__(self, path):
		po.Host.__init__(self, path)
		self.graphics = {}

	def reset_graphic_options(self):
		self.graphics = {}

	def set_graphic_option(self, i, on):
		self.graphics[int(i)] = bool(on)


def start(folder):
	host, options = po.start(folder, Host)
	m = sys.modules['CvPythonExtensions']
	m.GraphicOptionTypes = types.SimpleNamespace(NUM_GRAPHICOPTION_TYPES=len(NAMES), **dict(('GRAPHICOPTION_' + n, i) for i, n in enumerate(NAMES)))

	class Info(object):
		def __init__(self, i):
			self.i = i

		def getDefault(self):
			return self.i in (7, 8) # (the XML: Globe View Buildings Disabled and Full-screen on, High Detail Terrain off)
	m.CyGlobalContext.getGraphicOptionsInfoByIndex = lambda self, i: Info(i)
	return host, options


def main():
	sys.path.insert(0, sys.argv[1])
	folder = tempfile.mkdtemp()
	try:
		host, options = start(folder)
		profile = options._UserProfile()
		check(profile.getGraphicOption(HIRES) is True, "no profile: High Detail Terrain on")
		check(profile.getGraphicOption(FULLSCREEN) is False, "and full screen still off until chosen")
		name = 'GraphicOptionCheckbox_%d' % HIRES
		check(name not in options._notDone(), "its check box is not greyed")
		ctrl = po.optionsScreen(options)
		ctrl.attachCheckBox('GraphicsForm', name, 'High Detail Terrain', 'optionscallbacks', 'handleGraphicOptionsClicked', name, profile.getGraphicOption(HIRES))
		n = ctrl._byName[name]
		check(not getattr(n, 'disabled', False), "the box can be clicked")
		check(n.tip != options._NOT_DONE_TIP, "without the not-done tool tip")

		profile.setGraphicOption(HIRES, False)
		check(host.graphics.get(HIRES) is False, "off goes to the host: %s" % host.graphics)
		check(profile.getGraphicOption(HIRES) is False, "and the profile has it off")
		host, options = start(folder)
		profile = options._UserProfile()
		check(profile.getGraphicOption(HIRES) is False, "after a restart still off")
		check(host.graphics.get(HIRES) is False, "and the host is told at the start: %s" % host.graphics)

		profile.setGraphicOption(HIRES, True)
		profile.setGraphicsLevel(2)
		check(profile.getGraphicOption(HIRES) is False, "Graphics Level Low turns it off")
		profile.setGraphicOption(HIRES, True)
		profile.setGraphicsLevel(0)
		check(profile.getGraphicOption(HIRES) is True, "Graphics Level High leaves it on")
		profile.setGraphicOption(HIRES, False)
		profile.setGraphicsLevel(0)
		check(profile.getGraphicOption(HIRES) is False, "and leaves it off")

		options._UserProfile().resetOptions(sys.modules['CvPythonExtensions'].TabGroupTypes.TABGROUP_GRAPHICS)
		check(profile.getGraphicOption(HIRES) is True, "Restore Defaults: on again")
		check(HIRES not in host.graphics, "the host left with its default (on): %s" % host.graphics)
	finally:
		shutil.rmtree(folder, ignore_errors=True)
	if po.failures:
		print("%d failed" % len(po.failures))
		sys.exit(1)
	print("terrain option: all passed")


if __name__ == '__main__':
	main()
