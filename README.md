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
| `shaders/fsr1_easu_rcas.hlsl` | SM3 HLSL translation of FSR1 (12-tap reference form; SM3 has no gather4) |
| `shaders/ffx_fsr1.h` | Official AMD header, kept verbatim as translation reference |
| `shaders/sgsr1.hlsl` | Official Qualcomm SGSR1 (spatial) — future `r_upscale_mode 3` |
| `shaders/sgsr2_*.hlsl` | Official Qualcomm SGSR2 (temporal; needs motion vectors — see plan) |
| `shaders/materials/fsr/*.vmt` | Engine materials bound by the hook |
| `docs/NATIVE_PORT_PLAN.md` | The full plan: model-fix cvar table + native fallback, FSR/SGSR integration, frame-gen (engine blend vs lsfg_vk/GameHub) |

## Quick start (when building later)

1. Apply `RenderUpscaleBlit` at the viewrender call site (diff documented in the file).
2. Add `FSRUpscale.cpp` to the stdshaders .vpc; compile both PS entry points through
   the existing fxc→dx9asmtogl step.
3. Ship `materials/fsr/*.vmt` with the game data.
4. Launch argv: `+mat_viewportscale 0.75 +r_upscale_mode 1` (2 = with RCAS sharpening).

Model fix today (no native build needed) — the gb5 APK argv set:
`+r_PortalTestEnts 0 +r_portal_use_pvs_optimization 0 +r_portal_use_complex_frustums 0 +r_portal_fastpath_max_ghost_recursion 4`
**Never** ship `+r_portal_fastpath 0` — it switches to the legacy stencil path and
crashes this GLES port (that was gb4).
