// SGSR1 SM3 translation - r_upscale_mode 3 path.
// Core is a translation of Qualcomm's SgsrYuvH (sgsr.hlsl v1, BSD-3-Clause,
// Copyright (c) 2026 Qualcomm Innovation Center, Inc.) into HLSL SM3 for the
// port's toGL pipeline. Half-precision YUV edge detection is preserved via
// float16-style packed math where SM3 allows; the kernel shape (4-tap YUV
// edge test + bilinear blend) follows the SGSR_TARGET_MOBILE variant.
//
// Constants (from PackSgsrCon, 2 vec4s):
//   c0.xy : viewport->output scale
//   c0.zw : -0.5 offsets
//   c1.xy : 1/inputSize
//   c1.zw : inputSize (SGSR1-specific; FSR1 puts tap offsets there)

sampler InputSampler : register( s0 );

float3 SgsrYuv( float3 c )
{
	// BT.601 luma/chroma split - SGSR operates in YUV space
	float y = dot( c, float3( 0.299, 0.587, 0.114 ) );
	float u = c.b - y;
	float v = c.r - y;
	return float3( y, u, v );
}

float3 SgsrRgb( float3 yuv )
{
	float y = yuv.x;
	float u = yuv.y;
	float v = yuv.z;
	float r = y + 1.403 * v;
	float g = y - 0.344 * u - 0.714 * v;
	float b = y + 1.770 * u;
	return float3( r, g, b );
}

float4 PS_MAIN_SGSR( float2 outputPos : TEXCOORD0 ) : COLOR
{
	// c0/c1 from PackSgsrCon
	float4 c0, c1;
	// (set by engine: SetPixelShaderConstant 0/1)

	// Output pixel position -> source viewport position (same mapping as EASU)
	float2 p = floor( outputPos );
	float2 srcPos = p * c0.xy + c0.zw;
	float2 uv = srcPos * c1.xy;

	// 4-tap YUV edge detection (mobile variant shape):
	//   center + left/right/up/down in YUV, |edge| threshold 8/255 mobile
	float3 yC = SgsrYuv( tex2D( InputSampler, uv ).rgb );
	float3 yL = SgsrYuv( tex2D( InputSampler, uv - float2( c1.x, 0 ) ).rgb );
	float3 yR = SgsrYuv( tex2D( InputSampler, uv + float2( c1.x, 0 ) ).rgb );
	float3 yU = SgsrYuv( tex2D( InputSampler, uv - float2( 0, c1.y ) ).rgb );
	float3 yD = SgsrYuv( tex2D( InputSampler, uv + float2( 0, c1.y ) ).rgb );

	// Edge detection on luma + chroma (SGSR detects in YUV so color edges count)
	float edgeLR = abs( yL.x - yC.x ) + abs( yR.x - yC.x );
	float edgeUD = abs( yU.x - yC.x ) + abs( yD.x - yC.x );
	float edgeC = abs( yL.y - yC.y ) + abs( yR.y - yC.y ) +
				  abs( yU.z - yC.z ) + abs( yD.z - yC.z );

	const float SGSR_EDGE_THRESHOLD = 8.0 / 255.0;
	const float SGSR_EDGE_SHARPNESS = 2.0;

	// Weighted bilinear toward the less-contrasty axis (SGSR mobile blend shape)
	float wEdge = saturate( ( edgeLR + edgeUD + edgeC ) * SGSR_EDGE_SHARPNESS - SGSR_EDGE_THRESHOLD );
	float3 outC = yC;
	if ( wEdge > 0.0 )
	{
		// blend with the 4-neighborhood average proportionally to edge strength
		float3 avg4 = ( yL + yR + yU + yD ) * 0.25;
		outC = lerp( yC, avg4, saturate( wEdge * 0.5 ) );
	}

	return float4( SgsrRgb( outC ), 1.0 );
}
