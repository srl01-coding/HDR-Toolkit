/*
HDR Toolkit
Copyright (C) 2026 srl01-coding

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

#pragma once

// Filter input capture and result drawing shared by the multi-pass filters (HDR Denoise,
// HDR Sharpen): the filter renders everything before it into its own texrender, the
// way libobs does for filters, and draws its result the way libobs draws a filter
// result (premultiplied, blend ONE / INVSRCALPHA).

#include "obs-color-context.hpp"

#include <obs-module.h>

#include <cstdint>
#include <string>

namespace hdrtk {

struct FilterInput {
	gs_texrender_t *texrender = nullptr;
	enum gs_color_format format = GS_UNKNOWN;
	void destroy(); // graphics context
};

// Renders the filter's input (obs_source_skip_video_filter) into `in` in the target's
// native space and staging format. Returns the texture, or nullptr on failure.
gs_texture_t *capture_filter_input(obs_source_t *filter, FilterInput &in, const RenderContext &ctx);

// Draws `tex` into the current target (default effect "Draw", premultiplied,
// sRGB-aware for OBS_SOURCE_SRGB filters).
void draw_filter_result(gs_texture_t *tex);

// Out-of-GPU-memory back-off. When a texture cannot be created the owner releases
// everything it holds, passes its input through and does not try again for
// kRetryNs: retrying every frame (several CreateTexture2D calls per frame, each of
// which can stall while the driver tries to make room) turns a full GPU into a frozen
// OBS. One warning per episode, one line when allocation works again.
class AllocBackoff {
public:
	static constexpr uint64_t kRetryNs = 3000000000ull;

	bool blocked() const;                // true while waiting to retry
	void failed(const std::string &who); // after releasing what the owner holds
	void succeeded(const std::string &who);

private:
	uint64_t retry_at_ = 0;
	bool failing_ = false;
	uint32_t retries_ = 0;
};

// Releases the textures of a filter whose source is no longer shown anywhere
// (obs_source_info.hide). A hidden source is not rendered, so its intermediate
// frames only hold GPU memory; they are recreated on the next render.
template<class F> void release_on_hide(F *f)
{
	obs_enter_graphics();
	f->release_gpu();
	obs_leave_graphics();
}

} // namespace hdrtk
