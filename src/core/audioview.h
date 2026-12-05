// The audio log player: one canvas picture per frame (title, a speech-like waveform in the four stripe colours,
// progress, a play / stop button and the line being spoken).
#pragma once

#include "core/canvas.h"
#include "core/gametext.h"

#include <string>
#include <utility>
#include <vector>

namespace Reader
{
	struct AudioView
	{
		std::string            label;  // "AUDIO-LOG"
		std::string            title, headerLeft, headerRight;
		std::vector<AudioLine> lines;
		double                 total = 0.0;  // seconds (estimated); 0: unknown
		double                 t = 0.0;      // seconds since start
		bool                   playing = false;
		int                    style = 0;  // 0 scope, 1 bars, 2 ring
		std::string            status;     // an error or a hint, shown instead of the transcript when set
		std::string            emptyText;  // shown when there are no lines
		std::string            approx;     // "ca. "
		std::vector<std::pair<std::string, std::string>> prompts;
	};

	// the line spoken at a_t (-1: none)
	int CurrentLine(const std::vector<AudioLine>& a_lines, double a_t);

	// "1:05"
	std::string Clock(double a_seconds);

	Image DrawAudio(const AudioView& a_view, int a_w, int a_h);
}
