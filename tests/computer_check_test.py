# Checks the options' computer check (apps/oc4core/python/oc4options.py): what kind of graphics card
# a name, vendor or architecture means, the settings recommended for it, that the first start takes
# them and the first game says so, that a later start keeps what the player has, and the OpenCiv4
# tab's line and Use These button.
#
# oc4options runs with player_options_test's stand-ins for the host and the modules it imports.
#   python3 computer_check_test.py <apps/oc4core/python>

import os
import shutil
import sys
import tempfile
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import player_options_test as po
import ini_options_test as io

check = po.check

# (their places in CIV4GraphicOptionInfos.xml)
GRAPHIC = dict(GRAPHICOPTION_SINGLE_UNIT_GRAPHICS=0, GRAPHICOPTION_FROZEN_ANIMATIONS=5, GRAPHICOPTION_EFFECTS_DISABLED=6,
	GRAPHICOPTION_GLOBE_VIEW_BUILDINGS_DISABLED=7, GRAPHICOPTION_FULLSCREEN=8, GRAPHICOPTION_LOWRES_TEXTURES=9,
	GRAPHICOPTION_HIRES_TERRAIN=10)


def start(folder):
	host, options, defines = io.start(folder)
	options._cpe.GraphicOptionTypes = types.SimpleNamespace(**GRAPHIC)
	said = []

	class Interface(object):
		def addImmediateMessage(self, text, sound=''):
			said.append(text)
	options._cpe.CyInterface = Interface
	options._gameStarted[0] = False
	return host, options, said


def main():
	sys.path.insert(0, sys.argv[1])
	folder = tempfile.mkdtemp()
	try:
		host, options, said = start(folder)
		kind = options._gpuKind
		for args, want in (
				(('llvmpipe (LLVM 15.0.4, 256 bits)', '', '', False), 'software'),
				(('', 'google', 'swiftshader', True), 'software'),
				(('NVIDIA GeForce GTX 970', '', '', False), 'dedicated'),
				(('', 'nvidia', 'ampere', False), 'dedicated'),
				(('Apple M1', '', '', False), 'dedicated'),
				(('Intel(R) UHD Graphics 620', '', '', False), 'integrated'),
				(('', 'intel', 'gen-12lp', False), 'integrated'),
				(('Intel(R) Arc(tm) A380 Graphics (DG2)', '', '', False), 'dedicated'),
				(('AMD Radeon(TM) Graphics', '', '', False), 'integrated'),
				(('ASUS Radeon RX 470 Series', '', '', False), 'dedicated'),
				(('', 'amd', 'gcn-5', False), 'unknown'),
				(('', 'qualcomm', 'adreno-7xx', False), 'integrated'),
				(('AMD 15D8:C9', '', '', False), 'unknown')):
			check(kind(*args) == want, "%s: %s, not %s" % (args, kind(*args), want))
		rec = options._recommend
		check(rec('software', 8, 1920) == (2, 2, 0, 30), "no card: Low, the map at 1/4, 30 frames")
		check(rec('integrated', 8, 1920) == (1, 0, 0, 0), "integrated at 1920: Medium, the map full")
		check(rec('integrated', 8, 2560) == (1, 1, 0, 0), "integrated, wider: the map at 1/2")
		check(rec('dedicated', 4, 1920) == (1, 0, 0, 30), "4 threads: Medium, 30 frames")
		check(rec('unknown', 6, 3840) == (0, 1, 0, 0), "not known, 4K: High, the map at 1/2")
		check(rec('unknown', 6, 1920) == (0, 0, 0, 0), "not known, 1920: as the original's defaults")
		check(rec('dedicated', 16, 3840) == (0, 0, 0, 0), "a card of its own: as the original's defaults")

		# Before the window has its card: the tab says so, and has no button.
		ctrl = po.optionsScreen(options)
		check(ctrl._byName[options.RECOMMEND_LABEL].text.startswith(u'This computer: not checked'), "not checked yet")
		check('Oc4UseRecommended' not in ctrl._byName, "no button yet")

		# A scripted run: seen, nothing taken.
		options.computerSeen('Intel(R) UHD Graphics 620', '', '', False, 4, 2560, True)
		check(options._profile['graphicsLevel'] == 0 and options._profile['renderScale'] == 0 and options._computer['firstStart'],
			"a scripted run takes nothing")

		# The first start: an integrated card on a wide screen with 4 threads. Its settings are taken.
		check(options._computer['firstStart'], "no profile.ini: the first start")
		options.computerSeen('Intel(R) UHD Graphics 620', '', '', False, 4, 2560)
		p = options._profile
		check(p['graphicsLevel'] == 1 and p['renderScale'] == 1 and p['antiAliasing'] == 0 and p['maxFrameRate'] == 30,
			"taken: %s" % ((p['graphicsLevel'], p['renderScale'], p['antiAliasing'], p['maxFrameRate']),))
		check(host.scale == 50 and host.ini[5] == 30, "to the host: map %s, cap %s" % (host.scale, host.ini[5]))
		check(p['graphic'][GRAPHIC['GRAPHICOPTION_SINGLE_UNIT_GRAPHICS']], "Medium's preset: single unit graphics")
		check({'graphicsLevel=1', 'renderScale=1', 'maxFrameRate=30'} <= po.profileLines(folder), "saved")
		# (our own rule: no graphics card of its own, High Detail Terrain off; on the host too)
		check(not options._UserProfile().getGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN']), "integrated: High Detail Terrain off")
		check('graphic.10=0' in po.profileLines(folder), "saved off")
		check(not said, "nothing said before a game")
		options.gameStarted()
		check(len(said) == 1 and u'Medium graphics, the map at 1/2, at most 30 frames a second, High Detail Terrain off' in said[0], "the first game says so: %s" % said)
		options.gameStarted()
		check(len(said) == 1, "once")
		ctrl = po.optionsScreen(options)
		text = ctrl._byName[options.RECOMMEND_LABEL].text
		check(u'Intel(R) UHD Graphics 620 (integrated graphics), 4 threads, a screen 2560 pixels wide' in text, "the tab's line: %s" % text)
		text = ctrl._byName['Oc4RecommendedLabel'].text
		check(text.startswith(u'Recommended: Medium graphics, the map at 1/2'), "the recommendation's line: %s" % text)

		# The player changes them; a later start keeps theirs, whatever the card.
		options._UserProfile().setGraphicsLevel(0)
		options._UserProfile().setGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN'], True) # (turned back on)
		options._call(ctrl._byName[options.RENDER_SCALE_DROPDOWN], (0, 'renderScale'))
		host, options, said = start(folder)
		check(not options._computer['firstStart'], "profile.ini there: not the first start")
		options.computerSeen('llvmpipe (LLVM 15.0.4, 256 bits)', '', '', False, 2, 1280)
		p = options._profile
		check(p['graphicsLevel'] == 0 and p['renderScale'] == 0, "the player's kept: %s" % ((p['graphicsLevel'], p['renderScale']),))
		check(options._UserProfile().getGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN']), "High Detail Terrain on again, as the player set it")
		options.gameStarted()
		check(not said, "nothing said")
		# Use These on the tab: the recommendation for this card.
		ctrl = po.optionsScreen(options)
		options._call(ctrl._byName['Oc4UseRecommended'], ('Oc4UseRecommended',))
		check(p['graphicsLevel'] == 2 and p['renderScale'] == 2 and p['maxFrameRate'] == 30 and host.scale == 25,
			"Use These: %s" % ((p['graphicsLevel'], p['renderScale'], p['maxFrameRate'], host.scale),))
		check(p['graphic'][GRAPHIC['GRAPHICOPTION_LOWRES_TEXTURES']] and host.half[0] == 11, "Low's preset: low resolution textures, %s" % (host.half,))
		check(ctrl._byName[options.RENDER_SCALE_DROPDOWN].value == 2, "the tab shows it")
		check(not options._UserProfile().getGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN']), "no card: Use These turns High Detail Terrain off")
		# A card of its own: High Detail Terrain stays as it is
		options._UserProfile().setGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN'], True)
		options.computerSeen('NVIDIA GeForce RTX 3060', '', '', False, 8, 1920)
		options._call(ctrl._byName['Oc4UseRecommended'], ('Oc4UseRecommended',))
		check(options._computer['kind'] == 'dedicated' and options._UserProfile().getGraphicOption(GRAPHIC['GRAPHICOPTION_HIRES_TERRAIN']), "dedicated: High Detail Terrain on")
		check(u'High Detail Terrain' not in options._recommendedText(), "and not in its recommendation")
	finally:
		shutil.rmtree(folder, ignore_errors=True)
	if po.failures:
		print("computer_check_test: %d failed" % len(po.failures))
		return 1
	print("computer_check_test: all passed")
	return 0


if __name__ == '__main__':
	sys.exit(main())
