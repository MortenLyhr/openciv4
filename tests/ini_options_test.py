# Checks the options screen's OpenCiv4 tab for CivilizationIV.ini's settings the original sets only
# in its ini (apps/oc4core/python/oc4options.py): NoTechSplash, NoEventMessages, AutoSaveInterval,
# MaxAutoSaves (and openciv4's own autosaves), FIELD_OF_VIEW, SetMaxFrameRate. Their defaults are
# the ini's, a choice goes to the host and into profile.ini at once, and a restart reads it back.
#
# oc4options runs with player_options_test's stand-ins for the host and the modules it imports.
#   python3 ini_options_test.py <apps/oc4core/python>

import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import player_options_test as po

check = po.check


def start(folder):
	# (oc4screens' hook for typing into an edit box, in player_options_test's stand-in)
	real = po.Anything
	class Screens(real):
		pass
	po.Anything = Screens
	Screens.editTyped = []
	try:
		host, options = po.start(folder)
	finally:
		po.Anything = real
	host.ini = None
	host.set_ini_options = lambda *args: setattr(host, 'ini', args)
	host.cheats = None
	host.set_cheat_mode = lambda on: setattr(host, 'cheats', on)
	host.speed = None
	host.set_speed_options = lambda *args: setattr(host, 'speed', args)
	host.scale = None
	host.set_render_scale = lambda percent: setattr(host, 'scale', percent)
	host.half = None
	host.set_half_textures = lambda groups, picture, line: setattr(host, 'half', (groups, line))
	defines = {'FIELD_OF_VIEW': 42.0}
	context = sys.modules['CvPythonExtensions'].CyGlobalContext
	context.getDefineFLOAT = lambda self, name: defines.get(name, 0.0)
	context.setDefineFLOAT = lambda self, name, value: defines.__setitem__(name, value)
	options._applyIniOptions() # (as at the program's start, the host's stand-in in place now)
	check(host.ini is not None and defines['FIELD_OF_VIEW'] == 42.0, "before a game: the host has them, the defines untouched")
	options.gameStarted()
	return host, options, defines


def typed(options, ctrl, key, text):
	"""Typed into the number box of the profile's key, as oc4screens tells after the keys."""
	n = ctrl._byName['Oc4Edit' + key]

	class Box(object):
		pass
	w = Box()
	w.name, w.text = 'OptW%d' % n.id, text
	options._editTyped(w)


def main():
	sys.path.insert(0, sys.argv[1])
	folder = tempfile.mkdtemp()
	try:
		# No profile: the ini's defaults.
		host, options, defines = start(folder)
		check(host.ini == (False, False, 4, 5, False, 0), "defaults to the host: %s" % (host.ini,))
		check(defines['FIELD_OF_VIEW'] == 42.0, "the XML's field of view kept")
		check(host.cheats is False, "no cheat mode until chosen: %s" % host.cheats)
		check(host.speed == (False,), "what saves work is on until chosen otherwise: %s" % (host.speed,))
		check(host.scale == 100, "the map at full resolution until chosen: %s" % host.scale)
		ctrl = po.optionsScreen(options)
		check(ctrl._byName[options.RENDER_SCALE_DROPDOWN].items == (u'Full', u'1/2', u'1/4'), "map resolution's choices")
		edits = sorted(n.name for n in ctrl._nodes.values() if n.kind == 'edit')
		check(edits == sorted('Oc4Edit' + k for k in ('autoSaveInterval', 'autoSavesKept', 'fieldOfView', 'maxFrameRate')), "number boxes: %s" % edits)
		check(ctrl._byName['Oc4EditautoSaveInterval'].text == u'4', "the interval box shows 4")

		# Chosen: both check boxes, an autosave every turn, 10 kept, openciv4's, field of view 60, 30 frames.
		po.click(options, ctrl, options.NO_TECH_SPLASH_CHECKBOX)
		po.click(options, ctrl, options.NO_EVENT_MESSAGES_CHECKBOX)
		po.click(options, ctrl, options.OPENCIV4_AUTOSAVES_CHECKBOX)
		po.click(options, ctrl, options.CHEAT_MODE_CHECKBOX)
		check(host.cheats is True, "cheat mode chosen, to the host: %s" % host.cheats)
		po.click(options, ctrl, options.DRAW_HIDDEN_CHECKBOX)
		check(host.speed == (True,), "every frame drawn while hidden, to the host: %s" % (host.speed,))
		check('drawHidden=1' in po.profileLines(folder), "and in profile.ini at once")
		options._call(ctrl._byName[options.RENDER_SCALE_DROPDOWN], (1, 'renderScale'))
		check(host.scale == 50, "map resolution 1/2, to the host: %s" % host.scale)
		check('renderScale=1' in po.profileLines(folder), "and in profile.ini at once")
		typed(options, ctrl, 'autoSaveInterval', u'1')
		typed(options, ctrl, 'autoSavesKept', u'10')
		typed(options, ctrl, 'fieldOfView', u'60')
		typed(options, ctrl, 'maxFrameRate', u'3x0') # (digits only)
		check(host.ini == (True, True, 1, 10, True, 30), "chosen, to the host: %s" % (host.ini,))
		check(defines['FIELD_OF_VIEW'] == 60.0, "the field of view replaced: %s" % defines['FIELD_OF_VIEW'])
		lines = po.profileLines(folder)
		check({'noTechSplash=1', 'noEventMessages=1', 'openciv4AutoSaves=1', 'autoSaveInterval=1', 'autoSavesKept=10',
			'fieldOfView=60', 'maxFrameRate=30'} <= lines, "in profile.ini at once: %s" % sorted(lines))

		# A restart: the profile's again.
		host, options, defines = start(folder)
		check(host.ini == (True, True, 1, 10, True, 30), "after a restart: %s" % (host.ini,))
		check(host.cheats is True, "cheat mode after a restart: %s" % host.cheats)
		check(host.speed == (True,), "what saves work, after a restart: %s" % (host.speed,))
		check(host.scale == 50, "map resolution after a restart: %s" % host.scale)
		ctrl = po.optionsScreen(options)
		check(ctrl._byName[options.RENDER_SCALE_DROPDOWN].value == 1, "the drop-down shows 1/2")
		check(defines['FIELD_OF_VIEW'] == 60.0, "after a restart, the field of view: %s" % defines['FIELD_OF_VIEW'])

		# The language: English at first; a choice on the Game tab is kept, and the host has it at
		# the next start (as the module loads, before the game core reads its texts).
		check('language=0' in po.profileLines(folder), "English until chosen")
		sys.modules['optionscallbacks'].handleLanguagesDropdownBoxInput = lambda args: 1
		ctrl = po.optionsScreen(options)
		ctrl.attachDropDown('LangHBox', 'LanguagesDropdownBox', '', ('English', 'Francais', 'Deutsch'), 'optionscallbacks',
			'handleLanguagesDropdownBoxInput', 'LanguagesDropdownBox', 0)
		options._call(ctrl._byName['LanguagesDropdownBox'], (2, 'LanguagesDropdownBox'))
		check('language=2' in po.profileLines(folder), "the language in profile.ini at once")
		set_ = []
		po.Host.set_language = lambda self, language: set_.append(language)
		try:
			host, options, defines = start(folder)
		finally:
			del po.Host.set_language
		check(set_ == [2], "the language to the host at the start: %s" % set_)

		# An empty box is 0: no autosaves; the field of view the XML's again.
		ctrl = po.optionsScreen(options)
		typed(options, ctrl, 'autoSaveInterval', u'')
		typed(options, ctrl, 'fieldOfView', u'0')
		check(host.ini[2] == 0, "an empty interval: none (%s)" % (host.ini,))
		check(defines['FIELD_OF_VIEW'] == 42.0, "field of view 0: the XML's again (%s)" % defines['FIELD_OF_VIEW'])

		# Textures at half size: each group's drop-down, and the Graphics tab's Low Resolution
		# Textures, which is its three groups (terrain 1, units 2, leaders 8; the interface 4 apart).
		check(host.half[0] == 0, "textures at full size until chosen: %s" % (host.half,))
		check([ctrl._byName['Oc4Texture' + k].items for k in ('halfTerrain', 'halfInterface')] == [(u'Full', u'1/2')] * 2, "the texture choices")
		lowres = options._lowResIndex()
		pick = lambda key, i: options._call(ctrl._byName['Oc4Texture' + key], (i, key))
		pick('halfTerrain', 1)
		check(host.half == (1, 'Loading textures at half size...'), "terrain at half size, with the loading line: %s" % (host.half,))
		check(not options._lowResOn(), "Low Resolution Textures not ticked by one group")
		pick('halfInterface', 1)
		pick('halfUnits', 1)
		check(not options._lowResOn() and host.half[0] == 7, "nor by three that are not its own: %s" % (host.half,))
		pick('halfLeaders', 1)
		check(options._lowResOn() and host.half[0] == 15, "ticked when its three are half: %s" % (host.half,))
		check({'halfTerrain=1', 'halfUnits=1', 'halfInterface=1', 'halfLeaders=1'} <= po.profileLines(folder), "in profile.ini at once")
		options._UserProfile().setGraphicOption(lowres, False)
		check(host.half == (4, 'Loading textures at full size...'), "unticked: its three full again, the interface kept: %s" % (host.half,))
		options._UserProfile().setGraphicOption(lowres, True)
		check(host.half[0] == 15, "ticked: its three half: %s" % (host.half,))
		pick('halfUnits', 0)
		check(not options._lowResOn() and host.half[0] == 13, "one of its three by hand: unticked: %s" % (host.half,))
		host, options, defines = start(folder)
		check(host.half[0] == 13 and not options._lowResOn(), "after a restart: %s" % (host.half,))
		ctrl = po.optionsScreen(options)

		# Restore Defaults on the tab: the map at full resolution again, the drop-down too.
		options.handleOc4Reset(None)
		check(host.scale == 100 and 'renderScale=0' in po.profileLines(folder), "Restore Defaults: full again (%s)" % host.scale)
		check(ctrl._byName[options.RENDER_SCALE_DROPDOWN].value == 0, "the drop-down shows Full")
		check(host.half[0] == 0 and ctrl._byName['Oc4TexturehalfTerrain'].value == 0, "... and the textures at full size: %s" % (host.half,))
	finally:
		shutil.rmtree(folder, ignore_errors=True)

	if po.failures:
		print("ini_options_test: %d failed" % len(po.failures))
		return 1
	print("ini_options_test: all passed")
	return 0


if __name__ == '__main__':
	sys.exit(main())
