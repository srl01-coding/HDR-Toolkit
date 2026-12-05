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
 * air) and re-created them on the next cut to it: ~260 MiB of allocations per camera on
 * the first frame of every transition on the user's 4 GB GTX 1650 Super. Now a hidden
 * filter is *parked*: it keeps its textures while this process's dedicated video memory
 * stays below kParkLimit of the Windows budget (DXGI QueryVideoMemoryInfo, checked every
 * frame while anything is parked). As soon as usage is over the limit, every parked
 * filter is released (oldest first) in the same frame. A failed allocation also releases
 * every parked filter. Without DXGI (OpenGL, macOS, Linux) parked filters are released
 * after kFallbackHoldNs.
 *
 * v2 (5 Dec, after the user's 21:03 stop at 108 % of budget while streaming): 67c734b3d
 * checked every 250 ms from a tick callback and released ONE filter per check, so a cut
 * could allocate the incoming chain while an outgoing one was still held; the tick also
 * waited for the graphics lock while holding libobs's draw-callbacks lock and ours. Now
 * the check runs in a main-rendered callback (already inside the graphics context), the
 * limit is 65 % (the budget moved by 0.38 GiB in one second when streaming started; one
 * camera chain is ~9 % of it), and everything parked goes at once.
 *
 * Threads / locks: park / unpark / forget take only the registry lock (any thread: hide /
 * show / destroy callbacks). Releases run only on the graphics thread inside the graphics
 * context (main-rendered callback, or a filter's render after a failed allocation), with
 * the registry lock held, so a filter cannot be destroyed underneath a release; a destroy
 * callback must call forget() BEFORE obs_enter_graphics(). Order everywhere: graphics ->
 * registry; nothing takes the graphics lock while holding the registry lock.
 */

#include <obs-module.h>

#include <cstdint>
#include <string>

namespace hdrtk {

constexpr double kParkLimit = 0.65;                  // fraction of the budget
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
// After a failed allocation: free every parked owner now (graphics thread, inside the
// graphics context).
void release_all_parked(const char *why);

template<class F> void park_on_hide(F *f)
{
	// the four cameras' filters share names ("HDR Input"): name the source too
	obs_source_t *parent = f->context ? obs_filter_get_parent(f->context) : nullptr;
	const char *pname = parent ? obs_source_get_name(parent) : nullptr;
	park(f, f->tag() + " on '" + (pname ? pname : "?") + "'", [](void *p) { static_cast<F *>(p)->release_gpu(); });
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
