#include "core/image.h"

#include "core/util.h"

#include <algorithm>
#include <cmath>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#if __has_include(<stb_image.h>)
#	include <stb_image.h>
#else
#	include <stb/stb_image.h>
#endif

namespace Reader
{
	bool DecodeFit(const std::string& a_bytes, int a_maxW, int a_maxH, Image& a_out)
	{
		if (a_bytes.empty() || a_bytes.size() > 0x7FFFFFFF || a_maxW <= 0 || a_maxH <= 0) return false;
		int  w = 0, h = 0, n = 0;
		auto px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(a_bytes.data()), int(a_bytes.size()), &w, &h, &n, 4);
		if (!px) return false;
		const double scale = std::min({ 1.0, double(a_maxW) / w, double(a_maxH) / h });
		const int    ow = std::max(1, int(std::lround(w * scale))), oh = std::max(1, int(std::lround(h * scale)));
		a_out.w = ow;
		a_out.h = oh;
		a_out.rgba.assign(std::size_t(ow) * std::size_t(oh) * 4, 0);
		// each output pixel averages the source pixels it covers (cheap and sharp enough for downscaling)
		for (int y = 0; y < oh; ++y) {
			const int y0 = int(int64_t(y) * h / oh), y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / oh));
			for (int x = 0; x < ow; ++x) {
				const int x0 = int(int64_t(x) * w / ow), x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / ow));
				uint32_t  sum[4] = {};
				for (int sy = y0; sy < y1; ++sy) {
					const stbi_uc* row = px + (std::size_t(sy) * std::size_t(w) + std::size_t(x0)) * 4;
					for (int sx = x0; sx < x1; ++sx, row += 4)
						for (int c = 0; c < 4; ++c) sum[c] += row[c];
				}
				const uint32_t cnt = uint32_t((y1 - y0) * (x1 - x0));
				auto*          o = &a_out.rgba[(std::size_t(y) * std::size_t(ow) + std::size_t(x)) * 4];
				for (int c = 0; c < 4; ++c) o[c] = uint8_t(sum[c] / cnt);
			}
		}
		stbi_image_free(px);
		return true;
	}

	Image DrawCover(const std::string& a_title, int a_w, int a_h, bool a_bands)
	{
		Image img;
		img.w = std::max(1, a_w);
		img.h = std::max(1, a_h);
		img.rgba.resize(std::size_t(img.w) * std::size_t(img.h) * 4);
		// a muted colour from the title: hue from the hash, fixed saturation and lightness
		const auto  hash = HashHex(a_title);
		const float hue = float(std::stoul(hash.substr(0, 4), nullptr, 16) % 360);
		auto        hsl = [](float hh, float s, float l, float rgb[3]) {
            const float c = (1 - std::fabs(2 * l - 1)) * s, x = c * (1 - std::fabs(std::fmod(hh / 60.0f, 2.0f) - 1)), m = l - c / 2;
            float       r = 0, g = 0, b = 0;
            if (hh < 60) r = c, g = x;
            else if (hh < 120) r = x, g = c;
            else if (hh < 180) g = c, b = x;
            else if (hh < 240) g = x, b = c;
            else if (hh < 300) r = x, b = c;
            else r = c, b = x;
            rgb[0] = (r + m) * 255, rgb[1] = (g + m) * 255, rgb[2] = (b + m) * 255;
		};
		float base[3], dark[3], light[3];
		hsl(hue, 0.35f, 0.38f, base);
		hsl(hue, 0.35f, 0.22f, dark);
		hsl(hue, 0.30f, 0.78f, light);
		const int spine = std::max(2, img.w / 10);
		const int band1 = img.h * 30 / 100, band2 = img.h * 38 / 100, bandH = std::max(1, img.h / 60);
		for (int y = 0; y < img.h; ++y) {
			const float shade = 1.08f - 0.16f * float(y) / float(img.h);  // a little lighter at the top
			for (int x = 0; x < img.w; ++x) {
				const float* c = base;
				if (x < spine) c = dark;
				else if (a_bands && x > spine + img.w / 8 && x < img.w - img.w / 8 && ((y >= band1 && y < band1 + bandH) || (y >= band2 && y < band2 + bandH))) c = light;
				auto* o = &img.rgba[(std::size_t(y) * std::size_t(img.w) + std::size_t(x)) * 4];
				const float k = c == light ? 1.0f : shade;
				for (int i = 0; i < 3; ++i) o[i] = uint8_t(std::clamp(c[i] * k, 0.0f, 255.0f));
				o[3] = 255;
			}
		}
		return img;
	}
}
