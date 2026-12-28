# changed.py <run>/watch.png: what looking changed in the game (OC4_CHECK_LOOK's .before and .after): each place, with the bytes around it
import sys
a, b = (open(sys.argv[1] + e, 'rb').read() for e in ('.before', '.after'))
print(len(a), len(b))
if len(a) == len(b):
	at = [i for i in range(len(a)) if a[i] != b[i]]
	for i in at[:12]: print(i, a[i], '->', b[i], a[i - 24:i + 12].hex(' '))
else:
	i = next(i for i in range(len(a)) if a[i] != b[i]); j = next(j for j in range(1, len(a)) if a[-j] != b[-j])
	print('from', i, '\n-', a[i - 60:len(a) - j + 30][:600], '\n+', b[i - 60:len(b) - j + 30][:600])
