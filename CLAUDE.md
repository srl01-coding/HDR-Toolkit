# HDR Toolkit - working notes for Claude

Governing spec: *OBS HDR Toolkit: implementation brief for Claude Code* v1.0
(3 Oct 2026; project renamed "HDR Toolkit", package hdr-toolkit, on 1 Nov - OBS forum naming policy). It supersedes earlier conversations. Work packages P0-P5 (brief 12.1).
Program denoise: `docs/denoise/BRIEF_v1.2.md` governs (its own P0-P5); design notes in
`docs/denoise/DENOISE.md`. HQDN3D must be written independently from
`docs/HQDN3D_DESIGN.md` - never copy/port FFmpeg/MPlayer code (brief 28).

## Non-negotiables (brief 3, 12.4)
- No `GS_RGBA` intermediate for non-SRGB spaces; no `saturate`/`max(rgb,0)` in HDR paths.
- Do not decode HLG/PQ; do not treat 940 or 1.0 as a ceiling.
- Space policy: preserve native (`docs/COLOR_PIPELINE.md`); libobs converts at the consumer.
- `OBS_NO_DIRECT_RENDERING`; premultiplied output, blend ONE/INVSRCALPHA, push/pop state.
- Identity must be proven with forced shader render, not with a skip path.
- New instances neutral; soft clips/gamut limiter default OFF.
- Production IDs `hdr_toolkit_transform_v1` / `hdr_toolkit_color_v1`: register only when
  their schema is real; any processing-order change needs a versioned migration.
- Mark tests NOT RUN unless actually executed; never infer results.

## Environment
- No OBS/GPU here. Build = GitHub Actions (template), push to `main`.
- Syntax check locally against OBS 32.2.2 headers; CPU tests in `tests/cpu`.
- Format: clang-format 19 (`.clang-format`), gersemi for CMake (CI check-format on main). CI's gersemi
  (obsproject/tools) formats like gersemi 0.17.1, not current pip gersemi: check CMake with a 0.17.1 venv.
- CI: .github/scripts/fetch_deps.py pre-fetches buildspec deps (+ OBS sources' x86 obs-deps) with retries;
  archives cached (key deps-v2); buildspec_common copies *-deps-* into the OBS sources' .deps (9 Nov, 504s).

## Status
P0 done (G0, N1 qualitative, N3b observed in OBS 32.2.2). P1 Corner Pin implemented
(transform-filter.cpp; shader mirrored in quad-math.cpp - keep in lock-step). Pre-warp (1 Nov, user): rotation then barrel/pincushion
before the corners, schema 2 (quad-math PreWarp, shader pre_warp() mirrored by shader_prewarp - lock-step; T9-T12). P2 global Color
implemented (color-filter.cpp; hdr-color.effect mirrored in color-math.cpp shader_grade - keep in
lock-step). P3 tonal zones implemented; user-directed changes (4 Oct): seven zones
(Midtones added), handover chain Dark..Highlight at -4/-1/+1/+3 (weights sum to 1), Specular full
from +5; schema 4, older settings not migrated (user will regrade). Offset (user-directed,
before Grade Mix) and P3b soft clips done. Next: P4/P5 only after the user's go-ahead.
Denoise: P0 implemented (main-rendered hook, main-mix + frame-time dedupe, Identity pass,
counters, Tools menu controller; user saw Identity unchanged, formal gates NOT RUN). P1 HQDN3D-style
temporal implemented (hqdn3d-math.cpp mirrors hdr-program-denoise.effect - keep in lock-step);
gates H-* NOT RUN. Shader pre-flight: tools/check-effect-hlsl.py with DXC.
Denoise P2 per docs/denoise/P2_DECISION_RESPONSE.md (Option D; governs P2): spatial B implemented
(spatial-math.cpp mirrors SpatialH/V in hdr-program-denoise.effect - keep in lock-step; spatial before
temporal; strengths default 0), A = CPU reference only, D3D11 compute identity spike implemented
(d3d11-compute.cpp, Windows-only, 3 isolation variants). Gates SP-*/CS-* NOT RUN. Next: user runs P1 on real
footage + CS gates; A compute only after the spike passes; no P2 defaults/A-vs-B choice before P1 real footage.
Denoise P2.5 (docs/denoise/ROADMAP_CORRECTION_MOTION_AWARE.md + P2_5_AMENDMENT.md, amendment wins): NLMeans
design + CPU refs (nlm-math, candidates (dx,dy,dt), policies A/B/H, tgain), tools/denoise-sim comparison with oracle-flow
MC (no optical-flow code may be written without authorisation), NVOF capability probe (nvof-probe.cpp, vendored BSD-3
headers in third_party/nvof). Findings: docs/denoise/MOTION_AWARE_TEMPORAL.md; measured noise: NOISE_MODEL.md (sample
clip is post-encoder; footage never committed - real people). GPU NLM/NVOF integration waits for CS gates + user.
5 Oct: HIGH_BITRATE_ANALYSIS.md (instructing AI) supersedes the 20 Mbit/s noise model for calibration. Decisions:
A TNLM GPU deprioritised; B NVOFA after NV-G0; C T(Y) noise profile implemented (noise-profile.cpp, shader
profile_mult, identity default, development curve "measured 2026-10-05", max multiplier; curve NOT frozen); D P1 continues,
HQ response = MC confidence; E spatial NLM lower priority. Next motion sample = motion footage (user).
5 Oct (PLACEMENT_UPDATE.md): NLMeans PARKED (no GPU/UI/benchmark work). Placement implemented: denoise-core.cpp
(shared core + settings model + telemetry + shared effect) with two front-ends: denoise-filter.cpp ("HDR Denoise",
hdr_toolkit_denoise_filter_v1, per-frame dedupe, continuity reset >2.5 frame intervals, protection default off) and
program-denoise.cpp. Never duplicate algorithm code between front-ends. Gates PL-* NOT RUN. Debug gain up to 1024;
Temporal weight debug view. 7 Oct: STRENGTH_SCALES.md (equal S is not equal strength; temporal
needs S 6-8 on measured noise); spatial-only skips metric/temporal passes (temporal_skipped, PL-G8).
10 Oct: darks - knee K is the noise floor (fit K~8 nits); knee range 0.01-20, default 0.1 kept;
noise-normalised removal view; do not combine K~8 with the measured profile (KN-1).
10 Oct (user): strengths 0-100 (0-20 unchanged); T linear; temporal beta cap 0.9 -> 0.99 above S 20
(history_beta, RGBA32F history above 20); SR-1.
10 Oct (user): live noise measurement in HDR Denoise (noise-meter*.cpp, SampleGrid, NOISE_MEASUREMENT.md);
Apply sets knee + identity profile; knee range 0.01-50; label "Noise floor (comparison knee)"; NM-1.
1 Nov: renamed to HDR Toolkit (package/DLL hdr-toolkit, repo renamed srl01-coding/HDR-Toolkit; work in /home/claude/hdr-toolkit); filter IDs unchanged;
Program Denoise migrates its config from plugin_config/obs-hdr-toolkit. Historical docs/denoise briefs keep the old name.
7 Nov (user): HDR Sharpen (src/sharpen, hdr-sharpen.effect mirrored by sharpen_f - lock-step; docs/SHARPEN.md;
SH-1..4). Shared capture/draw in src/shared/filter-io (denoise filter uses it too).
7 Nov (user): HDR Input (src/input; hdr-input.effect mirrored by reinterpret_f - lock-step; docs/HDR_INPUT.md;
IN-1..4). The ONE sanctioned HLG decode: undo OBS's sRGB decode of SDR-tagged HLG and apply OBS's own HLG decode.
Output stays in the parent's SRGB_16F with values >1 (libobs takes item space from the async parent;
reporting 709_EXTENDED got tone-mapped back to SDR - user saw no change, fixed 8 Nov).
Signal analysis rebuilds Y' codes, lattice coherence 6-10 bit (SignalMeter uses denoise sample_grid).
8 Nov (user): SDR Conversion (src/sdr; hdr-sdr.effect mirrored by bt2446a_f / obs_reinhard_f - lock-step;
docs/SDR_CONVERSION.md; C39, SD-1..4). Output always reported SRGB_16F (709_EXTENDED only for split on an HDR
canvas) so libobs never applies DrawTonemap on top. SDR output clipped 0..1 by design (it is the SDR rendition).
8 Nov (user): HDR Scale (src/scale; hdr-scale.effect mirrored by resample_f - lock-step; docs/HDR_SCALE.md;
C40, SC-1..4). Church canvas 4560x2160 (19:9; YouTube live needs 2160 high, no letterbox). Filter sets its own
size (get_width/height); item at 1:1. Enlarging = PQ domain + anti-ring, reducing = linear, no clamp.
8 Nov (user): HDR Transform schema 3: output size (scale::compute_layout after the corner pin; one resample) +
High quality sampling (2-D Lanczos-3, footprint-widened when reducing, PQ + anti-ring when enlarging;
hdr-transform.effect SampleHQ/SampleBicubic/EncodePQ/map_px mirrored by warp-math.cpp - lock-step; C41, T13-T17).
9 Nov: HQ as default overloaded the user's GTX 1650 Super (rotation + pincushion: 8.5 % frames missed) -> default
back to Bilinear; added Sharp (bicubic, 16 taps, constant cost); HQ separable fast path + RGBA16F PQ copy; anti-ring 100. Render now
via filter-io capture + own targets (per-frame dedupe); effect params reset per technique - set before each pass.
9 Nov (user): SDR in HDR (src/sdrhdr; hdr-sdr-in-hdr.effect mirrored by place_f - lock-step; docs/SDR_IN_HDR.md;
C42, SI-1..4). Active only on HDR canvas + SDR input; output reported SRGB_16F (values >1 kept). Expansion curve is
NOT a standard (documented as such).
28 Nov: GPU out of memory on the GTX 1650 Super (4 DeckLink cameras + chains; Safe Mode fine). All multi-pass filters
free their textures on hide (release_gpu + filter-io release_on_hide) and back off 3 s after a failed allocation
(hdrtk::AllocBackoff; denoise Core has its own, shared by both front-ends); RenderContext equality ignores
consumer_space (a second consumer flipped it every render). Color/Neutral use libobs's filter texrender (not ours).
Transform's PQ copy is freed when not High quality. MEM-1..4 NOT RUN.
28 Nov (user): HDR Sharpen Quality Fast (mode 1): one-pass 3x3 binomial PSFast mirrored by sharpen_fast_f
(lock-step), no RG32F; Standard unchanged and default. SH-5 NOT RUN.
5 Dec: NV-G0 PASS on GTX 1650 SUPER (grids {4}, hint {4,8}, max 4096x4096, API 5.0 runtime) - 4560 canvas exceeds
the width limit (flow on a reduced frame for Program Denoise). User plans RTX 3060 Ti/3070 (8 GB): re-run NV-G0 there.
NVOFA MC integration still needs the user's explicit authorisation.
5 Dec: external review of b9907ba (user's other AI). Batch A done (user's go-ahead): Scale/Transform identity skip needs
output size = input size (scale::layout_identity; a same-scale crop was skipped); every multi-pass filter frees its
textures while neutral; denoise core allocates per pass actually run (no histories/metric when temporal is off;
Mix 1 + Normal view: no Output pass - spatial-only V writes the result, program in place without the input copy;
temporal with a frame-format history presents/copies hist_next; RGBA32F history keeps Output); Program Denoise at
neutral settings draws nothing and frees; Temporal returns cur before reading history when g = 0 (mirror too);
Scale skips the anti-ring loads when off; Sharpen loops run -taps..taps (bit-identical). C43 PASS; BA-1..5 NOT RUN.
Open from the review (user's decision): HDR Denoise default 4/6 vs neutral rule; bounded 36-tap Transform mode;
8-bit SDR denoise in encoded values; SDR in HDR Video zeroes negatives. Knee test (Measure/Apply, S 8/8) is the
user's next live check. Baseline stats: both rendering-lag and encoding-lag frames present. Batch B = NVOFA MC with
review changes (half-res flow option, decode-then-interpolate, guide-based selection, fall back to current, chroma veto).
5 Dec: user's 8d563e7 logs: losses only at cuts (Fade 2000 ms); one burst of ~26 frames, steady state clean; encoding
lag tracks rendering lag. Built (user): parking (src/shared/gpu-parking): hidden filters keep textures while DXGI usage
< 80 % of budget, oldest-parked released first (one per 250 ms), all on any failed allocation, 10 s fallback without
DXGI; destroy calls hdrtk::forget before obs_enter_graphics (lock order). RenderWatch logs renders blocking > 20 ms
(exclusive of nested toolkit filters) with VRAM; build hash in the load line (CMake HDRTK_GIT_HASH). PK-1..4 NOT RUN.
5 Dec 21:03: 67c734b3d stopped (no crash report; the uploaded one was 28 Nov) at 108 % of budget, streaming PQ + recording,
BM 1 Denoise + Sharpen active, budget fell 3.26 -> 2.88 GiB at stream start, usage 92-97 % with nothing parked. Parking
v2 (user): checks in a main-rendered callback (inside graphics; no lock held while waiting for graphics), every frame
while parked, limit 65 %, release ALL parked when over; log names the parent source. PK-5 NOT RUN. User advised: service
on 8d563e7, BM 1 Denoise/Sharpen off, no browser on the OBS GPU, HLG unless PQ verified on a lit test.
Effect pre-flight without DXC: glslangValidator -D -S frag -e ENTRY (wrapper for tools/check-effect-hlsl.py).
Windows compile check: python3 -m ziglang c++ -target x86_64-windows-gnu -c FILE -o out.o.
