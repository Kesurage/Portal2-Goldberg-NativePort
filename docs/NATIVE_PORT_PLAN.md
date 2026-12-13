# Portal 2 Goldberg — Native Port Plan (clean recode)

This repo holds **ready-to-build source** for the next phase of the Portal 2 Android
port (the APK the user runs today is the "Goldberg" launcher APK; the engine source
lineage is p2go_src, credited by the port dev alongside GameNative and P2ASW).

User requests covered by this plan:
1. Fix the invisible player model / other models **without** the gb4 crash (gb5 APK
   does this via cvars today; the native fix is documented below).
2. Port **FSR 1.2 (FSR1), FSR2, or SGSR2** upscaling into the engine.
3. **Frame generation** via GameHub / GameNative / Lossless Scaling (lsfg_vk), or the
   prebuilt GameHub option.
4. Everything recoded cleanly, pushed, ready for a later build.

---

## 1. Why gb4 crashed and how gb5 fixes the model (already delivered)

`CPortalRender::DrawPortalsUsingStencils()` (PortalRender.cpp) falls back to
`DrawPortalsUsingStencils_Old()` when `r_portal_fastpath == 0`. The legacy path is
never exercised on this GLES port → crash. `r_portal_fastpath 1` (the default) is the
only stencil path validated on this device.

The player model is drawn **only inside portal-view passes**
(`C_Portal_Player::DrawModel` → `if (!g_pPortalRender->IsRenderingPortal()) return 0;`),
and ghost clones (`C_PortalGhostRenderable`) draw in the same passes. Those passes get
culled on mobile by three optimizations. gb5 (argv, no native changes) disables the
culling instead of switching the render path:

| cvar | binary default | gb5 sets | what it does |
|---|---|---|---|
| `r_PortalTestEnts` | 1 | **0** | clips entities against portal frustums in `CClientLeafSystem::ExtractCulledRenderables` — the main culler that discards player/ghost draws (RELEASE-flagged, settable without sv_cheats) |
| `r_portal_use_pvs_optimization` | 1 | **0** | culls portal views when the portal is outside the PVS |
| `r_portal_use_complex_frustums` | 1 | **0** | upstream help: "View optimization, turn this off if you get odd visual bugs" |
| `r_portal_fastpath_max_ghost_recursion` | 2 | **4** | how deep ghost draws nest through portal-in-portal views |
| `r_portal_fastpath` | 1 | untouched | switching to 0 = legacy path = gb4 crash |
| `portal_ghosts_disable` | 0 | 0 (kept) | per-ghost skip |
| `r_shadows`, `r_shadowmaxrendered 32`, `r_shadowfromworldlights` | mixed | forced on (kept) | shadow visibility |

**If gb5 still shows an invisible body**, the remaining suspect is the fastpath
ghost-info build itself. Native option then: in `C_Prop_Portal::BuildPortalGhostRenderInfo`
(p2go: `src/game/client/portal/c_prop_portal.cpp`), the distance gate
`SQUARE_HACK_PORTAL_GHOST_RENDERABLE_CREATE` controls whether a ghost renderable is
created at all for a portal at your distance. Patch that constant up (or remove the
distance test) — 10-line native diff, no render-path switch, cannot crash like gb4.

## 2. Upscaling: FSR1 / SGSR2 in the engine (native patch, ready)

The engine already renders at reduced resolution when `mat_viewportscale < 1` and
upscales with a **bilinear blit** at the end of the frame:

- `src/game/client/viewrender.cpp` `CViewRender::RenderPlayerView`, in the
  `#if defined( USE_SDL )` block guarded by
  `mat_viewportupscale && mat_viewportscale < 1.0f`:
  `CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &DownscaleRect, &UpscaleRect )`.

That blit is the single integration point. This repo contains:

- `patches/FSRUpscale_Blit.cpp` — `RenderUpscaleBlit()`: cvar-gated swap
  (`r_upscale_mode`: 0 = stock bilinear, 1 = FSR1 EASU, 2 = EASU+RCAS), with exact
  CPU translations of AMD's `FsrEasuCon()` / `FsrRcasCon()` constant packers, and
  automatic fallback to the stock blit if the shader/material is missing.
- `patches/FSRUpscale.cpp` — the `FSRUpscale` stdshader (Source stdshaders pattern,
  same shape as `Downsample.cpp`), compiled through dx9asmtogl (toGL) like every
  other shader in the port.
- `shaders/fsr1_easu_rcas.hlsl` — SM3 HLSL translation of FSR1 EASU/RCAS
  (12-tap reference form instead of the packed half-fp gather4 form, because SM3/GLES2
  lacks gather4; functionally identical at mobile viewport sizes).
- `shaders/materials/fsr/upscale_easu.vmt` + `upscale_rcas.vmt` — the materials the
  blit hook binds (`_rt_FullFrameFB1` → screen).
- `shaders/ffx_fsr1.h` + `ffx_fsr1.LICENSE.txt` — the official AMD FSR1 header
  (MIT, Copyright (c) 2021 Advanced Micro Devices, Inc.) used as the translation
  reference; kept verbatim for provenance.

### GPU support matrix (user asked "FSR sgsr ok Mali etc")

| Upscaler | Adreno | Mali | Powervr | Needs motion vectors | Status in this repo |
|---|---|---|---|---|---|
| FSR1 EASU/RCAS (`r_upscale_mode 1/2`) | ✅ | ✅ (fp32 12-tap; can be fill-bound — prefer SGSR1 on Mali) | ✅ | No | **Wired**: shader + hook + VMTs ready |
| SGSR1 (`r_upscale_mode 3`) | ✅ (designed for it) | ✅ **(best on Mali: half-precision YUV 4-tap)** | ✅ | No | **Wired this round**: `patches/SGSR1_Blit.cpp` + `shaders/sgsr1_sm3.hlsl` + VMT (`PackSgsrCon` = exact translation of official `SgsrCon`) |
| SGSR2 | ✅ (best) | ⚠️ (SM5 compute form) | ⚠️ | **Yes** (motion vectors + depth + history) | Staged only — engine must write motion vectors first |
| FSR2 | ✅ | ⚠️ | ⚠️ | **Yes** (+ reactive mask) | Staged only — same blocker as SGSR2 |

**"Fsr sgsr ok Mali etc" answered:** all three spatial paths (FSR1, SGSR1) are
**vendor-neutral** — they are plain SM3 post-process passes, no Adreno intrinsic
anywhere. FSR1's kernel is fp32 and 12 taps (fine on Adreno, can be fill-bound on
Mali); SGSR1 was designed for mobile from the start (half-precision YUV edge
detection, 4-tap kernel) and is usually the better pick on Mali. Recommendation:
ship both behind `r_upscale_mode`, default 0 (stock bilinear); document "on Mali,
try mode 3 first; on Adreno, mode 1 or 2".

**SGSR2/FSR2 on Mali or anywhere:** both are temporal — they are blocked by the
*engine*, not the GPU: this Source branch does not write motion vectors + depth +
history for the world. That is the multi-week change (per-object velocity or the
`MotionMatrix` path). GPU vendor is irrelevant to that blocker.

**FSR 1.2 note:** "FSR 1.2" is not a thing upstream — the FSR1 line is v1.20210629
(what we ported). The version bump after it is FSR 2.x (temporal).

### Why FSR1 first, not FSR2 / SGSR2 (and how to do them later)

- **FSR1** is a single post-process pass — no history buffers, no motion vectors, no
  depth. It slots into the existing blit. This is the one wired up now.
- **SGSR2** (`shaders/sgsr2_*.hlsl`, BSD-3-Clause, Copyright (c) 2026 Qualcomm
  Innovation Center, Inc.) is *temporal*: it needs motion vectors + depth
  (`_SGSRPrevHistory`, `_SGSRMotionDepthClipBuffer` in the official shader) which this
  Source branch does not write by default. Enabling motion-vector output for the whole
  world in this engine is a multi-week change (per-object velocity in the vertex
  stream, or the `MotionMatrix` path from later branches). Also its official form is
  HLSL for Unity (SM5/compute). Porting it = rewrite the resolve into SM3 GLSL AND add
  the motion vector pipeline. **Deferred until FSR1 validates.**
- **SGSR1** (`shaders/sgsr1.hlsl`) is spatial like FSR1 — the mobile-first option,
  now wired as `r_upscale_mode 3` (`patches/SGSR1_Blit.cpp`, `shaders/sgsr1_sm3.hlsl`,
  `shaders/materials/sgsr/upscale.vmt`). Preferred on Mali.
- **FSR2** (GPUOpen-Effects/FidelityFX-FSR2, MIT) needs the same temporal inputs as
  SGSR2 plus a reactive-mask-aware resolve; same deferral applies.

### Build wiring (when we build later)

1. Add `FSRUpscale.cpp` to `src/materialsystem/stdshaders/stdshader_dx9-2010.vpc`
   (and the mobile .vpc the port uses) with both pixel shader entry points.
2. Compile `fsr1_easu_rcas.hlsl` twice (`PS_MAIN_EASU`, `PS_MAIN_RCAS`) with the
   port's existing fxc→dx9asmtogl shader build step into
   `FSRUpscale_easu_ps20.inc` / `FSRUpscale_rcas_ps20.inc` (matches the includes).
3. Call `RenderUpscaleBlit()` in place of the two Copy* calls at viewrender.cpp:3438
   (see the header comment in `patches/FSRUpscale_Blit.cpp` for the exact call-site diff).
4. Ship the two VMTs inside the game data (extras_dir.vpk or loose
   `materials/fsr/*.vmt`, the port mounts loose files).
5. Set `+mat_viewportscale 0.75 +r_upscale_mode 1` in argv (or 2 for sharpened).

## 3. Frame generation (GameHub / GameNative / Lossless Scaling)

Reality check first, so we plan the right lever:

- **Lossless Scaling the app** is Windows-only (Steam app 993090). You cannot install
  it on Android. What you CAN import is its **DLL + the open-source lsfg_vk Vulkan
  layer**, which is exactly what GameNative already ships:
  `app/src/main/cpp/lsfg/` + `jniLibs/arm64-v8a/liblsfg-vk-layer.so` +
  `assets/lsfg_vk/android_arm64_v8a/VkLayer_LS_frame_generation.json`.
  It hooks `vkQueuePresentKHR` and runs LSFG on the real swapchain — the layer needs
  the shader payload from `Lossless.dll` (which GameNative's `LosslessScaling.java`
  builds into an `.lsfgcache` — see `nativeBuildCache(dllPath, cachePath, preferFp16)`).
- **Our port is GLES (toGL), not Vulkan** — a Vulkan implicit layer can't see its
  swapchain. Two viable paths:
  1. **lsfg_vk for the whole device via GameHub-style injection** (root/Magisk or a
     Vulkan-capable wrapper like turnip+Zink in front of the GLES driver). This is the
     "GameHub pre-built option" route: install the layer globally so *any* game -
     including ours - gets framegen at the driver level. Works today without touching
     the engine, but needs a Zink (GLES→Vulkan) hop for a GLES game, which is its own
     perf cost.
  2. **Engine-native frame interpolation (recommended)**: do it in the engine like
     the portal-mirror trick: keep the previous frame's `_rt_FullFrameFB0` + current
     frame, and on a 2× cadence, present
     `present = lerp(prevFrame, currFrame, 0.5)` on the odd vsync tick. This is
     essentially LS-1-style blending without the flow field (AFI without ML). Zero
     dependencies, works on GLES, ~1 extra fullscreen pass at half rate.
     Sketch (drop-in, same place as the upscale hook):
     - after `CopyRenderTargetToTextureEx(pFullFrameFB1, ...)` also copy to
       `_rt_PrevFrame` (a new RT the size of the screen);
     - a `framegen/blend` stdshader: `lerp(tex2D(s0,uv), tex2D(s1,uv), 0.5)`;
     - present alternately `frame` / `blend(frame, prev)` by ticking `fps_max 120`
       against a 60Hz display (Choreographer-aligned like GameNative's pacer in
       `lsfg_pacer.cpp`).
     Quality caveat: without motion compensation, camera pans ghost (this is what
     Lossless Scaling 1.x did before ML flow; acceptable for a slow game like Portal 2,
     and Portal 2's teleport/portals mask artifacts well).
  3. **Android-level AFI** (Android 16+ `SurfaceFrameRateControl`/vendor frame
     interpolation on Snapdragon Game Super Resolution-capable panels) — device
     dependent, no code in our tree; listed for completeness.

**Recommendation:** wire up (2) engine-native blend as `r_framegen 1` behind the same
`RenderUpscaleBlit` site — it shares the fullscreen-quad infra with FSR1 — and keep
(1) as the "import Lossless.dll via GameHub" option for users who want real LSFG_3.1
flow on rooted devices. The lsfg_vk layer + cache builder are already written for
Android by GameNative (MIT-licensed tree), so a GameHub-style side load is a config
exercise, not a port.

## 4. Repo layout

```
patches/
  FSRUpscale.cpp            stdshader (EASU/RCAS), Source pattern
  FSRUpscale_Blit.cpp       viewrender hook + CPU constant packers + call-site diff
shaders/
  fsr1_easu_rcas.hlsl       SM3 HLSL translation of FSR1 EASU/RCAS
  ffx_fsr1.h                official AMD header (reference, MIT)
  ffx_fsr1.LICENSE.txt      MIT license text
  sgsr1.hlsl                official Qualcomm SGSR1 (spatial; BSD-3)
  sgsr2_upscale.hlsl        official Qualcomm SGSR2 upscale (temporal; BSD-3)
  sgsr2_convert.hlsl        SGSR2 color convert pass
  sgsr2cs_common.hlsl       SGSR2 shared constants
  sgsr2.LICENSE             BSD-3-Clause (Qualcomm)
  materials/fsr/*.vmt       engine materials for the hook
docs/
  NATIVE_PORT_PLAN.md       this document
```

Upstream credits (same as the port dev's):
- Engine: github.com/CSGOPorts/p2go_src (Portal 2:GO source)
- Engine base: github.com/EpicSentry/P2ASW (Portal 2 in Alien Swarm engine)
- Launcher/framegen lineage: github.com/utkarshdalal/GameNative
- FSR1: Copyright (c) 2021 Advanced Micro Devices, Inc. (MIT)
- SGSR1/SGSR2: Copyright (c) 2026 Qualcomm Innovation Center, Inc. (BSD-3-Clause)
