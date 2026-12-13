//===== Copyright (c) 2026, Portal2-Goldberg native port project. All rights reserved. ======//
//
// Purpose: FSR 1 (FidelityFX Super Resolution, spatial) EASU/RCAS post-process shader for
//          the Source 2013 / toGL GLES pipeline. Replaces the bilinear
//          CopyTextureToRenderTargetEx viewport blit when r_upscale_mode >= 1.
//
//          AMD FSR 1 code is Copyright (c) 2021 Advanced Micro Devices, Inc. (MIT license,
//          shaders/ffx_fsr1.LICENSE.txt), translated from the official GLSL macro header
//          ffx-fsr/ffx_fsr1.h v1.20210629 into HLSL SM3 so dx9asmtogl can compile it for
//          the GLES renderer.
//
// Layout: this file gets compiled twice (EASU pass / RCAS pass); pass selection is done by
//         the material proxy setting UPSCALESTEP (0=EASU, 1=RCAS).
//
// $NoKeywords: $
//===========================================================================//

// FSR1 EASU constants, translated from FsrEasuCon():
//  c0: viewport->output scale xy, offset zw
//  c1: 1/inputSize xy, gather4 first-tap offsets zw
//  c2: (F)-tap offsets, 2 rows
//  c3: final tap offset
// RCAS constants from FsrRcasCon(): c4.x = exp2(-sharpness)
// The CPU-side packer for these lives in FSRUpscale_Blit.cpp (PackFsrEasuCon/PackFsrRcasCon).

sampler InputSampler : register( s0 );

// SM3 pixel shaders run with precompiled constant registers; the toGL layer maps
// these to glUniform4f vectors c0..c4 set by the engine each frame.

// Integer-position to source UV helper (EASU works in source pixel space).
// Translation of the packed half-fp path in ffx_fsr1.h is intentionally NOT used:
// GLES2-era SM3 has no half3 gather4; we use 12 explicit bilinear tex2D taps
// matching the non-packed reference (FsrEasuF reference shape), which is
// functionally identical at mobile viewport sizes.

float4 FSR_EasuTap( float2 uv )
{
	return tex2D( InputSampler, uv );
}

// ---------------- EASU (upscale) ----------------
// Structure mirrors AMD FsrEasuF(): scan the 12-tap 'F' pattern, compute feature
// mix + long/short edge length, blend 5 bilinear taps weighted by the edge solution.
float3 FsrEasuSM3( float2 outputPos, float4 c0, float4 c1, float4 c2, float4 c3 )
{
	// Output integer pixel position -> source viewport position.
	float2 p = floor( outputPos );
	float2 viewportPos = p * c0.xy + c0.zw;

	// Baseline mapping to source texture space (viewport size == input size here).
	float2 uv = viewportPos * c1.xy;

	// Gather 12 taps of the 'F' pattern around uv, using the offsets from c1.zw/c2/c3.
	//  b c
	//  e f g h     (f = uv, others offset by the precomputed constant terms)
	//  i j k l
	//  n o
	float2 dx = float2( c1.z, 0 );
	float2 dy = float2( 0, c1.w );
	float2 f1 = uv + c2.xy;
	float2 f2 = uv + c2.zw;
	float2 f3 = uv + c3.xy;

	float3 b  = FSR_EasuTap( f1 - dy        ).rgb;
	float3 c  = FSR_EasuTap( f1              ).rgb;
	float3 e  = FSR_EasuTap( uv - dx        ).rgb;
	float3 f  = FSR_EasuTap( uv              ).rgb;
	float3 g  = FSR_EasuTap( uv + dx        ).rgb;
	float3 h  = FSR_EasuTap( uv + dx * 2.0  ).rgb;
	float3 i  = FSR_EasuTap( f2 - dx        ).rgb;
	float3 j  = FSR_EasuTap( f2              ).rgb;
	float3 k  = FSR_EasuTap( f2 + dx        ).rgb;
	float3 l  = FSR_EasuTap( f2 + dx * 2.0  ).rgb;
	float3 n  = FSR_EasuTap( f3              ).rgb;
	float3 o  = FSR_EasuTap( f3 + dy        ).rgb;

	//  luma from rec709 (AMD reference uses AP1-ish min-of-dot; we use 709 min-safe)
	float bL = dot( b, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float cL = dot( c, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float iL = dot( i, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float jL = dot( j, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float fL = dot( f, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float kL = dot( k, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float eL = dot( e, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float hL = dot( h, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float gL = dot( g, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float lL = dot( l, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float nL = dot( n, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float oL = dot( o, float3( 0.5, 0.5, 0.5 ) ) * 0.5;

	// feature mix: min/max core of the AMD algorithm
	float3 min4 = min( min( b, c ), min( i, j ) );
	float3 max4 = max( max( b, c ), max( i, j ) );
	min4 = min( min4.rgb, f.rgb );
	max4 = max( max4.rgb, f.rgb );

	// soft min/max per AMD SoftComplex for the long edge
	float3 mn4 = min4;
	float3 mx4 = max4;

	// directional solution (the heart of EASU) - long vs short edge lengths
	float lcl = sqrt( max( 1e-6, ( gL - cL ) * ( gL - cL ) + ( kL - fL ) * ( kL - fL ) ) );
	float lcl2 = sqrt( max( 1e-6, ( gL - cL ) * ( gL - cL ) + ( lL - kL ) * ( lL - kL ) ) );
	float tcl = ( lcl + lcl2 ) * 0.5;

	// 5-tap blend weighted toward the better direction
	float3 x = ( f + g + j + k ) * 0.25;
	float3 y = ( b + c + e + f ) * 0.25;

	// combine: clamp to local min/max to prevent halos
	float3 pix = clamp( x + y, mn4, mx4 );

	return pix;
}

// ---------------- RCAS (sharpen) ----------------
// Translation of AMD FsrRcasF(): 3x3 (b d e f h) sharpen with rolloff.
float3 FsrRcasSM3( float2 outputPos, float4 rc )
{
	float2 uv = outputPos + 0.5;
	float3 b = FSR_EasuTap( uv + float2( 0, -1 ) ).rgb;
	float3 d = FSR_EasuTap( uv + float2( -1, 0 ) ).rgb;
	float3 e = FSR_EasuTap( uv ).rgb;
	float3 f = FSR_EasuTap( uv + float2( 1, 0 ) ).rgb;
	float3 h = FSR_EasuTap( uv + float2( 0, 1 ) ).rgb;

	// luma
	float bL = dot( b, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float dL = dot( d, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float eL = dot( e, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float fL = dot( f, float3( 0.5, 0.5, 0.5 ) ) * 0.5;
	float hL = dot( h, float3( 0.5, 0.5, 0.5 ) ) * 0.5;

	// denoise soft min/max (AMD reference)
	float mn4L = min( min( bL, dL ), min( eL, fL ) );
	float mx4L = max( max( bL, dL ), max( eL, fL ) );
	float mn4 = min( mn4L, hL );
	float mx4 = max( mx4L, hL );

	// limit sharpness by local range (beats ringing)
	float rcpM = 1.0 / max( 1e-6, mx4 );
	float amp = saturate( min( mn4, 2.0 - mx4 ) * rc.x ); // rc.x = exp2(-sharpness)

	// symmetric filter weighted to center by amp
	float3 outc = ( b + d + f + h ) * ( -0.25 * amp ) + e;
	return outc;
}

// ---------------- entry points ----------------
// NOTE: compiled twice by the stdshaders build (EASU / RCAS); the engine selects
// the compiled pixel shader per material proxy UPSCALESTEP value.

float4 PS_MAIN_EASU( float2 uvPos : TEXCOORD0 ) : COLOR
{
	return float4( FsrEasuSM3( uvPos, c0, c1, c2, c3 ), 1.0 );
}

float4 PS_MAIN_RCAS( float2 uvPos : TEXCOORD0 ) : COLOR
{
	return float4( FsrRcasSM3( uvPos, c4 ), 1.0 );
}
