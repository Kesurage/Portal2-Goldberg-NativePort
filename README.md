# Portal 2:GO engine native patches (Portal 2 Goldberg mobile port)

Clean, ready-to-build native patch set for the Portal 2 Android port:
upscaling (FSR1 shipped; SGSR1/SGSR2 staged), frame-generation plan, and the
player-model visibility fix that avoids the gb4 crash.

Base upstreams (same credits as the port dev):
- Engine: https://github.com/CSGOPorts/p2go_src
- Engine base: https://github.com/EpicSentry/P2ASW
- Launcher / lsfg_vk framegen lineage: https://github.com/utkarshdalal/GameNative

Third-party licenses: see `shaders/ffx_fsr1.LICENSE.txt` (AMD FSR1, MIT) and
`shaders/sgsr2.LICENSE` (Qualcomm SGSR, BSD-3-Clause).

## Contents

| path | what it is |
|---|---|
| `patches/FSRUpscale.cpp` | Source stdshader (EASU + RCAS) following the `Downsample.cpp` pattern |
| `patches/FSRUpscale_Blit.cpp` | `RenderUpscaleBlit()` hook + CPU-side `FsrEasuCon`/`FsrRcasCon` packers + exact call-site diff for viewrender.cpp:3438 |
| `patches/SGSR1_Blit.cpp` | **NEW:** SGSR1 blit for `r_upscale_mode 3` + `PackSgsrCon()` (exact translation of official `SgsrCon`) |
| `shaders/fsr1_easu_rcas.hlsl` | SM3 HLSL translation of FSR1 (12-tap reference form; SM3 has no gather4) |
| `shaders/sgsr1_sm3.hlsl` | **NEW:** SM3 translation of SGSR1 `SgsrYuvH` (half-precision YUV 4-tap; Mali's best option) |
| `shaders/ffx_fsr1.h` | Official AMD header, kept verbatim as translation reference |
| `shaders/sgsr1.hlsl` | Official Qualcomm SGSR1 (spatial) |
| `shaders/sgsr2_*.hlsl` | Official Qualcomm SGSR2 (temporal; needs motion vectors — see plan) |
| `shaders/materials/fsr/*.vmt` | Engine materials bound by the hook |
| `shaders/materials/sgsr/upscale.vmt` | **NEW:** SGSR1 material |
| `docs/NATIVE_PORT_PLAN.md` | The full plan: model-fix cvar table + native fallback, FSR/SGSR integration + GPU matrix, frame-gen |
| `docs/FRAMEGEN.md` | **NEW:** frame-gen decision doc — lsfg_vk/GameHub (flawless when it applies) vs engine blend (fallback), honest limits |

## Quick start (when building later)

1. Apply `RenderUpscaleBlit` at the viewrender call site (diff documented in the file);
   add the SGSR1 dispatch for mode 3 (see `SGSR1_Blit.cpp`).
2. Add `FSRUpscale.cpp` (+ a `SGSR1` stdshader for `sgsr/upscale`) to the stdshaders
   .vpc; compile the PS entry points through the existing fxc→dx9asmtogl step.
3. Ship `materials/fsr/*.vmt` + `materials/sgsr/upscale.vmt` with the game data.
4. Launch argv: `+mat_viewportscale 0.75 +r_upscale_mode 1` (2 = +RCAS, 3 = SGSR1 —
   prefer 3 on Mali, 1/2 on Adreno; matrix in NATIVE_PORT_PLAN.md).

Model fix today (no native build needed) — the gb6 APK argv set:
`+r_PortalTestEnts 0 +r_portal_use_pvs_optimization 0 +r_portal_use_complex_frustums 0 +r_portal_fastpath_max_ghost_recursion 4 +r_portalscissor 0`
(scissor is the gb6 addition: it gates `SetScissorRect` around portal-view draws
inside the fastpath; ships at 1 in this port, upstream defaults 0)
**Never** ship `+r_portal_fastpath 0` — it switches to the legacy stencil path and
crashes this GLES port (that was gb4).
