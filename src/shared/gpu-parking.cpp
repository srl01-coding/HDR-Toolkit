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

#include "gpu-parking.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#endif

#include <plugin-support.h>
#include <util/platform.h>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <vector>

namespace hdrtk {

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

struct Parked {
	void *owner;
	std::string tag;
	void (*release)(void *);
	uint64_t since;
};

std::mutex g_mutex; // registry; see the header for the lock order
std::vector<Parked> g_parked;
int g_back_kept = 0; // shown again with textures kept (since the last check)
bool g_logged_start = false;

#ifdef _WIN32
std::mutex g_vram_mutex;
bool g_vram_tried = false;
IDXGIAdapter3 *g_adapter = nullptr;
#endif

// Runs inside the graphics context (main-rendered callback or an allocating filter's
// render), so no lock is ever held while waiting for the graphics lock.
void release_locked(size_t i, const char *why, const VramInfo &v)
{
	Parked p = g_parked[i];
	g_parked.erase(g_parked.begin() + (std::ptrdiff_t)i);
	const double off_s = (double)(os_gettime_ns() - p.since) / 1e9;
	obs_log(LOG_INFO, "[vram] releasing %s (off air %.0f s): %s%s%s", p.tag.c_str(), off_s, why,
		v.valid ? ", " : "", v.valid ? vram_text(v).c_str() : "");
	p.release(p.owner);
}

// Once per frame, on the graphics thread, after the main texture is rendered (inside
// the graphics context, with libobs's draw-callbacks lock held).
void parking_rendered(void *)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	const uint64_t now = os_gettime_ns();
	if (!g_logged_start) {
		g_logged_start = true;
		const VramInfo v = query_vram();
		if (v.valid)
			obs_log(LOG_INFO, "[vram] %s; off-air filters keep their textures below %.0f %% of the budget",
				vram_text(v).c_str(), kParkLimit * 100.0);
		else
			obs_log(LOG_INFO,
				"[vram] video memory budget not available (not Direct3D 11): off-air filters release "
				"their textures after %.0f s",
				(double)kFallbackHoldNs / 1e9);
	}
	if (g_back_kept > 0) {
		const VramInfo v = query_vram();
		obs_log(LOG_INFO, "[vram] on air again with textures kept: %d filter(s)%s%s", g_back_kept,
			v.valid ? "; " : "", v.valid ? vram_text(v).c_str() : "");
		g_back_kept = 0;
	}
	if (g_parked.empty())
		return;
	const VramInfo v = query_vram(); // every frame while something is parked
	if (v.valid) {
		if ((double)v.usage <= kParkLimit * (double)v.budget)
			return;
		// over the limit: release every parked filter now, oldest first (the budget can
		// drop by hundreds of MiB at once, e.g. when an encoder or another program starts)
		while (!g_parked.empty()) {
			size_t oldest = 0;
			for (size_t i = 1; i < g_parked.size(); i++)
				if (g_parked[i].since < g_parked[oldest].since)
					oldest = i;
			release_locked(oldest, "over the parking limit", v);
		}
		return;
	}
	for (size_t i = g_parked.size(); i > 0; i--)
		if (now - g_parked[i - 1].since >= kFallbackHoldNs)
			release_locked(i - 1, "held for the fallback time", v);
}

} // namespace

VramInfo query_vram()
{
	VramInfo r;
#ifdef _WIN32
	std::lock_guard<std::mutex> lock(g_vram_mutex);
	if (!g_vram_tried) {
		g_vram_tried = true;
		obs_enter_graphics();
		if (gs_get_device_type() == GS_DEVICE_DIRECT3D_11) {
			auto *dev = static_cast<ID3D11Device *>(gs_get_device_obj());
			IDXGIDevice *dxgi = nullptr;
			if (dev && SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi))) {
				IDXGIAdapter *a = nullptr;
				if (SUCCEEDED(dxgi->GetAdapter(&a))) {
					if (FAILED(a->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&g_adapter)))
						g_adapter = nullptr;
					a->Release();
				}
				dxgi->Release();
			}
		}
		obs_leave_graphics();
	}
	if (!g_adapter)
		return r;
	DXGI_QUERY_VIDEO_MEMORY_INFO local = {}, shared = {};
	if (FAILED(g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
		return r;
	if (FAILED(g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared)))
		shared.CurrentUsage = 0;
	r.valid = local.Budget > 0;
	r.usage = local.CurrentUsage;
	r.budget = local.Budget;
	r.nonlocal = shared.CurrentUsage;
#endif
	return r;
}

std::string vram_text(const VramInfo &v)
{
	if (!v.valid)
		return "VRAM n/a";
	char buf[128];
	snprintf(buf, sizeof(buf), "VRAM %.2f / %.2f GiB (%.0f %%), shared %.2f GiB", (double)v.usage / kGiB,
		 (double)v.budget / kGiB, 100.0 * (double)v.usage / (double)v.budget, (double)v.nonlocal / kGiB);
	return buf;
}

void parking_init()
{
	obs_add_main_rendered_callback(parking_rendered, nullptr);
}

void parking_shutdown()
{
	obs_remove_main_rendered_callback(parking_rendered, nullptr);
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_parked.clear(); // the filters are already destroyed (each unparked itself)
	}
#ifdef _WIN32
	std::lock_guard<std::mutex> lock(g_vram_mutex);
	if (g_adapter)
		g_adapter->Release();
	g_adapter = nullptr;
	g_vram_tried = false;
#endif
}

void park(void *owner, const std::string &tag, void (*release)(void *))
{
	std::lock_guard<std::mutex> lock(g_mutex);
	for (Parked &p : g_parked)
		if (p.owner == owner)
			return; // already parked: keep the original time
	g_parked.push_back(Parked{owner, tag, release, os_gettime_ns()});
}

void unpark(void *owner)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	for (size_t i = 0; i < g_parked.size(); i++)
		if (g_parked[i].owner == owner) {
			g_parked.erase(g_parked.begin() + (std::ptrdiff_t)i);
			g_back_kept++;
			return;
		}
}

void forget(void *owner)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	g_parked.erase(std::remove_if(g_parked.begin(), g_parked.end(),
				      [owner](const Parked &p) { return p.owner == owner; }),
		       g_parked.end());
}

void release_all_parked(const char *why)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_parked.empty())
		return;
	const VramInfo v = query_vram();
	while (!g_parked.empty())
		release_locked(g_parked.size() - 1, why, v);
}

// ---- render watch --------------------------------------------------------------------

namespace {
thread_local RenderWatch *t_top = nullptr;
}

RenderWatch::RenderWatch(obs_source_t *context, const char *kind, uint64_t &last_log_ns)
	: context_(context),
	  kind_(kind),
	  last_log_ns_(last_log_ns),
	  start_(os_gettime_ns()),
	  parent_(t_top)
{
	t_top = this;
}

RenderWatch::~RenderWatch()
{
	const uint64_t now = os_gettime_ns();
	const uint64_t total = now - start_;
	t_top = parent_;
	if (parent_)
		parent_->child_ns_ += total;
	const uint64_t own = total > child_ns_ ? total - child_ns_ : 0;
	if (own < kWarnNs || now - last_log_ns_ < 2000000000ull)
		return;
	last_log_ns_ = now;
	const VramInfo v = query_vram();
	obs_log(LOG_WARNING, "[vram] %s '%s': render call blocked %.1f ms (%.1f ms incl. nested toolkit filters); %s",
		kind_, context_ ? obs_source_get_name(context_) : "program", (double)own / 1e6, (double)total / 1e6,
		vram_text(v).c_str());
}

} // namespace hdrtk
