//===== Copyright (c) 2026, Portal2-Goldberg native port project. All rights reserved. ======//
//
// Purpose: FSR 1 (FidelityFX Super Resolution, spatial) EASU/RCAS post-process shader for
//          the Source 2013 / toGL GLES pipeline. Replaces the bilinear
//          CopyTextureToRenderTargetEx upscale when r_upscale_mode >= 1.
//
//          AMD FSR 1 code (FsrEasuH / FsrRcasH) is Copyright (c) 2021 Advanced Micro
//          Devices, Inc. - MIT license (see shaders/ffx_fsr1.LICENSE.txt). It is
//          translated from the official GLSL macro header (ffx-fsr/ffx_fsr1.h,
//          v1.20210629) into HLSL SM3 so dx9asmtogl can compile it to GLSL for GLES.
//
// $NoKeywords: $
//===========================================================================//

#include "BaseVSShader.h"
#include "convar.h"

// NOTE: This has to be the last file included!
#include "tier0/memdbgon.h"

// FSR1 EASU/RCAS translated to HLSL (see shaders/fsr1_easu_rcas.hlsl for the
// translation source). Two pixel shader entry points:
//   FSRUpscale_EASU   - 12-tap directional edge-adaptive upscale
//   FSRUpscale_RCAS   - optional sharpening pass (r_upscale_sharp >= 0.1 enables)
#include "FSRUpscale_easu_ps20.inc"
#include "FSRUpscale_rcas_ps20.inc"
#include "FSRUpscale_vs20.inc"

static ConVar r_upscale_mode( "r_upscale_mode", "0", FCVAR_ARCHIVE,
	"Viewport upscale filter: 0 = bilinear (engine blit), 1 = FSR1 EASU, 2 = FSR1 EASU+RCAS" );
static ConVar r_upscale_sharp( "r_upscale_sharp", "0.2", FCVAR_ARCHIVE,
	"FSR1 RCAS sharpening amount (0..1, engine clamp 0..0.33); only with r_upscale_mode 2" );

BEGIN_VS_SHADER_FLAGS( FSRUpscale, "Help for FSRUpscale", SHADER_NOT_EDITABLE )
	BEGIN_SHADER_PARAMS
		SHADER_PARAM( UPSCALESTEP, SHADER_PARAM_TYPE_INTEGER, "0", "0 = EASU (upscale), 1 = RCAS (sharpen)" )
		SHADER_PARAM( SRCWIDTH,    SHADER_PARAM_TYPE_INTEGER, "0", "source (rendered) viewport width" )
		SHADER_PARAM( SRCHEIGHT,   SHADER_PARAM_TYPE_INTEGER, "0", "source (rendered) viewport height" )
		SHADER_PARAM( DSTWIDTH,    SHADER_PARAM_TYPE_INTEGER, "0", "destination (screen) width" )
		SHADER_PARAM( DSTHEIGHT,   SHADER_PARAM_TYPE_INTEGER, "0", "destination (screen) height" )
		SHADER_PARAM( RCASSHARP,   SHADER_PARAM_TYPE_FLOAT, "0.2", "RCAS sharpening 0..1" )
	END_SHADER_PARAMS

	SHADER_INIT
	{
		LoadTexture( BASETEXTURE );
	}

	SHADER_FALLBACK
	{
		// FSR needs SM3 (or better); fall back to the engine bilinear blit otherwise.
		return 0;
	}

	SHADER_DRAW
	{
		SHADOW_STATE
		{
			pShaderShadow->EnableDepthWrites( false );
			pShaderShadow->EnableAlphaWrites( false );

			pShaderShadow->EnableTexture( SHADER_SAMPLER0, true );

			int fmt = VERTEX_POSITION;
			pShaderShadow->VertexShaderVertexFormat( fmt, 1, 0, 0 );

			// fullscreen quad, rect-driven, same vertex shader as Downsample
			pShaderShadow->SetVertexShader( "FSRUpscale_vs20", 0 );

			bool bRcasPass = ( params[UPSCALESTEP]->GetIntValue() == 1 );
			if ( bRcasPass )
			{
				DECLARE_STATIC_PIXEL_SHADER( fsrupscale_rcas_ps20 );
				SET_STATIC_PIXEL_SHADER( fsrupscale_rcas_ps20 );
			}
			else
			{
				DECLARE_STATIC_PIXEL_SHADER( fsrupscale_easu_ps20 );
				SET_STATIC_PIXEL_SHADER( fsrupscale_easu_ps20 );
			}
		}

		DYNAMIC_STATE
		{
			BindTexture( SHADER_SAMPLER0, TEXTURE_BINDFLAGS_NONE, BASETEXTURE, -1 );

			// The CPU-side constant packers live in FSRUpscale_Blit.cpp; the engine
			// writes their results through SetPixelShaderConstant each frame. Here we
			// only forward the sizes/sharpness the packers need via material vars that
			// the material proxy (or the blit hook) already set.
			int nSrcW = params[SRCWIDTH]->GetIntValue();
			int nSrcH = params[SRCHEIGHT]->GetIntValue();
			int nDstW = params[DSTWIDTH]->GetIntValue();
			int nDstH = params[DSTHEIGHT]->GetIntValue();
			float flSharp = params[RCASSHARP]->GetFloatValue();

			// PackFsrEasuCon output (16 floats) re-packed into the two vec4s the SM3
			// shader consumes (c0..c3). See FSRUpscale_Blit.cpp::PackFsrEasuCon.
			float flInW = ( float )nSrcW;
			float flInH = ( float )nSrcH;
			float flOutW = ( float )nDstW;
			float flOutH = ( float )nDstH;

			float vC0[4] = { flInW / flOutW, flInH / flOutH,
							 0.5f * flInW / flOutW - 0.5f, 0.5f * flInH / flOutH - 0.5f };
			float vC1[4] = { 1.0f / flInW, 1.0f / flInH, 1.0f / flInW, -1.0f / flInH };
			float vC2[4] = { -1.0f / flInW, 2.0f / flInH, 1.0f / flInW, 2.0f / flInH };
			float vC3[4] = { 0.0f, 4.0f / flInH, 0.0f, 0.0f };

			bool bRcasPass = ( params[UPSCALESTEP]->GetIntValue() == 1 );
			if ( bRcasPass )
			{
				// RCAS: single constant, FsrRcasCon -> c4 = exp2(-sharpness)
				float s = exp2f( -flSharp );
				float vC4[4] = { s, s, 0.0f, 0.0f };
				pShaderAPI->SetPixelShaderConstant( 4, vC4, 1 );
			}
			else
			{
				pShaderAPI->SetPixelShaderConstant( 0, vC0, 1 );
				pShaderAPI->SetPixelShaderConstant( 1, vC1, 1 );
				pShaderAPI->SetPixelShaderConstant( 2, vC2, 1 );
				pShaderAPI->SetPixelShaderConstant( 3, vC3, 1 );
			}
		}

		Draw();
	}
END_SHADER
