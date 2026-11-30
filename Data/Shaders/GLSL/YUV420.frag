uniform sampler2D Texture1;
uniform int TextureWidth;
uniform int TextureHeight;

/*
 * Convert 4:2:0 YCbCr to RGB.
 *
 * This is used by MovieTexture_Generic.  The planes are packed into an RGBA
 * texture, four 8-bit samples per texel: every pair of luma rows is followed
 * by one row of interleaved Cb/Cr samples, so a width x height frame is
 * width/4 x height*3/2 texels.  It's drawn 1:1 into a width x height render
 * target, which tells us which output pixel each fragment is.
 *
 * The first texel of the texture's last row, which frames never cover,
 * describes the colors: red set means BT.709 (else BT.601), green set means
 * full range (else limited range).
 */

// Component i (0-3) of v.  Dynamic indexing isn't portable to GLSL ES.
float Component( vec4 v, float i )
{
	return dot( v, vec4(equal(vec4(i), vec4(0.0, 1.0, 2.0, 3.0))) );
}

void main(void)
{
	vec2 size = vec2( float(TextureWidth), float(TextureHeight) );
	vec2 texel = gl_TexCoord[0].xy * size;

	// The output pixel.  Fragment centers land on .5, so floor is exact.
	float x = floor( texel.x * 4.0 );
	float y = floor( texel.y / 1.5 );

	float fPair = floor( y * 0.5 );
	float fLumaRow = fPair * 3.0 + (y - fPair * 2.0);
	float fChromaRow = fPair * 3.0 + 2.0;

	vec4 lumaTexel = texture2D( Texture1, (vec2(floor(x * 0.25), fLumaRow) + 0.5) / size );
	float fLuma = Component( lumaTexel, mod(x, 4.0) );

	float cx = floor( x * 0.5 );
	vec4 chromaTexel = texture2D( Texture1, (vec2(floor(cx * 0.5), fChromaRow) + 0.5) / size );
	vec2 chroma = mod(cx, 2.0) < 0.5 ? chromaTexel.rg : chromaTexel.ba;

	vec4 info = texture2D( Texture1, vec2(0.5, size.y - 0.5) / size );

	vec3 yuv = vec3( fLuma, chroma ) - vec3( 0.0, 128.0/255.0, 128.0/255.0 );
	if( info.g < 0.5 )
	{
		// Limited range: luma 16-235, chroma 16-240.
		yuv.x = (yuv.x - 16.0/255.0) * (255.0/219.0);
		yuv.yz *= 255.0/224.0;
	}

	// Cr->R, Cb->G, Cr->G, Cb->B
	vec4 k = info.r > 0.5 ?
		vec4( 1.5748, 0.187324, 0.468124, 1.8556 ) :	// BT.709
		vec4( 1.402, 0.344136, 0.714136, 1.772 );	// BT.601

	vec3 rgb = vec3(
		yuv.x + k.x * yuv.z,
		yuv.x - k.y * yuv.y - k.z * yuv.z,
		yuv.x + k.w * yuv.y );
	gl_FragColor = vec4( clamp(rgb, 0.0, 1.0), 1.0 );
}

/*
 * (c) 2026 StepMania team
 * All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, and/or sell copies of the Software, and to permit persons to
 * whom the Software is furnished to do so, provided that the above
 * copyright notice(s) and this permission notice appear in all copies of
 * the Software and that both the above copyright notice(s) and this
 * permission notice appear in supporting documentation.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
 * THIRD PARTY RIGHTS. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS
 * INCLUDED IN THIS NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT
 * OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
 * OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */
