// Cover pictures: decoded with stb_image, scaled down to fit a box, or drawn when a book has none.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Reader
{
	struct Image
	{
		int                  w = 0, h = 0;
		std::vector<uint8_t> rgba;  // w * h * 4, rows top to bottom

		bool Empty() const { return w <= 0 || h <= 0; }
	};

	// decodes JPEG / PNG / GIF / BMP bytes and scales them down (area average, aspect kept) to fit a_maxW x a_maxH;
	// false if the bytes are no picture stb_image knows
	bool DecodeFit(const std::string& a_bytes, int a_maxW, int a_maxH, Image& a_out);

	// a plain cover for books without a picture: a colour from the title, a darker spine and (a_bands) two light bands
	Image DrawCover(const std::string& a_title, int a_w, int a_h, bool a_bands = true);
}
