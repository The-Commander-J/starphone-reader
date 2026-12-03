#include "core/audioview.h"

#include "core/util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Reader
{
	namespace
	{
		constexpr float kPi = 3.14159265f;

		// how loud the text "sounds" at a place: letters loud, spaces and punctuation quiet (a_text bytes, UTF-8 is fine)
		float Loudness(const std::string& a_text, double a_where)
		{
			if (a_text.empty()) return 0.0f;
			const int n = int(a_text.size());
			const int at = std::clamp(int(a_where * double(n)), 0, n - 1);
			float     sum = 0.0f;
			int       count = 0;
			for (int k = at - 2; k <= at + 2; ++k) {
				if (k < 0 || k >= n) continue;
				const unsigned char c = static_cast<unsigned char>(a_text[std::size_t(k)]);
				const bool          quiet = c == ' ' || c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':' || c == '-';
				// vowels a bit louder than consonants
				const bool vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c >= 0x80;
				sum += quiet ? 0.18f : vowel ? 1.0f : 0.72f;
				++count;
			}
			return count ? sum / float(count) : 0.0f;
		}

		Rgb Mix(Rgb a, Rgb b, float f)
		{
			return { uint8_t(float(a.r) + (float(b.r) - float(a.r)) * f), uint8_t(float(a.g) + (float(b.g) - float(a.g)) * f),
				uint8_t(float(a.b) + (float(b.b) - float(a.b)) * f) };
		}

		// the four stripe colours across the width
		Rgb StripeAt(float f)
		{
			f = std::clamp(f, 0.0f, 1.0f) * 3.0f;
			const int i = std::min(2, int(f));
			return Mix(kStripe[i], kStripe[i + 1], f - float(i));
		}

		uint32_t Hash(const std::string& s)
		{
			uint32_t h = 2166136261u;
			for (const char c : s) h = (h ^ uint8_t(c)) * 16777619u;
			return h;
		}
	}

	int CurrentLine(const std::vector<AudioLine>& a_lines, double a_t)
	{
		for (int i = 0; i < int(a_lines.size()); ++i) {
			const auto& l = a_lines[std::size_t(i)];
			if (a_t >= l.start && a_t < l.start + l.length) return i;
		}
		return -1;
	}

	std::string Clock(double a_seconds)
	{
		const int s = std::max(0, int(a_seconds + 0.5));
		char      buf[16];
		std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
		return buf;
	}

	Image DrawAudio(const AudioView& v, int W, int H)
	{
		Canvas           c(W, H);
		const TileLayout L = LayoutTiles(W, H);
		const float      u = float(std::min(W, H));
		const int        pad = L.pad;
		c.VGradient(0, 0, W, H, kBgTop, kBgBottom);

		// header: label with the stripe, title, the slate's header lines
		int         y = int(float(H) * 0.03f);
		const float lf = u * 0.034f;
		c.Text(pad, y, v.label, lf, kDim);
		const int lw = c.TextWidth(v.label, lf);
		const int sw = std::max(8, W / 26);
		for (int i = 0; i < 4; ++i) c.Fill(pad + lw + int(lf * 0.7f) + i * sw, y + int(lf * 0.45f), sw, std::max(3, H / 260), kStripe[i]);
		y += int(lf * 1.6f);
		const float tf = u * 0.062f;
		const auto  title = c.Wrap(v.title, tf, W - 2 * pad, 2);
		for (const auto& line : title) {
			c.Text(pad, y, line, tf, kInk);
			y += int(tf * 1.18f);
		}
		std::string sub = v.headerLeft;
		if (!v.headerRight.empty()) sub += (sub.empty() ? "" : "   \xC2\xB7   ") + v.headerRight;
		if (!sub.empty()) {
			const float hf = u * 0.034f;
			c.Text(pad, y + int(hf * 0.1f), c.Fit(sub, hf, W - 2 * pad), hf, kDim);
			y += int(hf * 1.5f);
		}

		// what is left above the key help: waveform, time, button, transcript
		const int   bottom = L.promptTop - int(u * 0.02f);
		const int   room = std::max(40, bottom - y);
		const int   waveTop = y + int(float(room) * 0.05f);
		const int   waveH = std::max(24, int(float(room) * 0.30f));
		const int   mid = waveTop + waveH / 2;
		const float fraction = v.total > 0.0 ? float(std::clamp(v.t / v.total, 0.0, 1.0)) : 0.0f;
		const double shownT = v.total > 0.0 ? std::min(v.t, v.total) : v.t;

		// the waveform: a still picture of the whole log (from its words), the part already spoken in colour, the
		// bars around the play head moving while it plays
		std::string all;
		for (const auto& l : v.lines) all += l.text + "  ";
		if (all.empty()) all = v.title + " " + v.headerLeft + " " + v.headerRight;
		const int      barW = std::max(3, W / 110), gap = std::max(2, barW * 3 / 4);
		const int      bars = std::max(8, (W - 2 * pad + gap) / (barW + gap));
		const int      x0 = (W - (bars * (barW + gap) - gap)) / 2;
		const uint32_t seed = Hash(all);
		const int      cur = CurrentLine(v.lines, v.t);
		for (int i = 0; i < bars; ++i) {
			const float f = (float(i) + 0.5f) / float(bars);
			// the still shape: loudness of the words at this place, a little grain, softer at the ends
			const float grain = 0.75f + 0.25f * float((seed >> (i % 24)) & 1u) * std::fabs(std::sin(float(i) * 1.7f + float(seed % 97)));
			const float ends = 0.35f + 0.65f * std::sin(kPi * std::clamp(f * 1.08f - 0.04f, 0.0f, 1.0f));
			float       amp = Loudness(all, f) * grain * ends;
			const bool  spoken = v.total > 0.0 ? f <= fraction : v.playing;
			if (v.playing) {
				// near the play head (or everywhere when the length is unknown) the bars move with the speech
				const float near = v.total > 0.0 ? std::max(0.0f, 1.0f - std::fabs(f - fraction) * 9.0f) : 1.0f;
				float       now = 0.35f;
				if (cur >= 0) {
					const auto& l = v.lines[std::size_t(cur)];
					now = Loudness(l.text, (v.t - l.start) / std::max(0.1, l.length));
				}
				const float wobble = 0.5f + 0.5f * std::sin(float(i) * 0.9f + float(v.t) * 11.0f) * std::sin(float(i) * 0.37f - float(v.t) * 7.3f + 1.7f);
				amp = amp * (1.0f - near) + near * now * (0.35f + 0.65f * wobble);
			}
			const int h = std::max(barW, int(float(waveH) * std::clamp(amp, 0.04f, 1.0f)));
			const int x = x0 + i * (barW + gap);
			if (spoken) c.Fill(x, mid - h / 2, barW, h, StripeAt(f));
			else c.Fill(x, mid - h / 2, barW, h, kLine);
		}
		if (v.total > 0.0 && (v.playing || v.t > 0.0)) {
			const int px = x0 + int(fraction * float(bars * (barW + gap) - gap));
			c.Fill(px - 1, waveTop - int(u * 0.01f), 2, waveH + int(u * 0.02f), kInk);
		}

		// time: spoken / all (estimated)
		const float sf = u * 0.032f;
		y = waveTop + waveH + int(u * 0.02f);
		const std::string left = Clock(shownT);
		const std::string right = v.total > 0.0 ? v.approx + Clock(v.total) : std::string();
		c.Text(x0, y, left, sf, kDim);
		if (!right.empty()) c.Text(W - x0 - c.TextWidth(right, sf), y, right, sf, kDim);

		// the button
		const float r = std::min(u * 0.075f, float(room) * 0.11f);
		const int   by = y + int(sf * 0.5f) + int(r * 0.9f);
		c.FillCircle(W / 2, by, r + std::max(2.0f, u * 0.006f), kLine);
		c.FillCircle(W / 2, by, r, v.playing ? kInk : kStripe[1]);
		const uint32_t icon = v.playing ? 0xE71A : 0xE768;  // Stop, Play
		if (!c.Icon(icon, W / 2 + (v.playing ? 0 : int(r * 0.08f)), by, r * 0.95f, kBgTop)) {
			// no icon font: a drawn triangle / square
			if (v.playing) {
				const int s = int(r * 0.7f);
				c.Fill(W / 2 - s / 2, by - s / 2, s, s, kBgTop);
			} else {
				const int s = int(r * 0.8f);
				for (int k = 0; k < s; ++k) {
					const int hh = s - k;
					c.Fill(W / 2 - s / 3 + k, by - hh / 2, 1, hh, kBgTop);
				}
			}
		}

		// the words: the line being spoken, the next one dimmer
		y = by + int(r) + int(u * 0.035f);
		const float wf = u * 0.045f;
		const int   maxW = W - 2 * pad;
		auto        lineRoom = [&](float a_px) { return std::max(0, (bottom - y) / int(a_px * 1.25f)); };
		if (!v.status.empty()) {
			for (const auto& l : c.Wrap(v.status, wf * 0.85f, maxW, std::max(1, lineRoom(wf * 0.85f)))) {
				c.TextCentered(W / 2, y, l, wf * 0.85f, kStripe[1]);
				y += int(wf * 0.85f * 1.25f);
			}
		} else if (v.lines.empty()) {
			for (const auto& l : c.Wrap(v.emptyText, wf * 0.85f, maxW, std::max(1, lineRoom(wf * 0.85f)))) {
				c.TextCentered(W / 2, y, l, wf * 0.85f, kDim);
				y += int(wf * 0.85f * 1.25f);
			}
		} else {
			// like song lyrics: every line, the spoken one bright, the ones before darker; scrolled so that the
			// line being spoken (or coming next) sits second from the top
			int show = cur;
			if (show < 0) {
				show = 0;
				for (int i = 0; i < int(v.lines.size()); ++i)
					if (v.lines[std::size_t(i)].start <= v.t) show = std::min(int(v.lines.size()) - 1, i + 1);
				if (!v.playing && v.t <= 0.0) show = 0;
			}
			const float lf2 = wf * 0.92f;
			const int   rowH = int(lf2 * 1.3f), gapH = int(lf2 * 0.55f);
			struct Row
			{
				std::string text;
				int         line;
			};
			std::vector<Row> rows;
			std::vector<int> firstRow;
			for (int i = 0; i < int(v.lines.size()); ++i) {
				firstRow.push_back(int(rows.size()));
				for (auto& w : c.Wrap(v.lines[std::size_t(i)].text, lf2, maxW, 6)) rows.push_back({ std::move(w), i });
			}
			// pixel top of each row
			std::vector<int> top(rows.size());
			int              yy = 0;
			for (std::size_t k = 0; k < rows.size(); ++k) {
				if (k > 0 && rows[k].line != rows[k - 1].line) yy += gapH;
				top[k] = yy;
				yy += rowH;
			}
			const int area0 = y, area1 = bottom;
			int       offset = 0;
			if (show > 0) offset = top[std::size_t(firstRow[std::size_t(show - 1)])];
			// do not scroll past the end when it all fits
			offset = std::clamp(offset, 0, std::max(0, yy - (area1 - area0)));
			if (show < int(firstRow.size()) && top[std::size_t(firstRow[std::size_t(show)])] - offset < 0) offset = top[std::size_t(firstRow[std::size_t(show)])];
			c.Clip(area0, area1);
			for (std::size_t k = 0; k < rows.size(); ++k) {
				const int ry = area0 + top[k] - offset;
				if (ry + rowH < area0 || ry > area1) continue;
				const int  li = rows[k].line;
				const bool now = li == show;
				const Rgb  col = now ? kInk : li < show ? kLine : kDim;
				c.TextCentered(W / 2, ry, rows[k].text, lf2, col);
			}
			c.NoClip();
			// fade the bottom edge
			const int fade = std::min(rowH, std::max(0, area1 - area0) / 4);
			for (int k = 0; k < fade; ++k) c.Fill(0, area1 - fade + k, W, 1, kBgBottom, float(k + 1) / float(fade + 1));
		}

		DrawPrompts(c, v.prompts, L);
		return c.Take();
	}
}
