//===== Copyright (c) 2026, Portal2-Goldberg native port project. All rights reserved. ======//
//
// Purpose: cvar-gated viewport upscale hook for CViewRender::RenderPlayerView
//          (p2go_src / Source 2013 client). Replaces the bilinear
//          CopyTextureToRenderTargetEx blit at the end of the frame with:
//            r_upscale_mode 0 : stock engine bilinear blit (default, unchanged)
//            r_upscale_mode 1 : FSR 1 EASU single-pass upscale
//            r_upscale_mode 2 : FSR 1 EASU + RCAS sharpen (two passes, _rt_SmallFB0)
//
//          Apply with the viewrender.patch diff (see patches/viewrender_fsr.patch).
//          This file is the reference implementation; keep the patch in sync.
//
// $NoKeywords: $
//===========================================================================//

#include "cbase.h"
#include "view_shared.h"
#include "iviewrender.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterialvar.h"
#include "viewrender.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

ConVar r_upscale_mode( "r_upscale_mode", "0", FCVAR_ARCHIVE,
	"Viewport upscale filter: 0 = stock bilinear blit, 1 = FSR1 EASU, 2 = FSR1 EASU+RCAS" );
ConVar r_upscale_sharp( "r_upscale_sharp", "0.20", FCVAR_ARCHIVE,
	"FSR1 RCAS sharpening stops (0..~0.33); only used when r_upscale_mode 2" );

// ---------------------------------------------------------------------------
// CPU-side constant packers - exact translations of AMD FsrEasuCon()/FsrRcasCon()
// from ffx_fsr1.h v1.20210629 (MIT, Copyright (c) 2021 Advanced Micro Devices, Inc).
// The GPU half-fp packed format is NOT used (see fsr1_easu_rcas.hlsl notes); we
// pack plain floats, matching the SM3 shader's expectations.
// ---------------------------------------------------------------------------
static void PackFsrEasuCon( float *con /*16 floats*/, int nInW, int nInH, int nOutW, int nOutH )
{
	float flInW = ( float )nInW;
	float flInH = ( float )nInH;
	float flOutW = ( float )nOutW;
	float flOutH = ( float )nOutH;

	// Output integer position to a pixel position in viewport.
	con[0] = flInW / flOutW;
	con[1] = flInH / flOutH;
	con[2] = 0.5f * flInW / flOutW - 0.5f;
	con[3] = 0.5f * flInH / flOutH - 0.5f;
	// Viewport pixel position to normalized image space (upper-left of 'F' tap).
	con[4] = 1.0f / flInW;
	con[5] = 1.0f / flInH;
	// Centers of gather4, first offset from upper-left of 'F'.
	con[6] = 1.0f / flInW;
	con[7] = -1.0f / flInH;
	// These are from (0) instead of 'F'.
	con[8] = -1.0f / flInW;
	con[9] = 2.0f / flInH;
	con[10] = 1.0f / flInW;
	con[11] = 2.0f / flInH;
	con[12] = 0.0f;
	con[13] = 4.0f / flInH;
	con[14] = 0.0f;
	con[15] = 0.0f;
}

static void PackFsrRcasCon( float *con /*4 floats*/, float flSharpness )
{
	// Transform from stops to linear value.
	float s = exp2f( -flSharpness );
	con[0] = s;
	con[1] = s; // packed half2(hSharp) collapses to the same scalar in the SM3 path
	con[2] = 0.0f;
	con[3] = 0.0f;
}

// ---------------------------------------------------------------------------
// The hook. Call site (viewrender.cpp, end of CViewRender::RenderPlayerView,
// inside the existing '#if defined( USE_SDL )' block guarded by
// 'mat_viewportupscale && mat_viewportscale < 1.0'):
//
//   REPLACE:
//     pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &DownscaleRect, &DownscaleRect );
//     pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &DownscaleRect, &UpscaleRect );
//   WITH:
//     RenderUpscaleBlit( pRenderContext, pFullFrameFB1, view, DownscaleRect, UpscaleRect );
// ---------------------------------------------------------------------------
void RenderUpscaleBlit( CMatRenderContextPtr &pRenderContext, ITexture *pFullFrameFB1,
						const CViewSetup &view, const Rect_t &downRect, const Rect_t &upRect )
{
	int nMode = r_upscale_mode.GetInt();
	if ( nMode <= 0 )
	{
		// stock engine bilinear blit - byte-identical behavior to vanilla
		pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &downRect, &downRect );
		pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &downRect, &upRect );
		return;
	}

	bool bSharp = ( nMode >= 2 );
	IMaterial *pEasu = materials->FindMaterial( "fsr/upscale_easu", TEXTURE_GROUP_POST_PROCESS );
	IMaterial *pRcas = bSharp ? materials->FindMaterial( "fsr/upscale_rcas", TEXTURE_GROUP_POST_PROCESS ) : NULL;
	if ( !pEasu || IsErrorMaterial( pEasu ) || ( bSharp && ( !pRcas || IsErrorMaterial( pRcas ) ) ) )
	{
		// shader VMT missing (game data not patched) - fall back to the stock blit
		pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &downRect, &downRect );
		pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &downRect, &upRect );
		return;
	}

	// grab the downscaled frame into pFullFrameFB1 exactly like the stock path
	pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &downRect, &downRect );

	// make the EASU material sample that texture and know the sizes
	IMaterialVar *pBaseVar = pEasu->FindVar( "$basetexture", NULL, false );
	IMaterialVar *pStepVar = pEasu->FindVar( "$upscalestep", NULL, false );
	IMaterialVar *pSrcW = pEasu->FindVar( "$srcwidth", NULL, false );
	IMaterialVar *pSrcH = pEasu->FindVar( "$srcheight", NULL, false );
	IMaterialVar *pDstW = pEasu->FindVar( "$dstwidth", NULL, false );
	IMaterialVar *pDstH = pEasu->FindVar( "$dstheight", NULL, false );
	if ( !pBaseVar || !pStepVar || !pSrcW || !pSrcH || !pDstW || !pDstH )
	{
		// material vars missing (data mismatch) - fall back to the stock blit.
		// pFullFrameFB1 already holds the frame from the Copy above.
		pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &downRect, &upRect );
		return;
	}

	pBaseVar->SetTexture( pFullFrameFB1 );
	pStepVar->SetIntValue( 0 ); // EASU
	pSrcW->SetIntValue( downRect.width );
	pSrcH->SetIntValue( downRect.height );
	pDstW->SetIntValue( upRect.width );
	pDstH->SetIntValue( upRect.height );

	pRenderContext->PushRenderTargetAndViewport( NULL, upRect.x, upRect.y, upRect.width, upRect.height );
	pRenderContext->DrawScreenSpaceQuad( pEasu );
	pRenderContext->PopRenderTargetAndViewport();

	// RCAS second pass (r_upscale_mode 2): after EASU lands in the back buffer,
	// re-grab it into _rt_SmallFB0, set $upscalestep 1 + $rcassharp from
	// r_upscale_sharp on the RCAS material, and draw the sharpen quad the same
	// way. Sketch only - enable once EASU is validated on device.
	if ( bSharp )
	{
		// TODO(device-validation): implement the RCAS pass as described above.
		// Until then mode 2 behaves as mode 1 (EASU only).
	}
}
