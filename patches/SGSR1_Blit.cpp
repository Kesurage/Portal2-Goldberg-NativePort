//===== Copyright (c) 2026, Portal2-Goldberg native port project. All rights reserved. ======//
//
// Purpose: SGSR 1 (Snapdragon Game Super Resolution, spatial) adapter for the
//          same viewrender upscale hook as FSR1 (r_upscale_mode 3).
//
//          SGSR1 is Copyright (c) 2026 Qualcomm Innovation Center, Inc. (BSD-3-Clause,
//          see shaders/sgsr2.LICENSE which covers the SGSR1 v1 shader in the same
//          official package). The core (SgsrYuvH, half-precision YUV edge detection)
//          is kept as a translation target; the constants packing below is a direct
//          translation of official SgsrCon().
//
//          Why SGSR1 alongside FSR1: it was designed for mobile GPUs from the start
//          (half-precision math, YUV-space edge detection, 4-sample kernel). On Mali,
//          where FSR1's 12-tap fp32 kernel can be fill-bound, SGSR1 typically wins.
//          Vendor-neutral: runs on any GLES3 GPU; no Adreno requirement.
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

// r_upscale_mode: 0 = stock bilinear, 1 = FSR1 EASU, 2 = FSR1 EASU+RCAS, 3 = SGSR1
// (declared once in FSRUpscale_Blit.cpp; extern'd here to keep one source of truth)
extern ConVar r_upscale_mode;

// ---------------------------------------------------------------------------
// CPU-side constant packer - direct translation of official Qualcomm SgsrCon()
// (sgsr.hlsl v1, lines 139-165). Two vec4s consumed by the SM3 SGSR pixel shader.
// ---------------------------------------------------------------------------
static void PackSgsrCon( float *con /*8 floats: con0.xyzw + con1.xyzw*/,
						  int nInW, int nInH, int nOutW, int nOutH )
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

	// Viewport pixel position to normalized image space.
	con[4] = 1.0f / flInW;
	con[5] = 1.0f / flInH;
	// con1.zw carries the texture size (SGSR1-specific: FSR1 uses tap offsets there).
	con[6] = flInW;
	con[7] = flInH;
}

// ---------------------------------------------------------------------------
// The SGSR1 blit. Called from RenderUpscaleBlit() when r_upscale_mode == 3.
// Same contract as the FSR path: never switch render paths, stock-blit fallback
// if the material is missing.
// ---------------------------------------------------------------------------
void RenderSGSRBlit( CMatRenderContextPtr &pRenderContext, ITexture *pFullFrameFB1,
					 const Rect_t &downRect, const Rect_t &upRect )
{
	IMaterial *pSgsr = materials->FindMaterial( "sgsr/upscale", TEXTURE_GROUP_POST_PROCESS );
	if ( !pSgsr || IsErrorMaterial( pSgsr ) )
	{
		pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &downRect, &downRect );
		pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &downRect, &upRect );
		return;
	}

	pRenderContext->CopyRenderTargetToTextureEx( pFullFrameFB1, 0, &downRect, &downRect );

	IMaterialVar *pBaseVar = pSgsr->FindVar( "$basetexture", NULL, false );
	IMaterialVar *pSrcW = pSgsr->FindVar( "$srcwidth", NULL, false );
	IMaterialVar *pSrcH = pSgsr->FindVar( "$srcheight", NULL, false );
	IMaterialVar *pDstW = pSgsr->FindVar( "$dstwidth", NULL, false );
	IMaterialVar *pDstH = pSgsr->FindVar( "$dstheight", NULL, false );
	if ( !pBaseVar || !pSrcW || !pSrcH || !pDstW || !pDstH )
	{
		pRenderContext->CopyTextureToRenderTargetEx( 0, pFullFrameFB1, &downRect, &upRect );
		return;
	}

	pBaseVar->SetTexture( pFullFrameFB1 );
	pSrcW->SetIntValue( downRect.width );
	pSrcH->SetIntValue( downRect.height );
	pDstW->SetIntValue( upRect.width );
	pDstH->SetIntValue( upRect.height );

	pRenderContext->PushRenderTargetAndViewport( NULL, upRect.x, upRect.y, upRect.width, upRect.height );
	pRenderContext->DrawScreenSpaceQuad( pSgsr );
	pRenderContext->PopRenderTargetAndViewport();
}
