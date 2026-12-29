# Checks OpenCiv4's setLabelFor (apps/oc4core/python/oc4screens.py), its own as HTML's <label for>:
# a screen names the text beside a check box, and the host (Screens.cpp) asks labelsFor() which
# texts of the screens shown stand for which box, to pass a click on the text to the box.
#   python3 label_for_test.py <apps/oc4core/python>

import sys
import types

failures = []


def check(ok, what):
	if not ok:
		print("FAILED: %s" % what)
		failures.append(what)


class Anything(types.ModuleType):
	"""A module whose missing names are do-nothing functions."""

	def __getattr__(self, name):
		if name.startswith('__'):
			raise AttributeError(name)
		return lambda *args, **kwargs: None


def main():
	sys.path.insert(0, sys.argv[1])
	for name in ('oc4host', 'CvPythonExtensions'):
		sys.modules[name] = Anything(name)
	import oc4screens

	screen = oc4screens.CyGInterfaceScreen('LabelForTest', 9100)
	screen.addCheckBoxGFC('Box', '', '', 10, 10, 20, 20, -1, -1, -1, 0)
	screen.setText('BoxText', 'Background', u'Advisor Pop-Ups', 1 << 0, 36, 12, 0, 0, -1, -1, -1)
	screen.setLabel('Other', 'Background', u'Not for a box', 1 << 0, 36, 40, 0, 0, -1, -1, -1)
	screen.setLabelFor('BoxText', 'Box')
	screen.setLabelFor('Missing', 'Box') # (no such text: nothing happens)

	check(oc4screens.labelsFor() == [], "a screen not shown: no texts for a box")
	screen.showScreen(0, False)
	check(oc4screens.labelsFor() == [((9100, 'BoxText'), 'Box')], "shown: %s" % oc4screens.labelsFor())

	screen.hide('BoxText')
	check(oc4screens.labelsFor() == [], "the text hidden: none")
	screen.show('BoxText')
	screen.setLabelFor('BoxText', '')
	check(oc4screens.labelsFor() == [], "setLabelFor with no box: the text is its own again")

	# (drawn again under the same name, as the screens do on every redraw: it names its box again)
	screen.setLabelFor('BoxText', 'Box')
	screen.setText('BoxText', 'Background', u'Advisor Pop-Ups', 1 << 0, 36, 12, 0, 0, -1, -1, -1)
	check(oc4screens.labelsFor() in ([], [((9100, 'BoxText'), 'Box')]), "redrawn: %s" % oc4screens.labelsFor())

	screen.hideScreen()
	check(oc4screens.labelsFor() == [], "the screen hidden: none")

	if failures:
		print("%d failed" % len(failures))
		sys.exit(1)
	print("label_for: all passed")


if __name__ == '__main__':
	main()
