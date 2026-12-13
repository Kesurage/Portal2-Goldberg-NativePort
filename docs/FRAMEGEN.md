# Frame generation — decision doc ("take any frame gen as long as it works flawless")

The user asked for frame generation that works flawlessly. This doc is the honest
engineering answer: which route actually delivers that on this port, and what the
others cost.

## TL;DR

| Route | Quality | Effort | Stability on THIS port (GLES) | Verdict |
|---|---|---|---|---|
| **lsfg_vk Vulkan layer via GameHub/GameNative** (imports real `Lossless.dll` from Steam app 993090; hooks `vkQueuePresentKHR`) | **Best** — LSFG 3.1 ML flow, no ghosting on pans | Config only (layer + DLL already built by GameNative, MIT) | **Does not see our swapchain at all** (we present via GLES, not Vulkan) unless the game runs through a Zink (GLES→Vulkan) hop | **The flawless option when it applies** — see "Route A" below |
| Engine-native prev/cur blend | Medium — ghosts on fast pans (this is LS-1 style, no motion compensation) | Small engine patch, same site as the FSR1 hook | Works on GLES today | Fallback; ship behind a cvar, default off |
| Android 16 vendor AFI | Device-dependent | None in our tree | Only on panels/drivers that expose it | List only; nothing to port |

## Route A: the GameHub / Lossless Scaling import — when it is actually flawless

`lsfg_vk` (shipped in GameNative: `app/src/main/cpp/lsfg/` +
`jniLibs/arm64-v8a/liblsfg-vk-layer.so` + `VkLayer_LS_frame_generation.json`) is a
**Vulkan implicit layer**. It intercepts `vkQueuePresentKHR` and runs the real
Lossless Scaling frame-generation model (LSFG 3.1 / 3.1P) on the game's swapchain.
GameNative's `LosslessScaling.java` even builds the shader cache from the DLL
(`nativeBuildCache(dllPath, cachePath, preferFp16)`), so the import path is:
install layer manifest where the Vulkan loader discovers it → put `Lossless.dll`
where the layer expects it → set multiplier/flow-scale in `conf.toml`.

**The catch (must be stated plainly):** it is flawless only for games that render
through Vulkan. Our engine presents through GLES (toGL). A Vulkan layer cannot
see a GLES swapchain — that is a hard API boundary, not a config issue. Options:

1. **Rooted device, global injection:** install the layer system-wide (Magisk) and
   run the game through Zink (Mesa's GLES→Vulkan mapping) or a Turnip+Zink stack.
   Then the layer sees a Vulkan swapchain (Zink's) and framegen applies. Cost:
   Zink adds a translation hop — usually a few percent GPU, occasionally worse;
   needs root + per-device tuning. **Flawless when it works; not universal.**
2. **GameHub's pre-built option:** if GameHub already frames the session (it drives
   its own compositor path on some devices), enabling its framegen there is the
   user-side toggle — nothing for us to port. Recommended first try for the user:
   *install GameHub, enable framegen for the session, launch our game through it.*

## Route B: engine-native blend (the port-side fallback)

Keep `_rt_FullFrameFB0` (prev frame) + current frame; on odd vsync ticks present
`blend(prev, cur, 0.5)` via a fullscreen quad — exactly the same hook site as FSR1
(`viewrender.cpp:3438`), so the infra is shared. Paced by `fps_max 2×` display rate.

- No dependencies, works on GLES, ~half-rate extra pass.
- **Honest limit:** without motion compensation, fast camera pans ghost. Portal 2
  is a slow-motion game and portals mask artifacts well, but "flawless" it is not.
- Ship as `r_framegen 1` (default 0), so it is opt-in and cannot degrade the stock
  experience.

## Recommendation

1. **User-side now (zero code):** GameHub pre-built framegen / global lsfg_vk layer
   on a rooted device — this is the real Lossless Scaling DLL import the user asked
   about, already built for Android by GameNative (MIT).
2. **Port-side (this repo, when we build later):** `r_framegen 1` engine blend as
   the always-available fallback, OFF by default, clearly labeled in the options
   as "blend framegen (may ghost on fast pans)". No "flawless" claim in the APK.
3. **Skip** Android-vendor AFI in-tree: it is a device feature, not a port feature.

This repo intentionally does not vendor the lsfg_vk binaries; GameNative already
builds and ships them (MIT), and duplicating a signed layer binary would be worse
than referencing it. See the README credits.
