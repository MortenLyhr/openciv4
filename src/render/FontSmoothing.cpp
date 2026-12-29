#include "render/Font.h"

#include <algorithm>

// (shared by the DirectWrite and the FreeType fonts)
namespace oc4::render
{
	Fonts::Bitmap Fonts::smoothed(const Samples& s, bool bold)
	{
		// How much of a pixel the original's text covers, 0 to 255, by how many of its 4 x 4 samples lie
		// in the letter: read off the original on Windows 11 (white text on the advisors' plain ground, sizes
		// 14, 16 and 22: the same for each).
		static constexpr uint8_t kCoverage[17] = { 0, 0, 75, 92, 108, 120, 130, 139, 151, 161, 172, 181, 191, 202, 213, 227, 255 };
		Bitmap b;
		if (s.width <= 0 || s.height <= 0)
			return b;
		b.left = s.left, b.top = s.top, b.width = s.width + (bold ? 1 : 0), b.height = s.height;
		b.final = true;
		b.alpha.resize(size_t(b.width) * size_t(b.height));
		for (int y = 0; y < b.height; ++y)
			for (int x = 0; x < b.width; ++x)
			{
				// (a simulated bold is the letter again a pixel to the right, the samples of both added
				// up, as Windows' GDI makes it)
				int n = 0;
				for (int k = 0; k <= (bold ? 1 : 0); ++k)
					if (x - k >= 0 && x - k < s.width)
						n += s.counts[size_t(y) * size_t(s.width) + size_t(x - k)];
				b.alpha[size_t(y) * size_t(b.width) + size_t(x)] = kCoverage[std::min(n, 16)];
			}
		return b;
	}
}
