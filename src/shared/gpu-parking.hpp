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

/*
 * GPU memory budget and parking of off-air filters (5 Dec 2026).
 *
 * Until 8d563e7 a filter freed its textures as soon as its source was hidden (scene off
 * air) and re-created them on the next cut to it. On the 4 GB GTX 1650 Super that put
 * ~260 MiB of allocations per camera on the first frame of every transition; the user
 * saw one burst of ~26 lost frames at a cut. Now a hidden filter is *parked*: it keeps
 * its textures while the process's video memory stays below kParkLimit of the Windows
 * budget (DXGI QueryVideoMemoryInfo); above it, the filter parked longest is released
 * first, one per check, away from the cut. Any failed allocation releases every parked
 * filter. Without DXGI (OpenGL, macOS, Linux) parked filters are released after
 * kFallbackHoldNs.
 *
 * Threads: park / unpark from any thread (hide / show / destroy callbacks); releases run
 * on the graphics thread (tick callback, or the allocating filter) inside the graphics
 * context. The registry lock is held during a release so a filter cannot be destroyed
 * underneath it: a destroy callback must call unpark() BEFORE obs_enter_graphics().
 */

#include <obs-module.h>

#include <cstdint>
#include <string>

namespace hdrtk {

constexpr double kParkLimit = 0.80;                  // fraction of the budget
constexpr uint64_t kParkCheckNs = 250000000ull;      // budget checks while parked
constexpr uint64_t kFallbackHoldNs = 10000000000ull; // without DXGI

struct VramInfo {
	bool valid = false;
	uint64_t usage = 0;    // this process, dedicated (local) segment
	uint64_t budget = 0;   // what Windows currently lets this process use there
	uint64_t nonlocal = 0; // this process, shared (system memory) segment
};
VramInfo query_vram();                    // D3D11 only; .valid = false elsewhere
std::string vram_text(const VramInfo &v); // "VRAM 2.91 / 3.40 GiB (86 %), shared 0.12 GiB"

void parking_init();     // module load: registers the tick callback
void parking_shutdown(); // module unload

// hide: keep the owner's textures, release them later under memory pressure.
void park(void *owner, const std::string &tag, void (*release)(void *owner));
// show: the owner is on air again; nothing is released.
void unpark(void *owner);
// destroy: drop the owner from the registry (call before obs_enter_graphics()).
void forget(void *owner);
// After a failed allocation: free every parked owner now (graphics thread).
void release_all_parked(const char *why);

template<class F> void park_on_hide(F *f)
{
	park(f, f->tag(), [](void *p) { static_cast<F *>(p)->release_gpu(); });
}

// Warns when a filter's render call blocks the graphics thread (texture creation while
// the driver makes room, a full command queue, a synchronous map). Exclusive time: a
// toolkit filter nested in another's input capture is subtracted from the outer one.
class RenderWatch {
public:
	static constexpr uint64_t kWarnNs = 20000000ull; // 20 ms (frame time 33 ms at 30 fps)
	RenderWatch(obs_source_t *context, const char *kind, uint64_t &last_log_ns);
	~RenderWatch();
	RenderWatch(const RenderWatch &) = delete;
	RenderWatch &operator=(const RenderWatch &) = delete;

private:
	obs_source_t *context_;
	const char *kind_;
	uint64_t &last_log_ns_;
	uint64_t start_;
	uint64_t child_ns_ = 0;
	RenderWatch *parent_;
};

} // namespace hdrtk
