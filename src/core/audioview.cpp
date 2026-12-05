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

		// ---- a made-up voice: words with syllables, short pauses between words, longer ones after a sentence ----

		struct Word
		{
			double   start = 0, speak = 0, end = 0;  // seconds: start, end of the sound, end of the pause after it
			int      syllables = 1;
			uint32_t hash = 0;
		};

		bool IsVowel(unsigned char c)
		{
			c = static_cast<unsigned char>(c | 0x20);
			return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c >= 0x80;
		}

		std::vector<std::string> SplitWords(const std::string& a_text)
		{
			std::vector<std::string> out;
			std::string              cur;
			for (const char ch : a_text) {
				if (ch == ' ' || ch == '\n' || ch == '\t') {
					if (!cur.empty()) out.push_back(std::move(cur));
					cur.clear();
				} else {
					cur += ch;
				}
			}
			if (!cur.empty()) out.push_back(std::move(cur));
			return out;
		}

		std::vector<Word> LineWords(const AudioLine& a_line)
		{
			std::vector<Word> out;
			const auto        words = SplitWords(a_line.text);
			if (words.empty() || a_line.length <= 0.0) return out;
			std::vector<double> sound, pause;
			double              sum = 0;
			for (const auto& w : words) {
				int letters = 0;
				for (const char ch : w)
					if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++letters;  // UTF-8: count characters
				const char last = w.back();
				double     rest = 1.0;
				if (last == '.' || last == '!' || last == '?') rest += 6.0;
				else if (last == ',' || last == ';' || last == ':' || last == '-') rest += 3.0;
				sound.push_back(double(letters) + 1.0);
				pause.push_back(rest);
				sum += double(letters) + 1.0 + rest;
			}
			double t = a_line.start;
			for (std::size_t i = 0; i < words.size(); ++i) {
				Word w;
				w.start = t;
				w.speak = t + a_line.length * sound[i] / sum;
				w.end = w.speak + a_line.length * pause[i] / sum;
				int  groups = 0;
				bool in = false;
				for (const char ch : words[i]) {
					const bool v = IsVowel(static_cast<unsigned char>(ch));
					if (v && !in) ++groups;
					in = v;
				}
				w.syllables = std::clamp(groups, 1, 6);
				w.hash = Hash(words[i]) ^ uint32_t(i * 2654435761u);
				t = w.end;
				out.push_back(w);
			}
			return out;
		}

		struct Voice
		{
			std::vector<std::vector<Word>> lines;
			const std::vector<AudioLine>*  src = nullptr;

			explicit Voice(const std::vector<AudioLine>& a_lines) : src(&a_lines)
			{
				for (const auto& l : a_lines) lines.push_back(LineWords(l));
			}

			static float Sound(const Word& w, double t)
			{
				const double u = (t - w.start) / std::max(0.02, w.speak - w.start);
				const int    k = std::min(w.syllables - 1, int(u * w.syllables));
				const float  s = std::fabs(std::sin(kPi * float(w.syllables) * float(u)));
				const float  stress = 0.7f + 0.3f * float((w.hash >> (k * 3)) & 7u) / 7.0f;
				return std::pow(s, 0.6f) * stress;
			}

			// how loud the voice is at a_t, straight from the words (0..1)
			float Raw(double t) const
			{
				if (t < 0) return 0.0f;
				if (lines.empty() || src->empty()) {
					// no transcript: made-up words of 1 to 3 syllables
					const int    k = int(t / 0.42);
					const uint32_t h = uint32_t(k) * 2654435761u ^ 0x9E3779B9u;
					Word         w;
					w.start = k * 0.42;
					w.speak = w.start + 0.22 + 0.12 * double(h & 255u) / 255.0;
					w.syllables = 1 + int((h >> 8) % 3u);
					w.hash = h;
					return t < w.speak ? Sound(w, t) : 0.03f;
				}
				for (std::size_t i = 0; i < lines.size(); ++i) {
					const auto& l = (*src)[i];
					if (t < l.start || t >= l.start + l.length) continue;
					for (const auto& w : lines[i])
						if (t >= w.start && t < w.end) return t < w.speak ? Sound(w, t) : 0.03f;
				}
				return 0.03f;
			}

			// like a level meter: up at once, down slowly
			float Level(double t) const
			{
				constexpr double dt = 0.03, fall = 0.16;
				float            best = 0.0f;
				for (int k = 0; k < 10; ++k) best = std::max(best, Raw(t - k * dt) * float(std::exp(-k * dt / fall)));
				return best;
			}
		};

		// one pixel column of a glowing line from a_ya to a_yb (any order)
		void GlowColumn(Canvas& c, int x, float a_ya, float a_yb, float a_glow, Rgb a_glowC, Rgb a_core, float a_alpha, float a_coreW)
		{
			const float y0 = std::min(a_ya, a_yb), y1 = std::max(a_ya, a_yb);
			const int   top = int(std::floor(y0 - a_glow)), bot = int(std::ceil(y1 + a_glow));
			for (int y = top; y <= bot; ++y) {
				const float py = float(y) + 0.5f;
				const float d = py < y0 ? y0 - py : py > y1 ? py - y1 : 0.0f;
				if (a_glow > 0.0f && d < a_glow) {
					const float g = 1.0f - d / a_glow;
					c.Fill(x, y, 1, 1, a_glowC, a_alpha * 0.32f * g * g);
				}
				if (a_coreW > 0.0f && d < a_coreW) c.Fill(x, y, 1, 1, a_core, a_alpha * std::clamp(a_coreW - d, 0.0f, 1.0f));
			}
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

	namespace
	{
		// the ring style: bars all round the button, the spoken part in colour, moved by the voice; returns the
		// button's middle, a_textTop: where the words go
		int DrawRing(Canvas& c, const AudioView& v, const Voice& voice, const std::string& all, uint32_t seed, int W, int top, int waveH, float r,
			float sf, float u, float fraction, double shownT, int& a_textTop)
		{
			const int   blockH = waveH + int(2.0f * r);
			const float rMax = std::min(float(blockH) * 0.5f, float(W) * 0.42f);
			const int   cy = top + blockH / 2;
			const float r0 = r * 1.32f;
			const float len = std::max(4.0f, rMax - r0);
			const float barW = std::max(2.5f, u * 0.008f);
			const int   n = std::clamp(int(2.0f * kPi * r0 / (barW * 2.3f)), 36, 120);
			const float tt = float(v.t);
			const float head = fraction * float(n);
			for (int i = 0; i < n; ++i) {
				const float f = (float(i) + 0.5f) / float(n);
				const float grain = 0.75f + 0.25f * float((seed >> (i % 24)) & 1u) * std::fabs(std::sin(float(i) * 1.7f + float(seed % 97)));
				const float still = Loudness(all, f) * grain;
				float       amp = still * 0.55f;
				if (v.playing) {
					// the voice runs round from the play head, a little later the farther away
					float d = std::fabs(float(i) + 0.5f - head);
					d = std::min(d, float(n) - d);
					const float lvl = voice.Level(v.t - double(d) * 0.006);
					// smooth lobes round the ring that turn slowly, a little grain on top
					const float band = (0.72f + 0.28f * std::sin(2.0f * kPi * f * 3.0f + tt * 0.9f + float(seed % 13)) * std::sin(2.0f * kPi * f * 5.0f - tt * 0.6f)) *
					                   (0.88f + 0.12f * grain);
					amp = std::max(still * 0.2f, std::clamp(lvl * band * 1.15f, 0.0f, 1.0f));
				}
				const float l = std::max(barW, len * std::clamp(amp, 0.05f, 1.0f));
				const bool  spoken = v.total > 0.0 ? f <= fraction && (v.playing || v.t > 0.0) : v.playing;
				const Rgb   col = spoken ? StripeAt(f) : kLine;
				const float a = 2.0f * kPi * f;
				const float dx = std::sin(a), dy = -std::cos(a);
				// a rounded bar: dots along the ray
				const float step = std::max(1.0f, barW * 0.4f);
				for (float s = 0.0f; s <= l - barW; s += step)
					c.FillCircle(int(std::lround(float(W) * 0.5f + dx * (r0 + barW * 0.5f + s))), int(std::lround(float(cy) + dy * (r0 + barW * 0.5f + s))), barW * 0.5f, col);
			}
			// time under the ring: "0:04 / ca. 0:16"
			std::string t = Clock(shownT);
			if (v.total > 0.0) t += "  /  " + v.approx + Clock(v.total);
			const int ty = cy + int(rMax) + int(u * 0.015f);
			c.TextCentered(W / 2, ty, t, sf, kDim);
			a_textTop = ty + int(sf * 1.4f) + int(u * 0.03f);
			return cy;
		}
	}

	Image DrawAudio(const AudioView& v, int W, int H)
	{
		Canvas           c(W, H, true);  // see-through: the phone's background shows behind it
		const TileLayout L = LayoutTiles(W, H);
		const float      u = float(std::min(W, H));
		const int        pad = L.pad;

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

		// the waveform: a still picture of the whole log (from its words), the part already spoken in colour; while
		// it plays, the voice moves the bars around the play head (or a glowing line in the scope style)
		std::string all;
		for (const auto& l : v.lines) all += l.text + "  ";
		if (all.empty()) all = v.title + " " + v.headerLeft + " " + v.headerRight;
		const Voice    voice(v.lines);
		const int      barW = std::max(3, W / 110), gap = std::max(2, barW * 3 / 4);
		const int      bars = std::max(8, (W - 2 * pad + gap) / (barW + gap));
		const int      x0 = (W - (bars * (barW + gap) - gap)) / 2;
		const int      x1 = W - x0;
		const uint32_t seed = Hash(all);
		const int      cur = CurrentLine(v.lines, v.t);
		const float    tt = float(v.t);
		const float r = std::min(u * 0.075f, float(room) * 0.11f);  // the button
		const float sf = u * 0.032f;
		int         by = 0, textTop = 0;
		if (v.style == 2) {
			by = DrawRing(c, v, voice, all, seed, W, waveTop, waveH, r, sf, u, fraction, shownT, textTop);
		} else if (v.style == 0) {
			// scope: a thin progress line under a glowing trace; the trace leaves a short afterglow
			const int py = waveTop + waveH - std::max(2, H / 300);
			const int pw = x1 - x0;
			c.Fill(x0, py, pw, std::max(2, H / 300), kLine);
			const int done = v.total > 0.0 ? int(fraction * float(pw)) : 0;
			for (int x = 0; x < done; ++x) c.Fill(x0 + x, py, 1, std::max(2, H / 300), StripeAt(float(x) / float(std::max(1, pw))));
			const float amp = float(waveH) * 0.42f;
			const int   sMid = waveTop + (waveH - std::max(2, H / 300) * 3) / 2;
			auto        trace = [&](double t, float a_alpha, bool a_core) {
				const float lvl = v.playing ? std::max(0.025f, voice.Level(t)) : 0.025f;
				const float ph = float(t);
				float       prev = 0.0f;
				for (int x = x0; x < x1; ++x) {
					const float f = float(x - x0) / float(std::max(1, pw));
					const float hann = std::sin(kPi * f) * std::sin(kPi * f);
					const float wave = 0.55f * std::sin(2.0f * kPi * f * 3.1f - ph * 7.0f) + 0.3f * std::sin(2.0f * kPi * f * 7.3f + ph * 11.0f + 1.3f) +
					                   0.15f * std::sin(2.0f * kPi * f * 13.7f - ph * 17.0f + 0.4f);
					const float yv = float(sMid) - amp * lvl * hann * wave;
					GlowColumn(c, x, x == x0 ? yv : prev, yv, a_core ? float(waveH) * 0.10f : 0.0f, kStripe[3], a_core ? kInk : kStripe[3], a_alpha,
						a_core ? std::max(1.2f, u * 0.0035f) : std::max(1.0f, u * 0.0025f));
					prev = yv;
				}
			};
			if (v.playing) {
				trace(v.t - 0.10, 0.18f, false);
				trace(v.t - 0.05, 0.35f, false);
			}
			trace(v.t, 1.0f, true);
		} else {
			const float center = v.total > 0.0 ? fraction * float(bars) : float(bars) / 2.0f;
			const float reach = v.total > 0.0 ? std::max(6.0f, float(bars) * 0.14f) : float(bars) * 0.55f;
			for (int i = 0; i < bars; ++i) {
				const float f = (float(i) + 0.5f) / float(bars);
				// the still shape: loudness of the words at this place, a little grain, softer at the ends
				const float grain = 0.75f + 0.25f * float((seed >> (i % 24)) & 1u) * std::fabs(std::sin(float(i) * 1.7f + float(seed % 97)));
				const float ends = 0.35f + 0.65f * std::sin(kPi * std::clamp(f * 1.08f - 0.04f, 0.0f, 1.0f));
				float       amp = Loudness(all, f) * grain * ends;
				const bool  spoken = v.total > 0.0 ? f <= fraction : v.playing;
				if (v.playing) {
					// near the play head the bars follow the voice; the farther away, the later (a ripple outwards)
					const float d = std::fabs(float(i) + 0.5f - center);
					const float near = std::max(0.0f, 1.0f - d / reach);
					if (near > 0.0f) {
						const float lvl = voice.Level(v.t - double(d) * 0.012);
						// every bar its own slowly changing share of the voice, like the bands of an equalizer
						const float band = 0.6f + 0.4f * std::sin(float(i) * 1.31f + float(seed % 13) + tt * 0.9f) * std::sin(float(i) * 0.47f - tt * 0.55f + 2.1f);
						const float live = std::clamp(lvl * band * 1.3f, 0.0f, 1.0f);
						const float w = std::sqrt(near);
						amp = amp * (1.0f - w) + w * live;
					}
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
		}

		if (v.style != 2) {
			// time: spoken / all (estimated)
			y = waveTop + waveH + int(u * 0.02f);
			const std::string left = Clock(shownT);
			const std::string right = v.total > 0.0 ? v.approx + Clock(v.total) : std::string();
			c.Text(x0, y, left, sf, kDim);
			if (!right.empty()) c.Text(W - x0 - c.TextWidth(right, sf), y, right, sf, kDim);
			by = y + int(sf * 0.5f) + int(r * 0.9f);
			textTop = by + int(r) + int(u * 0.035f);
		}

		// the button
		// drawn shapes, not an icon font: exactly centred whatever font the game has
		c.FillCircle(W / 2, by, r + std::max(2.0f, u * 0.006f), kLine);
		c.FillCircle(W / 2, by, r, kInk);
		const float cx = float(W / 2) + 0.5f, cy = float(by) + 0.5f;
		if (v.playing) {
			const int s = int(r * 0.62f) | 1;  // odd: the same number of pixels on each side of the middle one
			c.Fill(W / 2 - s / 2, by - s / 2, s, s, kBgTop);
		} else {
			// a triangle looks centred when its centre of mass sits a little right of the middle
			const float h = r * 0.9f, w = h * 0.87f, left = cx - w * 0.42f;
			c.FillTriangle(left, cy - h / 2, left + w, cy, left, cy + h / 2, kBgTop);
		}

		// the words: the line being spoken, the next one dimmer
		y = textTop;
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
				const Rgb col = now ? kInk : li < show ? kLine : kDim;
				c.TextCentered(W / 2, ry, rows[k].text, lf2, col);
			}
			c.NoClip();
			// fade the bottom edge
			const int fade = std::min(rowH, std::max(0, area1 - area0) / 4);
			c.FadeOut(area1 - fade, area1);
		}

		DrawPrompts(c, v.prompts, L);
		return c.Take();
	}
}
