// Drawing for the tile view of the library: an RGBA canvas, text through stb_truetype (the phone's own Windows fonts),
// and the tile grid itself. The phone shows the result as a canvas page (StarPhoneAPI.h, Page { "canvas": ... }).
#pragma once

#include "core/image.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <string>
#include <vector>

namespace Reader
{
	struct Rgb
	{
		uint8_t r = 0, g = 0, b = 0;
	};

	// the phone's palette (os/gfx.h of StarPhone Pro Max): near-black panels, off-white text, white selection
	inline constexpr Rgb kBgTop{ 11, 14, 19 };
	inline constexpr Rgb kBgBottom{ 20, 25, 32 };
	inline constexpr Rgb kPanel{ 30, 36, 45 };
	inline constexpr Rgb kLine{ 78, 88, 100 };
	inline constexpr Rgb kInk{ 236, 236, 230 };
	inline constexpr Rgb kDim{ 150, 158, 168 };
	inline constexpr Rgb kStripe[4] = { { 214, 66, 44 }, { 234, 139, 44 }, { 243, 198, 62 }, { 48, 128, 194 } };

	// fonts are loaded once (thread-safe); text is skipped when none is found
	// a_extraDirs: more folders to look in before the Windows fonts folder (the tests pass Linux fonts)
	void SetFontSearch(const std::vector<std::string>& a_paths);
	bool FontsLoaded();

	class Canvas
	{
	public:
		// a_clear: start see-through (alpha 0) instead of opaque white
		Canvas(int a_w, int a_h, bool a_clear = false);

		int          W() const { return m_img.w; }
		int          H() const { return m_img.h; }
		const Image& Pixels() const { return m_img; }
		Image&&      Take() { return std::move(m_img); }

		// later drawing only touches rows a_y0 .. a_y1 - 1
		void Clip(int a_y0, int a_y1);
		void NoClip();

		void VGradient(int x, int y, int w, int h, Rgb a_top, Rgb a_bottom);
		void Fill(int x, int y, int w, int h, Rgb a_c, float a_alpha = 1.0f);
		void Frame(int x, int y, int w, int h, int a_thick, Rgb a_c);
		// the picture scaled to cover the box (cropped at the long side), bilinear
		void Cover(const Image& a_im, int x, int y, int w, int h);

		// UTF-8 text at baseline-independent top a_y; returns the width drawn
		int  Text(int x, int y, const std::string& a_utf8, float a_px, Rgb a_c, float a_alpha = 1.0f);
		int  TextWidth(const std::string& a_utf8, float a_px) const;
		void TextCentered(int a_cx, int y, const std::string& a_utf8, float a_px, Rgb a_c);
		// the text cut with "…" to fit a_maxW
		std::string Fit(const std::string& a_utf8, float a_px, int a_maxW) const;
		// word-wrapped lines (at most a_maxLines, the last one cut with "…")
		std::vector<std::string> Wrap(const std::string& a_utf8, float a_px, int a_maxW, int a_maxLines) const;
		// one icon (Segoe Fluent Icons / MDL2 code point) centred at a_cx, a_cy; false if no icon font has it
		bool Icon(uint32_t a_cp, int a_cx, int a_cy, float a_px, Rgb a_c);
		// make rows a_y0 .. a_y1 fade out (alpha down to 0)
		void FadeOut(int a_y0, int a_y1);
		void FillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Rgb a_c);
		void FillCircle(int a_cx, int a_cy, float a_r, Rgb a_c, float a_alpha = 1.0f);

	private:
		void Blend(int x, int y, Rgb c, float a);

		Image m_img;
		int   m_clipY0 = 0, m_clipY1 = 1 << 30;
	};

	// ---- the tile grid ----

	struct Tile
	{
		std::string                  title, author, status;  // status: "42 %", "neu", ...
		double                       fraction = 0.0;         // reading progress, shown as a bar when started
		bool                         started = false;
		std::shared_ptr<const Image> cover;  // nullptr: a drawn cover with the title on it
		uint32_t                     icon = 0;  // a special tile (inventory, settings, ...): icon instead of a cover
	};

	struct TileView
	{
		std::vector<Tile> tiles;
		int               sel = 0, topRow = 0;
		std::string       header, count;  // "eBooks", "12 Bücher"
		std::vector<std::string> tabs;     // the categories at the top (instead of the header when set)
		int                      tab = 0;
		bool                     tabFocus = false;  // the selection is on the tab bar (Left / Right change the category)
		std::vector<std::pair<std::string, std::string>> prompts;  // key help at the bottom: (key, label)
	};

	struct TileLayout
	{
		int cols = 3, pad = 0, gap = 0, cellW = 0, coverH = 0, rowH = 0;
		int gridTop = 0, gridBottom = 0, footerTop = 0;
		int promptTop = 0, promptH = 0;  // the key help bar, where the phone draws its own
		int VisibleRows() const { return std::max(1, (gridBottom - gridTop + gap) / rowH); }
	};

	TileLayout LayoutTiles(int a_w, int a_h);

	// the first row to show so that the selected one is fully visible (a_top: the row shown first before)
	int ScrollRow(const TileLayout& a_layout, int a_count, int a_sel, int a_top);

	Image DrawTiles(const TileView& a_view, int a_w, int a_h);

	// ---- the compact list (inventory logs, the library as a list) ----

	struct ListRow
	{
		enum Kind { kBook, kData, kAudio, kAction };
		Kind                         kind = kData;
		std::string                  title, sub;  // sub: shown in the footer for the selected row
		std::string                  badge;       // "NEU", "läuft", "42 %"
		int                          badgeStyle = 0;  // 0 plain (dim text), 1 new (orange), 2 playing (blue)
		bool                         unseen = false;  // a log never opened: a struck-through eye on the right
		std::shared_ptr<const Image> cover;   // books
		uint32_t                     icon = 0;  // actions
		std::string                  target;    // what Enter does ("gb:<id>", "book:<key>", "sort", ...)
	};

	struct ListView
	{
		std::vector<std::string> tabs;
		int                      tab = 0;
		bool                     tabFocus = false;
		std::vector<ListRow>     rows;
		int                      sel = 0, top = 0;
		std::string              emptyText;  // shown when there is no item row
		std::vector<std::pair<std::string, std::string>> prompts;
	};

	struct ListLayout
	{
		int pad = 0, top = 0, bottom = 0, rowH = 0, footerTop = 0;
		int Visible() const { return std::max(1, (bottom - top) / std::max(1, rowH)); }
	};

	ListLayout LayoutList(int a_w, int a_h);
	int        ScrollList(const ListLayout& a_layout, int a_count, int a_sel, int a_top);
	Image      DrawList(const ListView& a_view, int a_w, int a_h);

	// the category tabs at the top (a_focus: framed, Left / Right change it)
	void DrawTabs(Canvas& a_canvas, const std::vector<std::string>& a_tabs, int a_tab, bool a_focus, int a_pad);

	// the key help bar in the phone's style, where the phone draws its own (a_layout.promptTop)
	void DrawPrompts(Canvas& a_canvas, const std::vector<std::pair<std::string, std::string>>& a_prompts, const TileLayout& a_layout);
}
