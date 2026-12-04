#include "core/canvas.h"

#include "core/util.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>

#define STB_TRUETYPE_IMPLEMENTATION
#if __has_include(<stb_truetype.h>)
#	include <stb_truetype.h>
#else
#	include <stb/stb_truetype.h>
#endif

namespace Reader
{
	namespace
	{
		struct Face
		{
			std::string    data;
			stbtt_fontinfo info{};
			bool           ok = false;
		};

		std::mutex               g_fontLock;
		bool                     g_fontsTried = false;
		std::vector<std::string> g_extra;
		Face                     g_latin, g_fallback, g_cjk, g_icons;

		void LoadFace(Face& a_face, const std::vector<std::string>& a_paths)
		{
			for (const auto& p : a_paths) {
				auto bytes = ReadFile(PathFromUtf8(p), 64u << 20);
				if (!bytes) continue;
				a_face.data = std::move(*bytes);
				const auto* d = reinterpret_cast<const unsigned char*>(a_face.data.data());
				const int   off = stbtt_GetFontOffsetForIndex(d, 0);
				if (off >= 0 && stbtt_InitFont(&a_face.info, d, off)) {
					a_face.ok = true;
					return;
				}
			}
		}

		// called with g_fontLock held
		void LoadFonts()
		{
			if (g_fontsTried) return;
			g_fontsTried = true;
			// the phone's fonts: Bahnschrift for Latin text, Segoe for the rest, the icon fonts of Windows 11 / 10
			std::vector<std::string> latin = g_extra;
			for (const char* p : { "C:\\Windows\\Fonts\\bahnschrift.ttf", "C:\\Windows\\Fonts\\segoeui.ttf" }) latin.push_back(p);
			LoadFace(g_latin, latin);
			std::vector<std::string> fallback = g_extra;
			for (const char* p : { "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf" }) fallback.push_back(p);
			LoadFace(g_fallback, fallback);
			LoadFace(g_cjk, { "C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\simhei.ttf" });
			LoadFace(g_icons, { "C:\\Windows\\Fonts\\SegoeIcons.ttf", "C:\\Windows\\Fonts\\segmdl2.ttf" });
		}

		// the face that has a code point, and its glyph index
		const Face* FaceFor(uint32_t cp, int& glyph)
		{
			static const Face* const kIcons[] = { &g_icons };
			static const Face* const kText[] = { &g_latin, &g_fallback, &g_cjk };
			const bool               pua = cp >= 0xE000 && cp <= 0xF8FF;
			const auto               begin = pua ? std::begin(kIcons) : std::begin(kText);
			const auto               end = pua ? std::end(kIcons) : std::end(kText);
			for (auto it = begin; it != end; ++it) {
				const Face* f = *it;
				if (f->ok && (glyph = stbtt_FindGlyphIndex(&f->info, int(cp))) != 0) return f;
			}
			return nullptr;
		}

		uint32_t NextCp(const std::string& s, std::size_t& i)
		{
			const auto c = static_cast<unsigned char>(s[i]);
			int        len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
			if (i + std::size_t(len) > s.size()) len = 1;
			uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
			for (int k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + std::size_t(k)]) & 0x3F);
			i += std::size_t(len);
			return cp;
		}

		float Ascent(float px)
		{
			if (!g_latin.ok) return px * 0.8f;
			int a = 0, d = 0, g = 0;
			stbtt_GetFontVMetrics(&g_latin.info, &a, &d, &g);
			return float(a) * stbtt_ScaleForPixelHeight(&g_latin.info, px);
		}

		Rgb Mix(Rgb a, Rgb b, float t)
		{
			return { uint8_t(a.r + (b.r - a.r) * t), uint8_t(a.g + (b.g - a.g) * t), uint8_t(a.b + (b.b - a.b) * t) };
		}
	}

	void SetFontSearch(const std::vector<std::string>& a_paths)
	{
		std::lock_guard lk(g_fontLock);
		g_extra = a_paths;
	}

	bool FontsLoaded()
	{
		std::lock_guard lk(g_fontLock);
		LoadFonts();
		return g_latin.ok || g_fallback.ok;
	}

	Canvas::Canvas(int a_w, int a_h, bool a_clear)
	{
		m_img.w = std::max(1, a_w);
		m_img.h = std::max(1, a_h);
		m_img.rgba.assign(std::size_t(m_img.w) * std::size_t(m_img.h) * 4, a_clear ? 0 : 255);
	}

	void Canvas::Blend(int x, int y, Rgb c, float a)
	{
		if (x < 0 || y < 0 || x >= m_img.w || y >= m_img.h || y < m_clipY0 || y >= m_clipY1 || a <= 0.0f) return;
		auto* p = &m_img.rgba[(std::size_t(y) * std::size_t(m_img.w) + std::size_t(x)) * 4];
		if (a >= 1.0f || p[3] == 0) {
			p[0] = c.r, p[1] = c.g, p[2] = c.b;
			p[3] = uint8_t(std::lround(std::min(1.0f, a) * 255.0f));
			return;
		}
		// "over": the colour on top of what is there, which may itself be see-through
		const float da = float(p[3]) / 255.0f, oa = a + da * (1.0f - a);
		const float k = da * (1.0f - a);
		p[0] = uint8_t(std::lround((float(c.r) * a + float(p[0]) * k) / oa));
		p[1] = uint8_t(std::lround((float(c.g) * a + float(p[1]) * k) / oa));
		p[2] = uint8_t(std::lround((float(c.b) * a + float(p[2]) * k) / oa));
		p[3] = uint8_t(std::lround(oa * 255.0f));
	}

	void Canvas::FadeOut(int a_y0, int a_y1)
	{
		const int y0 = std::max(0, a_y0), y1 = std::min(m_img.h, a_y1);
		for (int y = y0; y < y1; ++y) {
			const float keep = 1.0f - float(y - a_y0 + 1) / float(a_y1 - a_y0 + 1);
			for (int x = 0; x < m_img.w; ++x) {
				auto* p = &m_img.rgba[(std::size_t(y) * std::size_t(m_img.w) + std::size_t(x)) * 4];
				p[3] = uint8_t(float(p[3]) * keep);
			}
		}
	}

	void Canvas::Clip(int a_y0, int a_y1)
	{
		m_clipY0 = std::max(0, a_y0);
		m_clipY1 = std::min(m_img.h, a_y1);
	}

	void Canvas::NoClip()
	{
		m_clipY0 = 0;
		m_clipY1 = m_img.h;
	}

	void Canvas::VGradient(int x, int y, int w, int h, Rgb a, Rgb b)
	{
		for (int j = 0; j < h; ++j) {
			const Rgb c = Mix(a, b, h > 1 ? float(j) / float(h - 1) : 0.0f);
			for (int i = 0; i < w; ++i) Blend(x + i, y + j, c, 1.0f);
		}
	}

	void Canvas::Fill(int x, int y, int w, int h, Rgb c, float a)
	{
		for (int j = std::max(y, m_clipY0); j < std::min(y + h, m_clipY1); ++j)
			for (int i = std::max(0, x); i < std::min(x + w, m_img.w); ++i) Blend(i, j, c, a);
	}

	void Canvas::Frame(int x, int y, int w, int h, int t, Rgb c)
	{
		Fill(x, y, w, t, c);
		Fill(x, y + h - t, w, t, c);
		Fill(x, y + t, t, h - 2 * t, c);
		Fill(x + w - t, y + t, t, h - 2 * t, c);
	}

	void Canvas::Cover(const Image& im, int x, int y, int w, int h)
	{
		if (im.Empty() || w <= 0 || h <= 0) return;
		// scale to cover the box, centred
		const float s = std::max(float(w) / float(im.w), float(h) / float(im.h));
		const float ox = (float(im.w) * s - float(w)) / 2.0f, oy = (float(im.h) * s - float(h)) / 2.0f;
		for (int j = std::max(0, m_clipY0 - y); j < h && y + j < m_clipY1; ++j) {
			const float sy = std::clamp((float(j) + oy + 0.5f) / s - 0.5f, 0.0f, float(im.h - 1));
			const int   y0 = int(sy), y1 = std::min(im.h - 1, y0 + 1);
			const float fy = sy - float(y0);
			for (int i = 0; i < w; ++i) {
				const float sx = std::clamp((float(i) + ox + 0.5f) / s - 0.5f, 0.0f, float(im.w - 1));
				const int   x0 = int(sx), x1 = std::min(im.w - 1, x0 + 1);
				const float fx = sx - float(x0);
				auto px = [&](int xx, int yy, int c) { return float(im.rgba[(std::size_t(yy) * std::size_t(im.w) + std::size_t(xx)) * 4 + std::size_t(c)]); };
				uint8_t     out[3];
				for (int c = 0; c < 3; ++c) {
					const float top = px(x0, y0, c) * (1 - fx) + px(x1, y0, c) * fx;
					const float bot = px(x0, y1, c) * (1 - fx) + px(x1, y1, c) * fx;
					out[c] = uint8_t(std::clamp(top * (1 - fy) + bot * fy, 0.0f, 255.0f));
				}
				Blend(x + i, y + j, { out[0], out[1], out[2] }, 1.0f);
			}
		}
	}

	int Canvas::TextWidth(const std::string& s, float px) const
	{
		std::lock_guard lk(g_fontLock);
		LoadFonts();
		float w = 0;
		for (std::size_t i = 0; i < s.size();) {
			const uint32_t cp = NextCp(s, i);
			int            g = 0;
			const Face*    f = FaceFor(cp, g);
			if (!f) continue;
			int adv = 0, lsb = 0;
			stbtt_GetGlyphHMetrics(&f->info, g, &adv, &lsb);
			w += float(adv) * stbtt_ScaleForPixelHeight(&f->info, px);
		}
		return int(std::ceil(w));
	}

	int Canvas::Text(int x, int y, const std::string& s, float px, Rgb c, float alpha)
	{
		std::lock_guard lk(g_fontLock);
		LoadFonts();
		const float baseline = float(y) + Ascent(px);
		float       pen = float(x);
		for (std::size_t i = 0; i < s.size();) {
			const uint32_t cp = NextCp(s, i);
			int            g = 0;
			const Face*    f = FaceFor(cp, g);
			if (!f) continue;
			const float scale = stbtt_ScaleForPixelHeight(&f->info, px);
			int         adv = 0, lsb = 0;
			stbtt_GetGlyphHMetrics(&f->info, g, &adv, &lsb);
			int            bw = 0, bh = 0, bx = 0, by = 0;
			const float    shift = pen - std::floor(pen);
			unsigned char* bmp = stbtt_GetGlyphBitmapSubpixel(&f->info, scale, scale, shift, 0.0f, g, &bw, &bh, &bx, &by);
			if (bmp) {
				const int gx = int(std::floor(pen)) + bx, gy = int(std::lround(baseline)) + by;
				for (int j = 0; j < bh; ++j)
					for (int k = 0; k < bw; ++k)
						if (const unsigned char v = bmp[j * bw + k]) Blend(gx + k, gy + j, c, alpha * float(v) / 255.0f);
				stbtt_FreeBitmap(bmp, nullptr);
			}
			pen += float(adv) * scale;
		}
		return int(pen) - x;
	}

	void Canvas::TextCentered(int cx, int y, const std::string& s, float px, Rgb c) { Text(cx - TextWidth(s, px) / 2, y, s, px, c); }

	std::string Canvas::Fit(const std::string& s, float px, int maxW) const
	{
		if (TextWidth(s, px) <= maxW) return s;
		std::string cut = s;
		while (!cut.empty()) {
			// drop the last code point
			std::size_t e = cut.size() - 1;
			while (e > 0 && (static_cast<unsigned char>(cut[e]) & 0xC0) == 0x80) --e;
			cut.erase(e);
			const auto t = Trim(cut) + "\xE2\x80\xA6";
			if (TextWidth(t, px) <= maxW) return t;
		}
		return "\xE2\x80\xA6";
	}

	std::vector<std::string> Canvas::Wrap(const std::string& s, float px, int maxW, int maxLines) const
	{
		std::vector<std::string> lines;
		std::string              line;
		const auto               words = Split(Collapse(s), ' ');
		for (std::size_t i = 0; i < words.size(); ++i) {
			const auto& w = words[i];
			const auto  next = line.empty() ? w : line + " " + w;
			if (line.empty() || TextWidth(next, px) <= maxW) {
				line = next;
				continue;
			}
			lines.push_back(line);
			line = w;
			if (int(lines.size()) == maxLines - 1) {
				// the rest goes into the last line, cut to fit
				for (std::size_t k = i + 1; k < words.size(); ++k) line += " " + words[k];
				break;
			}
		}
		if (!line.empty()) lines.push_back(line);
		if (int(lines.size()) > maxLines) lines.resize(std::size_t(maxLines));
		for (auto& l : lines) l = Fit(l, px, maxW);
		return lines;
	}

	bool Canvas::Icon(uint32_t cp, int cx, int cy, float px, Rgb c)
	{
		{
			std::lock_guard lk(g_fontLock);
			LoadFonts();
			if (!g_icons.ok || !stbtt_FindGlyphIndex(&g_icons.info, int(cp))) return false;
		}
		std::string s;
		AppendUtf8(s, cp);
		Text(cx - TextWidth(s, px) / 2, cy - int(px / 2), s, px, c);
		return true;
	}

	// ---- tiles ----

	TileLayout LayoutTiles(int W, int H)
	{
		TileLayout L;
		// portrait 3 columns, a squarish screen 4, landscape 5
		const bool wide = W > H;
		L.cols = H >= W * 5 / 4 ? 3 : H >= W * 3 / 4 ? 4 : 5;
		L.pad = int(float(std::min(W, H)) * 0.05f);
		L.gap = int(float(std::min(W, H)) * 0.035f);
		L.cellW = (W - 2 * L.pad - (L.cols - 1) * L.gap) / L.cols;
		L.coverH = L.cellW * 3 / 2;
		const int bar = std::max(6, H / 110);
		L.rowH = L.coverH + bar * 2 + L.gap;
		L.gridTop = int(float(H) * (wide ? 0.14f : 0.095f));
		// The phone's own key help: a bar 8 % of its screen high, 1.5 % above the bottom edge (Prompts in ui.cpp of
		// StarPhone Pro Max). Its screen is ours plus the status bar (about 7.7 % of it): the same spot as on every
		// other page, clear of the curved bottom of the in-game display.
		const float full = float(H) / 0.9235f;
		L.promptH = int(full * 0.08f);
		L.promptTop = H - L.promptH - int(full * 0.015f);
		L.footerTop = L.promptTop - int(float(H) * (wide ? 0.17f : 0.105f));
		L.gridBottom = L.footerTop - L.gap / 2;
		return L;
	}

	int ScrollRow(const TileLayout& L, int a_count, int a_sel, int a_top)
	{
		const int rows = (a_count + L.cols - 1) / L.cols;
		const int vis = L.VisibleRows();
		const int row = a_sel / L.cols;
		int       top = std::clamp(a_top, 0, std::max(0, rows - vis));
		if (row < top) top = row;
		if (row >= top + vis) top = row - vis + 1;
		return std::max(0, top);
	}

	void DrawPrompts(Canvas& c, const std::vector<std::pair<std::string, std::string>>& a_prompts, const TileLayout& L)
	{
		const int W = c.W(), H = c.H();
		// key help in the phone's style: framed key caps and labels, right-aligned, a rule above
		const float full = float(H) / 0.9235f;
		float       pf = std::max(12.0f, full * 0.034f);
		auto        width = [&](float f) {
            int w = 0;
            for (const auto& [key, label] : a_prompts)
                w += c.TextWidth(label, f) + c.TextWidth(key, f * 0.85f) + int(f * 0.8f) + int(f * 0.4f) + int(f * 1.1f);
            return w;
		};
		while (pf > 8.0f && width(pf) > W - 2 * L.pad) pf *= 0.94f;
		c.Fill(L.pad, L.promptTop, W - 2 * L.pad, 1, kLine);
		const int boxH = int(pf * 1.45f), by = L.promptTop + (L.promptH - boxH) / 2;
		int       x = W - L.pad;
		for (auto it = a_prompts.rbegin(); it != a_prompts.rend(); ++it) {
			x -= c.TextWidth(it->second, pf);
			c.Text(x, by + int(pf * 0.2f), it->second, pf, kInk);
			const int kw = c.TextWidth(it->first, pf * 0.85f) + int(pf * 0.8f);
			x -= kw + int(pf * 0.4f);
			c.Frame(x, by, kw, boxH, 2, kInk);
			c.Text(x + int(pf * 0.4f), by + int(pf * 0.28f), it->first, pf * 0.85f, kInk);
			x -= int(pf * 1.1f);
		}
	}

	void Canvas::FillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Rgb a_c)
	{
		// coverage from 4 x 4 samples a pixel: smooth edges
		auto edge = [](float ax, float ay, float bx, float by, float px, float py) { return (bx - ax) * (py - ay) - (by - ay) * (px - ax); };
		const float area = edge(x0, y0, x1, y1, x2, y2);
		if (std::fabs(area) < 0.5f) return;
		const int left = int(std::floor(std::min({ x0, x1, x2 }))), right = int(std::ceil(std::max({ x0, x1, x2 })));
		const int top = int(std::floor(std::min({ y0, y1, y2 }))), bottom = int(std::ceil(std::max({ y0, y1, y2 })));
		for (int y = top; y <= bottom; ++y)
			for (int x = left; x <= right; ++x) {
				int in = 0;
				for (int sy = 0; sy < 4; ++sy)
					for (int sx = 0; sx < 4; ++sx) {
						const float px = float(x) + (float(sx) + 0.5f) / 4.0f, py = float(y) + (float(sy) + 0.5f) / 4.0f;
						const float w0 = edge(x1, y1, x2, y2, px, py), w1 = edge(x2, y2, x0, y0, px, py), w2 = edge(x0, y0, x1, y1, px, py);
						if (area > 0 ? (w0 >= 0 && w1 >= 0 && w2 >= 0) : (w0 <= 0 && w1 <= 0 && w2 <= 0)) ++in;
					}
				if (in) Blend(x, y, a_c, float(in) / 16.0f);
			}
	}

	void Canvas::FillCircle(int a_cx, int a_cy, float a_r, Rgb a_c, float a_alpha)
	{
		const int r = int(a_r) + 2;
		for (int y = a_cy - r; y <= a_cy + r; ++y)
			for (int x = a_cx - r; x <= a_cx + r; ++x) {
				const float d = std::sqrt(float((x - a_cx) * (x - a_cx) + (y - a_cy) * (y - a_cy)));
				const float cover = std::clamp(a_r - d + 0.5f, 0.0f, 1.0f);
				if (cover > 0.0f) Blend(x, y, a_c, cover * a_alpha);
			}
	}

	Image DrawTiles(const TileView& v, int W, int H)
	{
		// see-through: the phone's own background shows behind the picture
		Canvas           c(W, H, true);
		const TileLayout L = LayoutTiles(W, H);

		// header: name, count, the four-colour stripe
		const float hf = float(std::min(W, H)) * 0.075f;
		const int   hy = int(float(H) * 0.018f);
		c.Text(L.pad, hy, v.header, hf, kInk);
		const float cf = hf * 0.45f;
		c.Text(W - L.pad - c.TextWidth(v.count, cf), hy + int(hf * 0.45f), v.count, cf, kDim);
		const int sy = hy + int(hf * 1.22f), sw = std::max(8, W / 22);
		for (int i = 0; i < 4; ++i) c.Fill(L.pad + i * sw, sy, sw, std::max(3, H / 260), kStripe[i]);

		// the grid (rows that do not fit are cut at the footer: the next row peeks in)
		c.Clip(L.gridTop - L.gap, L.gridBottom);
		const int bar = std::max(6, H / 110);
		for (int i = 0; i < int(v.tiles.size()); ++i) {
			const int row = i / L.cols - v.topRow, col = i % L.cols;
			const int x = L.pad + col * (L.cellW + L.gap), y = L.gridTop + row * L.rowH;
			if (y + L.coverH < L.gridTop - L.gap || y > L.gridBottom) continue;
			const Tile& t = v.tiles[std::size_t(i)];
			if (t.icon) {
				c.Fill(x, y, L.cellW, L.coverH, kPanel);
				c.Frame(x, y, L.cellW, L.coverH, std::max(1, W / 380), kLine);
				const float ip = float(L.cellW) * 0.3f;
				if (!c.Icon(t.icon, x + L.cellW / 2, y + int(float(L.coverH) * 0.36f), ip, kInk))
					c.TextCentered(x + L.cellW / 2, y + int(float(L.coverH) * 0.36f) - int(ip / 2), t.title.substr(0, 1), ip, kInk);
				const float lf = float(L.cellW) * 0.105f;
				auto        lines = c.Wrap(t.title, lf, L.cellW - L.cellW / 6, 2);
				for (std::size_t k = 0; k < lines.size(); ++k)
					c.TextCentered(x + L.cellW / 2, y + int(float(L.coverH) * 0.6f) + int(float(k) * lf * 1.25f), lines[k], lf, kDim);
			} else if (t.cover) {
				c.Cover(*t.cover, x, y, L.cellW, L.coverH);
			} else {
				// no picture: a coloured cover with the title written on it
				const Image plain = DrawCover(t.title, L.cellW, L.coverH, false);
				c.Cover(plain, x, y, L.cellW, L.coverH);
				const int   inner = L.cellW / 7;
				const float tf = float(L.cellW) * 0.115f;
				auto        lines = c.Wrap(t.title, tf, L.cellW - inner - L.cellW / 12, 5);
				int         ty = y + L.coverH / 7;
				for (const auto& l : lines) {
					c.Text(x + inner, ty, l, tf, kInk);
					ty += int(tf * 1.2f);
				}
				if (!t.author.empty()) c.Text(x + inner, y + L.coverH - int(tf * 2.0f), c.Fit(t.author, tf * 0.8f, L.cellW - inner - 6), tf * 0.8f, kInk, 0.8f);
			}
			// progress under the cover
			if (!t.icon && t.started) {
				const int by = y + L.coverH + bar / 2;
				c.Fill(x, by, L.cellW, bar / 2 + 1, kLine);
				c.Fill(x, by, int(float(L.cellW) * float(std::clamp(t.fraction, 0.0, 1.0))), bar / 2 + 1, t.fraction >= 0.995 ? kStripe[2] : kInk);
			}
			if (i == v.sel) {
				const int t2 = std::max(3, W / 150), o = t2 + std::max(2, W / 250);
				c.Frame(x - o, y - o, L.cellW + 2 * o, L.coverH + 2 * o, t2, kInk);
			}
		}
		c.NoClip();

		// scroll marks: more rows above / below
		const int rows = (int(v.tiles.size()) + L.cols - 1) / L.cols;
		const int mark = std::max(6, W / 70);
		if (v.topRow > 0) c.Fill(W - L.pad / 2 - mark / 2, L.gridTop, mark, mark, kDim);
		if (v.topRow + L.VisibleRows() < rows) c.Fill(W - L.pad / 2 - mark / 2, L.gridBottom - mark, mark, mark, kDim);

		// footer: the selected tile in words
		c.Fill(0, L.footerTop, W, L.promptTop - L.footerTop, kPanel, 0.85f);
		c.Fill(0, L.footerTop, W, std::max(1, H / 500), kLine);
		const float tf = float(std::min(W, H)) * 0.05f, sf = tf * 0.72f;
		int         y = L.footerTop + int(tf * 0.45f);
		if (v.sel >= 0 && v.sel < int(v.tiles.size())) {
			const Tile& t = v.tiles[std::size_t(v.sel)];
			c.Text(L.pad, y, c.Fit(t.title, tf, W - 2 * L.pad), tf, kInk);
			y += int(tf * 1.3f);
			std::string sub = t.author;
			if (!t.status.empty()) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + t.status;
			c.Text(L.pad, y, c.Fit(sub, sf, W - 2 * L.pad), sf, kDim);
		}
		DrawPrompts(c, v.prompts, L);
		return c.Take();
	}
}
