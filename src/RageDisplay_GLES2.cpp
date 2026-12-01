#include "global.h"

#include "RageDisplay.h"
#include "RageDisplay_GLES2.h"
#include "RageUtil.h"
#include "RageLog.h"
#include "RageTimer.h"
#include "RageMath.h"
#include "RageTypes.h"
#include "RageUtil.h"
#include "RageSurface.h"
#include "RageTextureManager.h"
#include "DisplaySpec.h"
#include "RageSurfaceUtils.h"

#include "arch/LowLevelWindow/LowLevelWindow.h"

/* Native OpenGL ES builds (SM_NATIVE_GLES2: Android, WITH_GLES2_NATIVE) use
 * the ES headers and GLSL ES.  Otherwise (WITH_GLES2) this runs on a desktop
 * OpenGL 2.1+ context through GLEW, keeping to what ES 2.0 offers. */
#if defined(SM_NATIVE_GLES2)
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#define SM_GLSL_HEADER "#version 100\nprecision highp float;\n"
#define SM_GLSL_DERIVATIVES_HEADER "#version 100\n#extension GL_OES_standard_derivatives : enable\nprecision highp float;\n"
/* Desktop-only names used by the format tables below.  ES2 can't upload
 * these formats; SupportsTextureFormat() rules them out. */
#ifndef GL_COLOR_INDEX
#define GL_COLOR_INDEX 0x1900
#endif
#ifndef GL_COLOR_INDEX8_EXT
#define GL_COLOR_INDEX8_EXT 0x80E5
#endif
#ifndef GL_BGR
#define GL_BGR 0x80E0
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_RGB5
#define GL_RGB5 0x8050
#endif
#ifndef GL_RGB8
#define GL_RGB8 0x8051
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_UNSIGNED_SHORT_1_5_5_5_REV
#define GL_UNSIGNED_SHORT_1_5_5_5_REV 0x8366
#endif
#define glDepthRange glDepthRangef
#else
#include <GL/glew.h>
#define SM_GLSL_HEADER "#version 120\n#define lowp\n#define mediump\n#define highp\n"
// Desktop GLSL always has dFdx and friends.
#define SM_GLSL_DERIVATIVES_HEADER SM_GLSL_HEADER
#endif

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#ifdef NO_GL_FLUSH
#define glFlush()
#endif

namespace
{
	RageDisplay::RagePixelFormatDesc
	PIXEL_FORMAT_DESC[NUM_RagePixelFormat] = {
		{
			/* R8G8B8A8 */
			32,
			{ 0xFF000000,
			  0x00FF0000,
			  0x0000FF00,
			  0x000000FF }
		}, {
			/* B8G8R8A8 */
			32,
			{ 0x0000FF00,
			  0x00FF0000,
			  0xFF000000,
			  0x000000FF }
		}, {
			/* R4G4B4A4 */
			16,
			{ 0xF000,
			  0x0F00,
			  0x00F0,
			  0x000F },
		}, {
			/* R5G5B5A1 */
			16,
			{ 0xF800,
			  0x07C0,
			  0x003E,
			  0x0001 },
		}, {
			/* R5G5B5X1 */
			16,
			{ 0xF800,
			  0x07C0,
			  0x003E,
			  0x0000 },
		}, {
			/* R8G8B8 */
			24,
			{ 0xFF0000,
			  0x00FF00,
			  0x0000FF,
			  0x000000 }
		}, {
			/* Paletted */
			8,
			{ 0,0,0,0 } /* N/A */
		}, {
			/* B8G8R8 */
			24,
			{ 0x0000FF,
			  0x00FF00,
			  0xFF0000,
			  0x000000 }
		}, {
			/* A1R5G5B5 */
			16,
			{ 0x7C00,
			  0x03E0,
			  0x001F,
			  0x8000 },
		}, {
			/* X1R5G5B5 */
			16,
			{ 0x7C00,
			  0x03E0,
			  0x001F,
			  0x0000 },
		}
	};

	/* g_GLPixFmtInfo is used for both texture formats and surface formats.
	 * For example, it's fine to ask for a RagePixelFormat_RGB5 texture, but to
	 * supply a surface matching RagePixelFormat_RGB8.  OpenGL will simply
	 * discard the extra bits.
	 *
	 * It's possible for a format to be supported as a texture format but
	 * not as a surface format.  For example, if packed pixels aren't
	 * supported, we can still use GL_RGB5_A1, but we'll have to convert to
	 * a supported surface pixel format first.  It's not ideal, since we'll
	 * convert to RGBA8 and OGL will convert back, but it works fine.
	 */
	struct GLPixFmtInfo_t {
		GLenum internalfmt; /* target format */
		GLenum format; /* target format */
		GLenum type; /* data format */
	} const g_GLPixFmtInfo[NUM_RagePixelFormat] = {
		{
			/* R8G8B8A8 */
			GL_RGBA8,
			GL_RGBA,
			GL_UNSIGNED_BYTE,
		}, {
			/* R8G8B8A8 */
			GL_RGBA8,
			GL_BGRA,
			GL_UNSIGNED_BYTE,
		}, {
			/* B4G4R4A4 */
			GL_RGBA4,
			GL_RGBA,
			GL_UNSIGNED_SHORT_4_4_4_4,
		}, {
			/* B5G5R5A1 */
			GL_RGB5_A1,
			GL_RGBA,
			GL_UNSIGNED_SHORT_5_5_5_1,
		}, {
			/* B5G5R5 */
			GL_RGB5,
			GL_RGBA,
			GL_UNSIGNED_SHORT_5_5_5_1,
		}, {
			/* B8G8R8 */
			GL_RGB8,
			GL_RGB,
			GL_UNSIGNED_BYTE,
		}, {
			/* Paletted */
			GL_COLOR_INDEX8_EXT,
			GL_COLOR_INDEX,
			GL_UNSIGNED_BYTE,
		}, {
			/* B8G8R8 */
			GL_RGB8,
			GL_BGR,
			GL_UNSIGNED_BYTE,
		}, {
			// TODO: These don't work on ES2. Work out what needs to happen.
			/* A1R5G5B5 (matches D3DFMT_A1R5G5B5) */
			GL_RGB5_A1,
			GL_BGRA,
			GL_UNSIGNED_SHORT_1_5_5_5_REV,
		}, {
			/* X1R5G5B5 */
			GL_RGB5,
			GL_BGRA,
			GL_UNSIGNED_SHORT_1_5_5_5_REV,
		}
	};

	LowLevelWindow *g_pWind;

	void FixLittleEndian()
	{
		if constexpr (!Endian::little) {
			return;
		}

		static bool bInitialized = false;
		if (bInitialized)
			return;
		bInitialized = true;

		for( int i = 0; i < NUM_RagePixelFormat; ++i )
		{
			RageDisplay::RagePixelFormatDesc &pf = PIXEL_FORMAT_DESC[i];

			/* OpenGL and RageSurface handle byte formats differently; we need
			 * to flip non-paletted masks to make them line up. */
			if (g_GLPixFmtInfo[i].type != GL_UNSIGNED_BYTE || pf.bpp == 8)
				continue;

			for( int mask = 0; mask < 4; ++mask)
			{
				int m = pf.masks[mask];
				switch( pf.bpp )
				{
				case 24: m = Swap24(m); break;
				case 32: m = Swap32(m); break;
				default:
					 FAIL_M(ssprintf("Unsupported BPP value: %i", pf.bpp));
				}
				pf.masks[mask] = m;
			}
		}
	}
	namespace Caps
	{
		int iMaxTextureUnits = 1;
		int iMaxTextureSize = 256;
	}
	namespace State
	{
		bool bZTestEnabled = false;
		bool bZWriteEnabled = false;
		bool bAlphaTestEnabled = false;

		/* ES2 has no fixed-function pipeline, so the parts of it StepMania
		 * uses are emulated in shaders (below), driven by this state. */
		const int MAX_LIGHTS = 4;
		std::uintptr_t aTextures[NUM_TextureUnit] = { 0 };
		TextureMode aTexModes[NUM_TextureUnit] = { TextureMode_Modulate, TextureMode_Modulate, TextureMode_Modulate, TextureMode_Modulate };
		bool aSphereMap[NUM_TextureUnit] = { false };
		bool bLighting = false;
		RageColor matEmissive, matAmbient, matDiffuse = RageColor(1,1,1,1), matSpecular;
		float fMatShininess = 0;
		bool aLightEnabled[MAX_LIGHTS] = { false };
		RageColor aLightAmbient[MAX_LIGHTS], aLightDiffuse[MAX_LIGHTS], aLightSpecular[MAX_LIGHTS];
		RageVector3 aLightDir[MAX_LIGHTS];
		RageColor constantColor = RageColor(1,1,1,1);	// vertex color for models without lighting
		bool bInvertY = false;
		// Bumped whenever a uniform-backed field changes.
		unsigned iSerial = 1;
	}

	// Attribute locations, bound before linking every program.
	enum { ATTR_POSITION, ATTR_COLOR, ATTR_TEXCOORD, ATTR_NORMAL, ATTR_TEXMATRIXSCALE };

	const int NUM_SHADER_TEXTURE_UNITS = 2;

	/* Vertex shader shared by every program: transform, fixed-function style
	 * lighting, sphere-map texgen and the texture matrix. */
	const char *g_szVertexShader = R"(
attribute vec4 aPosition;
attribute vec4 aColor;		// BGRA, as stored in RageVColor
attribute vec2 aTexCoord;
attribute vec3 aNormal;
attribute vec2 aTexMatrixScale;

uniform mat4 uModelView;
uniform mat4 uProjection;
uniform mat4 uTextureMatrix;
uniform bool uLighting;
uniform bool uSphereMap0;
uniform bool uSphereMap1;

uniform vec4 uMatEmissive;
uniform vec4 uMatAmbient;
uniform vec4 uMatDiffuse;
uniform vec4 uMatSpecular;
uniform float uMatShininess;

uniform bool uLightEnabled[4];
uniform vec4 uLightAmbient[4];
uniform vec4 uLightDiffuse[4];
uniform vec4 uLightSpecular[4];
uniform vec3 uLightDir[4];	// eye space, toward the light

varying vec4 vColor;
varying vec4 vTexCoord0;
varying vec4 vTexCoord1;

vec2 SphereMap( vec3 eyePos, vec3 n )
{
	vec3 u = normalize( eyePos );
	vec3 r = reflect( u, n );
	r.z += 1.0;
	float m = 2.0 * sqrt( dot(r, r) );
	return r.xy / m + 0.5;
}

void main()
{
	vec4 eyePos = uModelView * aPosition;
	gl_Position = uProjection * eyePos;

	// GLSL ES 1.00 can't build a mat3 from a mat4 directly.
	vec3 n = mat3( uModelView[0].xyz, uModelView[1].xyz, uModelView[2].xyz ) * aNormal;
	float nl = length( n );
	n = nl > 0.0 ? n / nl : vec3(0.0, 0.0, 1.0);

	if( uLighting )
	{
		// GL fixed-function: global ambient 0.2, infinite viewer, no color material.
		vec3 c = uMatEmissive.rgb + uMatAmbient.rgb * 0.2;
		for( int i = 0; i < 4; ++i )
		{
			if( !uLightEnabled[i] )
				continue;
			vec3 L = normalize( uLightDir[i] );
			float NdotL = max( dot(n, L), 0.0 );
			c += uLightAmbient[i].rgb * uMatAmbient.rgb;
			c += NdotL * uLightDiffuse[i].rgb * uMatDiffuse.rgb;
			if( NdotL > 0.0 )
			{
				vec3 H = normalize( L + vec3(0.0, 0.0, 1.0) );
				float s = pow( max(dot(n, H), 0.0), max(uMatShininess, 0.0001) );
				c += s * uLightSpecular[i].rgb * uMatSpecular.rgb;
			}
		}
		vColor = vec4( clamp(c, 0.0, 1.0), uMatDiffuse.a );
	}
	else
	{
		vColor = aColor.zyxw;
	}

	vec4 tc = vec4( aTexCoord, 0.0, 1.0 );
	vec4 tc0 = tc;
	if( uSphereMap0 )
		tc0.xy = SphereMap( eyePos.xyz, n );
	vec4 tm = uTextureMatrix * tc0;
	// Per-vertex texture matrix scale (models): 1 = full matrix, 0 = none.
	vTexCoord0 = vec4( mix(tc0.xy, tm.xy / tm.w, aTexMatrixScale), 0.0, 1.0 );

	vTexCoord1 = tc;
	if( uSphereMap1 )
		vTexCoord1.xy = SphereMap( eyePos.xyz, n );
}
)";

	/* The fixed-function texture environment, two units deep. */
	const char *g_szFragmentShader = R"(
uniform sampler2D uTexture0;
uniform sampler2D uTexture1;
uniform int uTexMode0;		// 0 = disabled, 1 = modulate, 2 = add, 3 = glow
uniform int uTexMode1;
uniform bool uAlphaTest;

varying vec4 vColor;
varying vec4 vTexCoord0;
varying vec4 vTexCoord1;

vec4 Combine( vec4 c, vec4 t, int mode )
{
	if( mode == 1 ) return c * t;
	if( mode == 2 ) return vec4( c.rgb + t.rgb, c.a * t.a );
	return vec4( c.rgb, c.a * t.a );	// glow: diffuse color, texture alpha
}

void main()
{
	vec4 c = vColor;
	if( uTexMode0 != 0 )
		c = Combine( c, texture2D(uTexture0, vTexCoord0.xy), uTexMode0 );
	if( uTexMode1 != 0 )
		c = Combine( c, texture2D(uTexture1, vTexCoord1.xy), uTexMode1 );
	if( uAlphaTest && c.a <= 0.00390625 )
		discard;
	gl_FragColor = clamp( c, 0.0, 1.0 );
}
)";

	struct Program
	{
		GLuint hProgram = 0;
		// Uniform locations
		GLint uModelView, uProjection, uTextureMatrix, uLighting, uSphereMap0, uSphereMap1;
		GLint uMatEmissive, uMatAmbient, uMatDiffuse, uMatSpecular, uMatShininess;
		GLint uLightEnabled, uLightAmbient, uLightDiffuse, uLightSpecular, uLightDir;
		GLint uTexture0, uTexture1, uTexMode0, uTexMode1, uAlphaTest;
		GLint uEffectTexture1, uEffectTexture2, uTextureWidth, uTextureHeight;
		// Serial of the state last uploaded to this program.
		unsigned iUploadedSerial = 0;
	};

	Program g_MainProgram;
	Program g_EffectPrograms[NUM_EffectMode];
	Program *g_pCurrentProgram = nullptr;
	EffectMode g_CurrentEffect = EffectMode_Normal;
	bool g_bStandardDerivatives = false;

	struct TextureInfo
	{
		int iWidth = 0, iHeight = 0;
		bool bMipmaps = false;
	};
	std::map<GLuint, TextureInfo> g_Textures;

	struct RenderTargetFBO
	{
		RenderTargetParam param;
		GLuint iFramebuffer = 0;
		GLuint iTexture = 0;
		GLuint iDepthBuffer = 0;
	};
	std::map<std::uintptr_t, RenderTargetFBO*> g_RenderTargets;
	RenderTargetFBO *g_pCurrentRenderTarget = nullptr;

	RString ShaderInfoLog( GLuint h, bool bProgram )
	{
		GLint iLen = 0;
		if( bProgram )
			glGetProgramiv( h, GL_INFO_LOG_LENGTH, &iLen );
		else
			glGetShaderiv( h, GL_INFO_LOG_LENGTH, &iLen );
		if( iLen <= 1 )
			return RString();
		std::vector<char> buf( iLen );
		if( bProgram )
			glGetProgramInfoLog( h, iLen, nullptr, buf.data() );
		else
			glGetShaderInfoLog( h, iLen, nullptr, buf.data() );
		return RString( buf.data() );
	}

	GLuint CompileShader( GLenum type, const RString &sSource, const RString &sName )
	{
		GLuint h = glCreateShader( type );
		const char *sz = sSource.c_str();
		glShaderSource( h, 1, &sz, nullptr );
		glCompileShader( h );
		GLint iOK = 0;
		glGetShaderiv( h, GL_COMPILE_STATUS, &iOK );
		if( !iOK )
		{
			LOG->Warn( "Error compiling shader %s:\n%s", sName.c_str(), ShaderInfoLog(h, false).c_str() );
			glDeleteShader( h );
			return 0;
		}
		return h;
	}

	bool LinkProgram( Program &prog, const RString &sFragmentSource, const RString &sName )
	{
		GLuint hVert = CompileShader( GL_VERTEX_SHADER, RString(SM_GLSL_HEADER) + g_szVertexShader, "vertex" );
		GLuint hFrag = CompileShader( GL_FRAGMENT_SHADER, sFragmentSource, sName );
		if( hVert == 0 || hFrag == 0 )
		{
			if( hVert ) glDeleteShader( hVert );
			if( hFrag ) glDeleteShader( hFrag );
			return false;
		}

		GLuint h = glCreateProgram();
		glAttachShader( h, hVert );
		glAttachShader( h, hFrag );
		glBindAttribLocation( h, ATTR_POSITION, "aPosition" );
		glBindAttribLocation( h, ATTR_COLOR, "aColor" );
		glBindAttribLocation( h, ATTR_TEXCOORD, "aTexCoord" );
		glBindAttribLocation( h, ATTR_NORMAL, "aNormal" );
		glBindAttribLocation( h, ATTR_TEXMATRIXSCALE, "aTexMatrixScale" );
		glLinkProgram( h );
		glDeleteShader( hVert );
		glDeleteShader( hFrag );

		GLint iOK = 0;
		glGetProgramiv( h, GL_LINK_STATUS, &iOK );
		if( !iOK )
		{
			LOG->Warn( "Error linking shader %s:\n%s", sName.c_str(), ShaderInfoLog(h, true).c_str() );
			glDeleteProgram( h );
			return false;
		}

		prog = Program();
		prog.hProgram = h;
#define LOC(x) prog.x = glGetUniformLocation( h, #x )
		LOC(uModelView); LOC(uProjection); LOC(uTextureMatrix); LOC(uLighting);
		LOC(uSphereMap0); LOC(uSphereMap1);
		LOC(uMatEmissive); LOC(uMatAmbient); LOC(uMatDiffuse); LOC(uMatSpecular); LOC(uMatShininess);
		LOC(uLightEnabled); LOC(uLightAmbient); LOC(uLightDiffuse); LOC(uLightSpecular); LOC(uLightDir);
		LOC(uTexture0); LOC(uTexture1); LOC(uTexMode0); LOC(uTexMode1); LOC(uAlphaTest);
#undef LOC
		prog.uEffectTexture1 = glGetUniformLocation( h, "Texture1" );
		prog.uEffectTexture2 = glGetUniformLocation( h, "Texture2" );
		prog.uTextureWidth = glGetUniformLocation( h, "TextureWidth" );
		prog.uTextureHeight = glGetUniformLocation( h, "TextureHeight" );

		// Samplers never change: unit 0 and unit 1.
		glUseProgram( h );
		if( prog.uTexture0 != -1 ) glUniform1i( prog.uTexture0, 0 );
		if( prog.uTexture1 != -1 ) glUniform1i( prog.uTexture1, 1 );
		if( prog.uEffectTexture1 != -1 ) glUniform1i( prog.uEffectTexture1, 0 );
		if( prog.uEffectTexture2 != -1 ) glUniform1i( prog.uEffectTexture2, 1 );
		glUseProgram( 0 );
		return true;
	}

	/* The effect shaders in Data/Shaders/GLSL are desktop GLSL 1.10;
	 * translate them to GLSL ES 1.00. */
	RString TranslateEffectShader( RString sSource )
	{
		RString sHeader = SM_GLSL_HEADER;
		if( g_bStandardDerivatives && sSource.find("dFdx") != RString::npos )
			sHeader = SM_GLSL_DERIVATIVES_HEADER;
		sHeader += "varying vec4 vColor;\nvarying vec4 vTexCoord0;\nvarying vec4 vTexCoord1;\n";

		// The distance field shader declares its own varyings.
		sSource.Replace( "varying vec4 texCoords;", "" );
		sSource.Replace( "varying vec4 vertexColor;", "" );
		sSource.Replace( "texCoords", "vTexCoord0" );
		sSource.Replace( "vertexColor", "vColor" );
		sSource.Replace( "gl_TexCoord[0]", "vTexCoord0" );
		sSource.Replace( "gl_Color", "vColor" );
		// "sample" is reserved in later GLSL versions.
		sSource.Replace( "sample(", "sampleDistance(" );
		return sHeader + sSource;
	}

	void LoadEffectShader( EffectMode mode, const char *szFile )
	{
		RString sSource;
		if( !GetFileContents(ssprintf("Data/Shaders/GLSL/%s", szFile), sSource) )
		{
			LOG->Warn( "Couldn't read effect shader %s", szFile );
			return;
		}
		if( !LinkProgram(g_EffectPrograms[mode], TranslateEffectShader(sSource), szFile) )
			g_EffectPrograms[mode] = Program();
	}

	void InitShaders()
	{
		if( !LinkProgram(g_MainProgram, RString(SM_GLSL_HEADER) + g_szFragmentShader, "main fragment") )
			RageException::Throw( "Couldn't compile the OpenGL ES shaders." );

		LoadEffectShader( EffectMode_Unpremultiply, "Unpremultiply.frag" );
		LoadEffectShader( EffectMode_ColorBurn, "Color burn.frag" );
		LoadEffectShader( EffectMode_ColorDodge, "Color dodge.frag" );
		LoadEffectShader( EffectMode_VividLight, "Vivid light.frag" );
		LoadEffectShader( EffectMode_HardMix, "Hard mix.frag" );
		LoadEffectShader( EffectMode_Overlay, "Overlay.frag" );
		LoadEffectShader( EffectMode_Screen, "Screen.frag" );
		LoadEffectShader( EffectMode_YUYV422, "YUYV422.frag" );
		LoadEffectShader( EffectMode_YUV420, "YUV420.frag" );
		if( g_bStandardDerivatives )
			LoadEffectShader( EffectMode_DistanceField, "Distance field.frag" );

		g_pCurrentProgram = nullptr;
		g_CurrentEffect = EffectMode_Normal;
	}

	GLint GetTexModeUniform( int iUnit )
	{
		if( State::aTextures[iUnit] == 0 )
			return 0;
		switch( State::aTexModes[iUnit] )
		{
		case TextureMode_Add:	return 2;
		case TextureMode_Glow:	return 3;
		default:		return 1;
		}
	}

	void ColorUniform( GLint loc, const RageColor &c )
	{
		if( loc != -1 )
			glUniform4f( loc, c.r, c.g, c.b, c.a );
	}

	/* Upload a surface's pixels, repacking rows if the pitch has padding
	 * (ES2 has no GL_UNPACK_ROW_LENGTH). */
	void UploadSubImage( RageSurface *pImg, int iX, int iY, int iWidth, int iHeight, GLenum format, GLenum type )
	{
		const int iBpp = pImg->format->BytesPerPixel;
		const int iRowBytes = iWidth * iBpp;
		glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
		if( pImg->pitch == iRowBytes )
		{
			glTexSubImage2D( GL_TEXTURE_2D, 0, iX, iY, iWidth, iHeight, format, type, pImg->pixels );
			return;
		}
		std::vector<std::uint8_t> buf( iRowBytes * iHeight );
		for( int y = 0; y < iHeight; ++y )
			memcpy( &buf[y * iRowBytes], pImg->pixels + y * pImg->pitch, iRowBytes );
		glTexSubImage2D( GL_TEXTURE_2D, 0, iX, iY, iWidth, iHeight, format, type, buf.data() );
	}

	/* The game area: width x height, centered in the windowWidth x
	 * windowHeight buffer (they differ when letterboxing). */
	void SetMainViewport()
	{
		const ActualVideoModeParams p = g_pWind->GetActualVideoModeParams();
		glViewport( (p.windowWidth - p.width) / 2, (p.windowHeight - p.height) / 2, p.width, p.height );
	}

	/* A cached index list turning quads into triangle pairs. */
	const std::uint16_t *GetQuadIndices( int iNumQuads )
	{
		static std::vector<std::uint16_t> v;
		const std::size_t iWanted = std::size_t(iNumQuads) * 6;
		if( v.size() < iWanted )
		{
			std::size_t iStart = v.size() / 6;
			v.resize( iWanted );
			for( std::size_t q = iStart; q < std::size_t(iNumQuads); ++q )
			{
				std::uint16_t b = std::uint16_t( q * 4 );
				std::uint16_t *p = &v[q * 6];
				p[0] = b; p[1] = b + 1; p[2] = b + 2;
				p[3] = b; p[4] = b + 2; p[5] = b + 3;
			}
		}
		return v.data();
	}
}

static bool SetTextureUnit( TextureUnit tu );

RageDisplay_GLES2::RageDisplay_GLES2()
{
	LOG->Trace( "RageDisplay_GLES2::RageDisplay_GLES2()" );
	LOG->MapLog("renderer", "Current renderer: OpenGL ES 2.0");

	FixLittleEndian();
//	RageDisplay_GLES2_Helpers::Init();

	g_pWind = nullptr;
}

RString
RageDisplay_GLES2::Init( const VideoModeParams &p, bool bAllowUnacceleratedRenderer )
{
	g_pWind = LowLevelWindow::Create();

	bool bIgnore = false;
	RString sError = SetVideoMode( p, bIgnore );
	if (sError != "")
		return sError;

	// Get GPU capabilities up front so we don't have to query later.
	glGetIntegerv( GL_MAX_TEXTURE_SIZE, &Caps::iMaxTextureSize );
	glGetIntegerv( GL_MAX_TEXTURE_IMAGE_UNITS, &Caps::iMaxTextureUnits );

	// Log driver details
	g_pWind->LogDebugInformation();
	LOG->Info( "OGL Vendor: %s", glGetString(GL_VENDOR) );
	LOG->Info( "OGL Renderer: %s", glGetString(GL_RENDERER) );
	LOG->Info( "OGL Version: %s", glGetString(GL_VERSION) );
	LOG->Info( "OGL Max texture size: %i", Caps::iMaxTextureSize );
	LOG->Info( "OGL Texture units: %i", Caps::iMaxTextureUnits );

	/* Pretty-print the extension string: */
	LOG->Info( "OGL Extensions:" );
	{
		// glGetString(GL_EXTENSIONS) doesn't work for GL3 core profiles.
		// this will be useful in the future.
#if 0
		std::vector<string> extensions;
		const char *ext = 0;
		for (int i = 0; (ext = (const char*)glGetStringi(GL_EXTENSIONS, i)); i++)
		{
			extensions.push_back(string(ext));
		}

		sort( extensions.begin(), extensions.end() );
		std::size_t next = 0;
		while( next < extensions.size() )
		{
			std::size_t last = next;
			string type;
			for( std::size_t i = next; i<extensions.size(); ++i )
			{
				std::vector<string> segments;
				split(extensions[i], '_', segments);
				string this_type;
				if (segments.size() > 2)
					this_type = join("_", segments.begin(), segments.begin()+2);
				if (i > next && this_type != type)
					break;
				type = this_type;
				last = i;
			}

			if (next == last)
			{
				printf( "  %s\n", extensions[next].c_str() );
				++next;
				continue;
			}

			string sList = ssprintf( "  %s: ", type.c_str() );
			while( next <= last )
			{
				std::vector<string> segments;
				split( extensions[next], '_', segments );
				string ext_short = join( "_", segments.begin()+2, segments.end() );
				sList += ext_short;
				if (next < last)
					sList += ", ";
				if (next == last || sList.size() + extensions[next+1].size() > 78)
				{
					printf( "%s\n", sList.c_str() );
					sList = "    ";
				}
				++next;
			}
		}
#else
		const char *szExtensionString = (const char *) glGetString(GL_EXTENSIONS);
		std::vector<RString> asExtensions;
		split( szExtensionString, " ", asExtensions );
		sort( asExtensions.begin(), asExtensions.end() );
		std::size_t iNextToPrint = 0;
		while( iNextToPrint < asExtensions.size() )
		{
			std::size_t iLastToPrint = iNextToPrint;
			RString sType;
			for( std::size_t i = iNextToPrint; i<asExtensions.size(); ++i )
			{
				std::vector<RString> asBits;
				split( asExtensions[i], "_", asBits );
				RString sThisType;
				if (asBits.size() > 2)
					sThisType = join( "_", asBits.begin(), asBits.begin()+2 );
				if (i > iNextToPrint && sThisType != sType)
					break;
				sType = sThisType;
				iLastToPrint = i;
			}

			if (iNextToPrint == iLastToPrint)
			{
				LOG->Info( "  %s", asExtensions[iNextToPrint].c_str() );
				++iNextToPrint;
				continue;
			}

			RString sList = ssprintf( "  %s: ", sType.c_str() );
			while( iNextToPrint <= iLastToPrint )
			{
				std::vector<RString> asBits;
				split( asExtensions[iNextToPrint], "_", asBits );
				RString sShortExt = join( "_", asBits.begin()+2, asBits.end() );
				sList += sShortExt;
				if (iNextToPrint < iLastToPrint)
					sList += ", ";
				if (iNextToPrint == iLastToPrint || sList.size() + asExtensions[iNextToPrint+1].size() > 120)
				{
					LOG->Info( "%s", sList.c_str() );
					sList = "    ";
				}
				++iNextToPrint;
			}
#endif
		}
	}

#if !defined(SM_NATIVE_GLES2)
	glewExperimental = true;
	glewInit();
#endif

	/* Log this, so if people complain that the radar looks bad on their
	 * system we can compare them: */
	//glGetFloatv( GL_LINE_WIDTH_RANGE, g_line_range );
	//glGetFloatv( GL_POINT_SIZE_RANGE, g_point_range );

	return RString();
}

// Return true if mode change was successful.
// bNewDeviceOut is set true if a new device was created and textures
// need to be reloaded.
RString RageDisplay_GLES2::TryVideoMode( const VideoModeParams &p, bool &bNewDeviceOut )
{
	VideoModeParams vm = p;
	vm.windowed = 1; // force windowed until I trust this thing.
	LOG->Warn( "RageDisplay_GLES2::TryVideoMode( %d, %d, %d, %d, %d, %d )",
		vm.windowed, vm.width, vm.height, vm.bpp, vm.rate, vm.vsync );

	RString err = g_pWind->TryVideoMode( vm, bNewDeviceOut );
	if (err != "")
		return err;	// failed to set video mode

	if (bNewDeviceOut)
	{
#if !defined(SM_NATIVE_GLES2)
		// NOTE: This isn't needed in an actual GLES2 context...
		glewInit();
#endif

		/* We have a new OpenGL context, so we have to tell our textures that
		 * their OpenGL texture number is invalid. */
		if (TEXTUREMAN)
			TEXTUREMAN->InvalidateTextures();

		/* Delete all render targets.  They may have associated resources other than
		 * the texture itself. */
		for( auto &rt : g_RenderTargets )
			delete rt.second;
		g_RenderTargets.clear();
		g_pCurrentRenderTarget = nullptr;
		g_Textures.clear();

		/* Recreate all vertex buffers. */
		//InvalidateObjects();

#if defined(SM_NATIVE_GLES2)
		const char *szExtensions = (const char *) glGetString( GL_EXTENSIONS );
		const char *szVersion = (const char *) glGetString( GL_VERSION );
		g_bStandardDerivatives = (szExtensions && strstr(szExtensions, "GL_OES_standard_derivatives"))
			|| (szVersion && strstr(szVersion, "OpenGL ES 3"));
#else
		g_bStandardDerivatives = true;
#endif
		InitShaders();
		State::iSerial++;
	}

	ResolutionChanged();

	return RString();
}

int RageDisplay_GLES2::GetMaxTextureSize() const
{
	return Caps::iMaxTextureSize;
}

bool RageDisplay_GLES2::BeginFrame()
{
	/* We do this in here, rather than ResolutionChanged, or we won't update the
	 * viewport for the concurrent rendering context. */
	int fWidth = g_pWind->GetActualVideoModeParams().windowWidth;
	int fHeight = g_pWind->GetActualVideoModeParams().windowHeight;

	// Clear the whole buffer (including any letterbox bars), then draw into
	// the game area.
	glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	glViewport( 0, 0, fWidth, fHeight );

	glClearColor( 0.0f, 0.0f, 0.0f, 1.0f );
	SetZWrite( true );
	glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );
	SetMainViewport();

	return RageDisplay::BeginFrame();
}

void RageDisplay_GLES2::EndFrame()
{
	glFlush();

	// XXX: This is broken on NVidia, as their xrandr sucks.
	FrameLimitBeforeVsync( g_pWind->GetActualVideoModeParams().rate );
	g_pWind->SwapBuffers();
	FrameLimitAfterVsync();

	g_pWind->Update();

	RageDisplay::EndFrame();
}

RageDisplay_GLES2::~RageDisplay_GLES2()
{
	delete g_pWind;
}

void
RageDisplay_GLES2::GetDisplaySpecs(DisplaySpecs &out) const
{
	out.clear();
	g_pWind->GetDisplaySpecs(out);
}

RageSurface*
RageDisplay_GLES2::CreateScreenshot()
{
	const ActualVideoModeParams params = g_pWind->GetActualVideoModeParams();
	const RagePixelFormatDesc &desc = PIXEL_FORMAT_DESC[RagePixelFormat_RGBA8];
	RageSurface *image = CreateSurface(
		params.width, params.height, desc.bpp,
		desc.masks[0], desc.masks[1], desc.masks[2], 0 );

	glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	glPixelStorei( GL_PACK_ALIGNMENT, 1 );
	glReadPixels( (params.windowWidth - params.width) / 2, (params.windowHeight - params.height) / 2,
		params.width, params.height, GL_RGBA, GL_UNSIGNED_BYTE, image->pixels );
	RageSurfaceUtils::FlipVertically( image );

	return image;
}

const RageDisplay::RagePixelFormatDesc*
RageDisplay_GLES2::GetPixelFormatDesc(RagePixelFormat pf) const
{
	ASSERT( pf >= 0 && pf < NUM_RagePixelFormat );
	return &PIXEL_FORMAT_DESC[pf];
}

RageMatrix
RageDisplay_GLES2::GetOrthoMatrix( float l, float r, float b, float t, float zn, float zf )
{
	RageMatrix m(
		2/(r-l),      0,            0,           0,
		0,            2/(t-b),      0,           0,
		0,            0,            -2/(zf-zn),   0,
		-(r+l)/(r-l), -(t+b)/(t-b), -(zf+zn)/(zf-zn),  1 );
	return m;
}

/* Models: static vertex buffers.  Models have no per-vertex color; it comes
 * from the material (via lighting) or the constant color SetMaterial sets. */
class RageCompiledGeometryGLES2 : public RageCompiledGeometry
{
public:
	RageCompiledGeometryGLES2()
	{
		glGenBuffers( 1, &m_iPositions );
		glGenBuffers( 1, &m_iTexCoords );
		glGenBuffers( 1, &m_iNormals );
		glGenBuffers( 1, &m_iTexMatrixScale );
		glGenBuffers( 1, &m_iIndices );
	}
	~RageCompiledGeometryGLES2()
	{
		GLuint a[] = { m_iPositions, m_iTexCoords, m_iNormals, m_iTexMatrixScale, m_iIndices };
		glDeleteBuffers( 5, a );
	}

	void Allocate( const std::vector<msMesh> &vMeshes )
	{
		const unsigned iVerts = std::max( 1u, (unsigned)GetTotalVertices() );
		const unsigned iTris = std::max( 1u, (unsigned)GetTotalTriangles() );
		m_vPosition.assign( iVerts, RageVector3() );
		m_vTexture.assign( iVerts, RageVector2() );
		m_vNormal.assign( iVerts, RageVector3() );
		m_vTexMatrixScale.assign( iVerts, RageVector2(1,1) );
		m_vTriangles.assign( iTris, msTriangle() );
	}
	void Change( const std::vector<msMesh> &vMeshes )
	{
		for( unsigned i = 0; i < vMeshes.size(); i++ )
		{
			const MeshInfo &meshInfo = m_vMeshInfo[i];
			const msMesh &mesh = vMeshes[i];
			for( unsigned j = 0; j < mesh.Vertices.size(); j++ )
			{
				const RageModelVertex &vert = mesh.Vertices[j];
				m_vPosition[meshInfo.iVertexStart+j] = vert.p;
				m_vTexture[meshInfo.iVertexStart+j] = vert.t;
				m_vNormal[meshInfo.iVertexStart+j] = vert.n;
				m_vTexMatrixScale[meshInfo.iVertexStart+j] = vert.TextureMatrixScale;
			}
			for( unsigned j = 0; j < mesh.Triangles.size(); j++ )
				for( unsigned k = 0; k < 3; k++ )
					m_vTriangles[meshInfo.iTriangleStart+j].nVertexIndices[k] =
						(std::uint16_t)( meshInfo.iVertexStart + mesh.Triangles[j].nVertexIndices[k] );
		}

		Upload( GL_ARRAY_BUFFER, m_iPositions, m_vPosition );
		Upload( GL_ARRAY_BUFFER, m_iTexCoords, m_vTexture );
		Upload( GL_ARRAY_BUFFER, m_iNormals, m_vNormal );
		Upload( GL_ARRAY_BUFFER, m_iTexMatrixScale, m_vTexMatrixScale );
		Upload( GL_ELEMENT_ARRAY_BUFFER, m_iIndices, m_vTriangles );
		glBindBuffer( GL_ARRAY_BUFFER, 0 );
		glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
	}
	void Draw( int iMeshIndex ) const
	{
		const MeshInfo &meshInfo = m_vMeshInfo[iMeshIndex];
		if( !meshInfo.iVertexCount || !meshInfo.iTriangleCount )
			return;

		glBindBuffer( GL_ARRAY_BUFFER, m_iPositions );
		glEnableVertexAttribArray( ATTR_POSITION );
		glVertexAttribPointer( ATTR_POSITION, 3, GL_FLOAT, GL_FALSE, 0, nullptr );
		glBindBuffer( GL_ARRAY_BUFFER, m_iTexCoords );
		glEnableVertexAttribArray( ATTR_TEXCOORD );
		glVertexAttribPointer( ATTR_TEXCOORD, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
		glBindBuffer( GL_ARRAY_BUFFER, m_iNormals );
		glEnableVertexAttribArray( ATTR_NORMAL );
		glVertexAttribPointer( ATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, 0, nullptr );
		if( meshInfo.m_bNeedsTextureMatrixScale )
		{
			glBindBuffer( GL_ARRAY_BUFFER, m_iTexMatrixScale );
			glEnableVertexAttribArray( ATTR_TEXMATRIXSCALE );
			glVertexAttribPointer( ATTR_TEXMATRIXSCALE, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
		}
		else
		{
			glDisableVertexAttribArray( ATTR_TEXMATRIXSCALE );
			glVertexAttrib2f( ATTR_TEXMATRIXSCALE, 1, 1 );
		}

		const RageColor &c = State::constantColor;
		glDisableVertexAttribArray( ATTR_COLOR );
		glVertexAttrib4f( ATTR_COLOR, c.b, c.g, c.r, c.a );	// shader swizzles BGRA

		glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_iIndices );
		glDrawElements( GL_TRIANGLES, meshInfo.iTriangleCount*3, GL_UNSIGNED_SHORT,
			reinterpret_cast<const void*>( meshInfo.iTriangleStart * sizeof(msTriangle) ) );

		glBindBuffer( GL_ARRAY_BUFFER, 0 );
		glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
	}

private:
	template<typename T>
	static void Upload( GLenum target, GLuint iBuffer, const std::vector<T> &v )
	{
		glBindBuffer( target, iBuffer );
		glBufferData( target, v.size() * sizeof(T), v.data(), GL_STATIC_DRAW );
	}

	GLuint m_iPositions = 0, m_iTexCoords = 0, m_iNormals = 0, m_iTexMatrixScale = 0, m_iIndices = 0;
	std::vector<RageVector3> m_vPosition;
	std::vector<RageVector2> m_vTexture;
	std::vector<RageVector3> m_vNormal;
	std::vector<RageVector2> m_vTexMatrixScale;
	std::vector<msTriangle> m_vTriangles;
};

RageCompiledGeometry*
RageDisplay_GLES2::CreateCompiledGeometry()
{
	return new RageCompiledGeometryGLES2;
}

void
RageDisplay_GLES2::DeleteCompiledGeometry( RageCompiledGeometry *p )
{
	delete p;
}

RString
RageDisplay_GLES2::GetApiDescription() const
{
	return "OpenGL ES 2.0";
}

ActualVideoModeParams
RageDisplay_GLES2::GetActualVideoModeParams() const
{
	return g_pWind->GetActualVideoModeParams();
}

void
RageDisplay_GLES2::SetBlendMode( BlendMode mode )
{
	glEnable(GL_BLEND);

	if (mode == BLEND_INVERT_DEST)
		glBlendEquation( GL_FUNC_SUBTRACT );
	else if (mode == BLEND_SUBTRACT)
		glBlendEquation( GL_FUNC_REVERSE_SUBTRACT );
	else
		glBlendEquation( GL_FUNC_ADD );

	int iSourceRGB, iDestRGB;
	int iSourceAlpha = GL_ONE, iDestAlpha = GL_ONE_MINUS_SRC_ALPHA;
	switch( mode )
	{
	case BLEND_NORMAL:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_ADD:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE;
		break;
	case BLEND_SUBTRACT:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_MODULATE:
		iSourceRGB = GL_ZERO; iDestRGB = GL_SRC_COLOR;
		break;
	case BLEND_COPY_SRC:
		iSourceRGB = GL_ONE; iDestRGB = GL_ZERO;
		iSourceAlpha = GL_ONE; iDestAlpha = GL_ZERO;
		break;
	case BLEND_ALPHA_MASK:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_SRC_ALPHA;
		break;
	case BLEND_ALPHA_KNOCK_OUT:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_ALPHA_MULTIPLY:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ZERO;
		break;
	case BLEND_WEIGHTED_MULTIPLY:
		// output = 2*(dst*src).  0.5,0.5,0.5 is identity; darker colors darken the image,
		// and brighter colors lighten the image.
		iSourceRGB = GL_DST_COLOR; iDestRGB = GL_SRC_COLOR;
		break;
	case BLEND_INVERT_DEST:
		// out = src - dst.  The source color should almost always be #FFFFFF, to make it "1 - dst".
		iSourceRGB = GL_ONE; iDestRGB = GL_ONE;
		break;
	case BLEND_NO_EFFECT:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_ONE;
		break;
	default:
		FAIL_M(ssprintf("Invalid BlendMode: %i", mode));
	}

	glBlendFuncSeparate( iSourceRGB, iDestRGB, iSourceAlpha, iDestAlpha );
}

bool
RageDisplay_GLES2::SupportsTextureFormat( RagePixelFormat pixfmt, bool realtime )
{
	/* If we support a pixfmt for texture formats but not for surface formats, then
	 * we'll have to convert the texture to a supported surface format before uploading.
	 * This is too slow for dynamic textures. */
	if (realtime && !SupportsSurfaceFormat(pixfmt))
		return false;

	// ES2 has no alpha-less 5551 format; uploading RGB5 as RGBA 5551 would
	// make it transparent.
	if (pixfmt == RagePixelFormat_RGB5)
		return false;

	switch (g_GLPixFmtInfo[pixfmt].format)
	{
	case GL_COLOR_INDEX:
		return false;
	case GL_BGR:
	case GL_BGRA:
		//return !!GLEW_EXT_bgra;
		return false; // no BGRA on ES2 (without exts)
	default:
		return true;
	}

	return true;
}

bool
RageDisplay_GLES2::SupportsPerVertexMatrixScale()
{
	return true;
}

std::uintptr_t
RageDisplay_GLES2::CreateTexture(
	RagePixelFormat pixfmt,
	RageSurface* img,
	bool bGenerateMipMaps
	)
{
	ASSERT( pixfmt < NUM_RagePixelFormat );

	/* The texture is created in whatever format the surface is in, if we
	 * can upload it; otherwise we convert to RGBA8.  (ES2 can't convert
	 * formats during upload, so the requested pixfmt is only a hint, and
	 * a texture's internal format must equal its upload format.) */
	RagePixelFormat SurfacePixFmt = FindPixelFormat( img->format->BitsPerPixel,
		img->format->Rmask, img->format->Gmask, img->format->Bmask, img->format->Amask );
	bool bFreeImg = false;
	if (SurfacePixFmt == RagePixelFormat_Invalid || !SupportsSurfaceFormat(SurfacePixFmt))
	{
		SurfacePixFmt = RagePixelFormat_RGBA8;
		const RagePixelFormatDesc *pfd = GetPixelFormatDesc( SurfacePixFmt );
		RageSurface *pConverted = CreateSurface( img->w, img->h,
			pfd->bpp, pfd->masks[0], pfd->masks[1], pfd->masks[2], pfd->masks[3] );
		RageSurfaceUtils::Blit( img, pConverted, img->w, img->h );
		img = pConverted;
		bFreeImg = true;
	}

	const GLenum format = g_GLPixFmtInfo[SurfacePixFmt].format;
	const GLenum type = g_GLPixFmtInfo[SurfacePixFmt].type;

	SetTextureUnit( TextureUnit_1 );
	GLuint iTexHandle = 0;
	glGenTextures( 1, &iTexHandle );
	ASSERT( iTexHandle != 0 );
	glBindTexture( GL_TEXTURE_2D, iTexHandle );

	TextureInfo &info = g_Textures[iTexHandle];
	info.iWidth = power_of_two( img->w );
	info.iHeight = power_of_two( img->h );
	info.bMipmaps = bGenerateMipMaps;

	glTexImage2D( GL_TEXTURE_2D, 0, format, info.iWidth, info.iHeight, 0, format, type, nullptr );
	if (img->pixels)
		UploadSubImage( img, 0, 0, img->w, img->h, format, type );
	if (bGenerateMipMaps)
		glGenerateMipmap( GL_TEXTURE_2D );

	SetTextureFiltering( TextureUnit_1, true );
	SetTextureWrapping( TextureUnit_1, false );

	// Restore what unit 1 had bound.
	glBindTexture( GL_TEXTURE_2D, static_cast<GLuint>(State::aTextures[TextureUnit_1]) );

	if (bFreeImg)
		delete img;
	return iTexHandle;
}

void
RageDisplay_GLES2::UpdateTexture(
	std::uintptr_t iTexHandle,
	RageSurface* img,
	int xoffset, int yoffset, int width, int height
	)
{
	RagePixelFormat SurfacePixFmt = FindPixelFormat( img->format->BitsPerPixel,
		img->format->Rmask, img->format->Gmask, img->format->Bmask, img->format->Amask );
	bool bFreeImg = false;
	if (SurfacePixFmt == RagePixelFormat_Invalid || !SupportsSurfaceFormat(SurfacePixFmt))
	{
		SurfacePixFmt = RagePixelFormat_RGBA8;
		const RagePixelFormatDesc *pfd = GetPixelFormatDesc( SurfacePixFmt );
		RageSurface *pConverted = CreateSurface( width, height,
			pfd->bpp, pfd->masks[0], pfd->masks[1], pfd->masks[2], pfd->masks[3] );
		RageSurfaceUtils::Blit( img, pConverted, width, height );
		img = pConverted;
		bFreeImg = true;
	}

	// The texture was created from this surface's format, so it matches.
	SetTextureUnit( TextureUnit_1 );
	glBindTexture( GL_TEXTURE_2D, static_cast<GLuint>(iTexHandle) );
	UploadSubImage( img, xoffset, yoffset, width, height,
		g_GLPixFmtInfo[SurfacePixFmt].format, g_GLPixFmtInfo[SurfacePixFmt].type );
	glBindTexture( GL_TEXTURE_2D, static_cast<GLuint>(State::aTextures[TextureUnit_1]) );

	if (bFreeImg)
		delete img;
}

void
RageDisplay_GLES2::DeleteTexture( std::uintptr_t iTexHandle )
{
	if (iTexHandle == 0)
		return;

	for( int i = 0; i < NUM_TextureUnit; ++i )
	{
		if (State::aTextures[i] == iTexHandle)
		{
			State::aTextures[i] = 0;
			State::iSerial++;
		}
	}

	auto rt = g_RenderTargets.find( iTexHandle );
	if (rt != g_RenderTargets.end())
	{
		RenderTargetFBO *pTarget = rt->second;
		if (g_pCurrentRenderTarget == pTarget)
			g_pCurrentRenderTarget = nullptr;
		glDeleteFramebuffers( 1, &pTarget->iFramebuffer );
		if (pTarget->iDepthBuffer)
			glDeleteRenderbuffers( 1, &pTarget->iDepthBuffer );
		delete pTarget;
		g_RenderTargets.erase( rt );
	}

	GLuint h = static_cast<GLuint>( iTexHandle );
	glDeleteTextures( 1, &h );
	g_Textures.erase( h );
}

void
RageDisplay_GLES2::ClearAllTextures()
{
	FOREACH_ENUM( TextureUnit, i )
		SetTexture( i, 0 );

	// HACK:  Reset the active texture to 0.
	// TODO:  Change all texture functions to take a stage number.
	glActiveTexture(GL_TEXTURE0);
}

int
RageDisplay_GLES2::GetNumTextureUnits()
{
	// The shaders implement two texture stages.
	return std::min( Caps::iMaxTextureUnits, NUM_SHADER_TEXTURE_UNITS );
}

static bool
SetTextureUnit( TextureUnit tu )
{
	if ((int) tu > Caps::iMaxTextureUnits)
		return false;
	glActiveTexture( enum_add2(GL_TEXTURE0, tu) );
	return true;
}

void
RageDisplay_GLES2::SetTexture( TextureUnit tu, std::uintptr_t iTexture )
{
	if (tu >= NUM_SHADER_TEXTURE_UNITS || !SetTextureUnit( tu ))
		return;

	glBindTexture( GL_TEXTURE_2D, static_cast<GLuint>(iTexture) );
	if (State::aTextures[tu] != iTexture)
	{
		// Only enabling or disabling a stage affects the shader.
		if ((State::aTextures[tu] == 0) != (iTexture == 0) || g_CurrentEffect == EffectMode_YUYV422 || g_CurrentEffect == EffectMode_YUV420)
			State::iSerial++;
		State::aTextures[tu] = iTexture;
	}
}

void
RageDisplay_GLES2::SetTextureMode( TextureUnit tu, TextureMode tm )
{
	if (tu >= NUM_SHADER_TEXTURE_UNITS || State::aTexModes[tu] == tm)
		return;
	State::aTexModes[tu] = tm;
	State::iSerial++;
}

void
RageDisplay_GLES2::SetTextureWrapping( TextureUnit tu, bool b )
{
	/* This should be per-texture-unit state, but it's per-texture state in
	 * OpenGL, as in the desktop renderer. */
	if (!SetTextureUnit( tu ))
		return;

	GLenum mode = b ? GL_REPEAT : GL_CLAMP_TO_EDGE;
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, mode );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, mode );
}

void
RageDisplay_GLES2::SetTextureFiltering( TextureUnit tu, bool b )
{
	if (!SetTextureUnit( tu ))
		return;

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, b ? GL_LINEAR : GL_NEAREST);

	GLint iMinFilter = 0;
	if (b)
	{
		// ES2 can't query a texture's levels; we track which have mipmaps.
		GLint iBound = 0;
		glGetIntegerv( GL_TEXTURE_BINDING_2D, &iBound );
		auto it = g_Textures.find( static_cast<GLuint>(iBound) );
		if (it != g_Textures.end() && it->second.bMipmaps)
		{
			/* Mipmaps are enabled. */
			if (g_pWind->GetActualVideoModeParams().bTrilinearFiltering)
				iMinFilter = GL_LINEAR_MIPMAP_LINEAR;
			else
				iMinFilter = GL_LINEAR_MIPMAP_NEAREST;
		}
		else
		{
			iMinFilter = GL_LINEAR;
		}
	}
	else
	{
		iMinFilter = GL_NEAREST;
	}

	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter );
}

bool
RageDisplay_GLES2::IsZWriteEnabled() const
{
	return State::bZWriteEnabled;
}

bool
RageDisplay_GLES2::IsZTestEnabled() const
{
	return State::bZTestEnabled;
}

void
RageDisplay_GLES2::SetZWrite( bool b )
{
	if (State::bZWriteEnabled != b)
	{
		State::bZWriteEnabled = b;
		glDepthMask( b );
	}
}

void
RageDisplay_GLES2::SetZBias( float f )
{
	float fNear = SCALE( f, 0.0f, 1.0f, 0.05f, 0.0f );
	float fFar = SCALE( f, 0.0f, 1.0f, 1.0f, 0.95f );

	glDepthRange( fNear, fFar );
}

void
RageDisplay_GLES2::SetZTestMode( ZTestMode mode )
{
	glEnable( GL_DEPTH_TEST );
	switch( mode )
	{
	case ZTEST_OFF:
		// Leave the depth test on with GL_ALWAYS, as the desktop renderer
		// does: disabling it would also disable depth writes.
		glDepthFunc( GL_ALWAYS );
		State::bZTestEnabled = false;
		break;
	case ZTEST_WRITE_ON_PASS: glDepthFunc( GL_LEQUAL ); break;
	case ZTEST_WRITE_ON_FAIL: glDepthFunc( GL_GREATER ); break;
	default:
		FAIL_M(ssprintf("Invalid ZTestMode: %i", mode));
	}
	State::bZTestEnabled = (mode != ZTEST_OFF);
}





/*


void RageDisplay_Legacy::SetBlendMode( BlendMode mode )
{
	glEnable(GL_BLEND);

	if (glBlendEquation != nullptr)
	{
		if (mode == BLEND_INVERT_DEST)
			glBlendEquation( GL_FUNC_SUBTRACT );
		else if (mode == BLEND_SUBTRACT)
			glBlendEquation( GL_FUNC_REVERSE_SUBTRACT );
		else
			glBlendEquation( GL_FUNC_ADD );
	}

	int iSourceRGB, iDestRGB;
	int iSourceAlpha = GL_ONE, iDestAlpha = GL_ONE_MINUS_SRC_ALPHA;
	switch( mode )
	{
	case BLEND_NORMAL:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_ADD:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE;
		break;
	case BLEND_SUBTRACT:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_MODULATE:
		iSourceRGB = GL_ZERO; iDestRGB = GL_SRC_COLOR;
		break;
	case BLEND_COPY_SRC:
		iSourceRGB = GL_ONE; iDestRGB = GL_ZERO;
		iSourceAlpha = GL_ONE; iDestAlpha = GL_ZERO;
		break;
	case BLEND_ALPHA_MASK:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_SRC_ALPHA;
		break;
	case BLEND_ALPHA_KNOCK_OUT:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_ONE_MINUS_SRC_ALPHA;
		break;
	case BLEND_ALPHA_MULTIPLY:
		iSourceRGB = GL_SRC_ALPHA; iDestRGB = GL_ZERO;
		break;
	case BLEND_WEIGHTED_MULTIPLY:
		// output = 2*(dst*src).  0.5,0.5,0.5 is identity; darker colors darken the image,
		// and brighter colors lighten the image.
		iSourceRGB = GL_DST_COLOR; iDestRGB = GL_SRC_COLOR;
		break;
	case BLEND_INVERT_DEST:
		// out = src - dst.  The source color should almost always be #FFFFFF, to make it "1 - dst".
		iSourceRGB = GL_ONE; iDestRGB = GL_ONE;
		break;
	case BLEND_NO_EFFECT:
		iSourceRGB = GL_ZERO; iDestRGB = GL_ONE;
		iSourceAlpha = GL_ZERO; iDestAlpha = GL_ONE;
		break;
	DEFAULT_FAIL( mode );
	}

	if (GLEW_EXT_blend_equation_separate)
		glBlendFuncSeparateEXT( iSourceRGB, iDestRGB, iSourceAlpha, iDestAlpha );
	else
		glBlendFunc( iSourceRGB, iDestRGB );
}

bool RageDisplay_Legacy::IsZWriteEnabled() const
{
	bool a;
	glGetBooleanv( GL_DEPTH_WRITEMASK, (unsigned char*)&a );
	return a;
}


*/

void
RageDisplay_GLES2::ClearZBuffer()
{
	bool write = IsZWriteEnabled();
	SetZWrite( true );
	glClear( GL_DEPTH_BUFFER_BIT );
	SetZWrite( write );
}

void
RageDisplay_GLES2::SetCullMode( CullMode mode )
{
	if (mode != CULL_NONE)
		glEnable(GL_CULL_FACE);
	switch( mode )
	{
	case CULL_BACK:
		glCullFace( GL_BACK );
		break;
	case CULL_FRONT:
		glCullFace( GL_FRONT );
		break;
	case CULL_NONE:
		glDisable( GL_CULL_FACE );
		break;
	default:
		FAIL_M(ssprintf("Invalid CullMode: %i", mode));
	}
}

void
RageDisplay_GLES2::SetAlphaTest( bool b )
{
	if (State::bAlphaTestEnabled != b)
	{
		State::bAlphaTestEnabled = b;
		State::iSerial++;	// applied in the fragment shader
	}
}

void
RageDisplay_GLES2::SetMaterial(
	const RageColor &emissive,
	const RageColor &ambient,
	const RageColor &diffuse,
	const RageColor &specular,
	float shininess
	)
{
	if (State::bLighting)
	{
		State::matEmissive = emissive;
		State::matAmbient = ambient;
		State::matDiffuse = diffuse;
		State::matSpecular = specular;
		State::fMatShininess = shininess;
		State::iSerial++;
	}
	else
	{
		/* Without lighting, models still get basic color and transparency
		 * from the material, as a constant vertex color. */
		RageColor c = diffuse;
		c.r += emissive.r + ambient.r;
		c.g += emissive.g + ambient.g;
		c.b += emissive.b + ambient.b;
		State::constantColor = c;
	}
}

void
RageDisplay_GLES2::SetLineWidth(float fWidth)
{
	glLineWidth(fWidth);
}

void
RageDisplay_GLES2::SetPolygonMode(PolygonMode pm)
{
#if defined(SM_NATIVE_GLES2)
	// No glPolygonMode in OpenGL ES, so no wireframe.
#else
	GLenum m;
	switch (pm)
	{
	case POLYGON_FILL:	m = GL_FILL; break;
	case POLYGON_LINE:	m = GL_LINE; break;
	default:
		FAIL_M(ssprintf("Invalid PolygonMode: %i", pm));
	}
	glPolygonMode(GL_FRONT_AND_BACK, m);
#endif
}

void
RageDisplay_GLES2::SetLighting( bool b )
{
	if (State::bLighting == b)
		return;
	State::bLighting = b;
	State::iSerial++;
}

void
RageDisplay_GLES2::SetLightOff( int index )
{
	if (index < 0 || index >= State::MAX_LIGHTS)
		return;
	State::aLightEnabled[index] = false;
	State::iSerial++;
}

void
RageDisplay_GLES2::SetLightDirectional(
	int index,
	const RageColor &ambient,
	const RageColor &diffuse,
	const RageColor &specular,
	const RageVector3 &dir )
{
	if (index < 0 || index >= State::MAX_LIGHTS)
		return;
	State::aLightEnabled[index] = true;
	State::aLightAmbient[index] = ambient;
	State::aLightDiffuse[index] = diffuse;
	State::aLightSpecular[index] = specular;
	// The desktop renderer sets lights with an identity modelview, so the
	// direction is already in eye space.
	State::aLightDir[index] = dir;
	State::iSerial++;
}

void
RageDisplay_GLES2::SetSphereEnvironmentMapping( TextureUnit tu, bool b )
{
	if (tu >= NUM_SHADER_TEXTURE_UNITS || State::aSphereMap[tu] == b)
		return;
	State::aSphereMap[tu] = b;
	State::iSerial++;
}

void
RageDisplay_GLES2::SetCelShaded( int stage )
{
	// TODO
}

void
RageDisplay_GLES2::DrawQuadsInternal( const RageSpriteVertex v[], int iNumVerts )
{
	FlushState();
	// 16-bit indices reach 16384 quads per call; split larger batches.
	const int iMaxQuadsPerBatch = 16384;
	for( int iFirst = 0; iFirst < iNumVerts; iFirst += iMaxQuadsPerBatch * 4 )
	{
		const int iQuads = std::min( (iNumVerts - iFirst) / 4, iMaxQuadsPerBatch );
		SetupSpriteVertices( v + iFirst );
		glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
		glDrawElements( GL_TRIANGLES, iQuads * 6, GL_UNSIGNED_SHORT, GetQuadIndices(iQuads) );
	}
}

void
RageDisplay_GLES2::DrawQuadStripInternal( const RageSpriteVertex v[], int iNumVerts )
{
	// A quad strip covers the same area as a triangle strip over the same vertices.
	FlushState();
	SetupSpriteVertices( v );
	glDrawArrays( GL_TRIANGLE_STRIP, 0, iNumVerts );
}

void
RageDisplay_GLES2::DrawFanInternal( const RageSpriteVertex v[], int iNumVerts )
{
	FlushState();
	SetupSpriteVertices( v );
	glDrawArrays( GL_TRIANGLE_FAN, 0, iNumVerts );
}

void
RageDisplay_GLES2::DrawStripInternal( const RageSpriteVertex v[], int iNumVerts )
{
	FlushState();
	SetupSpriteVertices( v );
	glDrawArrays( GL_TRIANGLE_STRIP, 0, iNumVerts );
}

void
RageDisplay_GLES2::DrawTrianglesInternal( const RageSpriteVertex v[], int iNumVerts )
{
	FlushState();
	SetupSpriteVertices( v );
	glDrawArrays( GL_TRIANGLES, 0, iNumVerts );
}

void
RageDisplay_GLES2::DrawCompiledGeometryInternal( const RageCompiledGeometry *p, int
	iMeshIndex )
{
	FlushState();
	p->Draw( iMeshIndex );
}

void
RageDisplay_GLES2::DrawLineStripInternal( const RageSpriteVertex v[], int iNumVerts, float LineWidth )
{
	// ES has no smooth lines or points; the generic polygon version looks right.
	RageDisplay::DrawLineStripInternal( v, iNumVerts, LineWidth );
}

// Is this even used?
void
RageDisplay_GLES2::DrawSymmetricQuadStripInternal( const RageSpriteVertex v[], int iNumVerts )
{
	int iNumPieces = (iNumVerts-3)/3;
	int iNumTriangles = iNumPieces*4;
	int iNumIndices = iNumTriangles*3;

	// make a temporary index buffer
	static std::vector<std::uint16_t> vIndices;
	unsigned uOldSize = vIndices.size();
	unsigned uNewSize = std::max(uOldSize,(unsigned)iNumIndices);
	vIndices.resize( uNewSize );
	for( std::uint16_t i=(std::uint16_t)uOldSize/12; i<(std::uint16_t)iNumPieces; i++ )
	{
		// { 1, 3, 0 } { 1, 4, 3 } { 1, 5, 4 } { 1, 2, 5 }
		vIndices[i*12+0] = i*3+1;
		vIndices[i*12+1] = i*3+3;
		vIndices[i*12+2] = i*3+0;
		vIndices[i*12+3] = i*3+1;
		vIndices[i*12+4] = i*3+4;
		vIndices[i*12+5] = i*3+3;
		vIndices[i*12+6] = i*3+1;
		vIndices[i*12+7] = i*3+5;
		vIndices[i*12+8] = i*3+4;
		vIndices[i*12+9] = i*3+1;
		vIndices[i*12+10] = i*3+2;
		vIndices[i*12+11] = i*3+5;
	}

	FlushState();
	SetupSpriteVertices( v );
	glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
	glDrawElements( GL_TRIANGLES, iNumIndices, GL_UNSIGNED_SHORT, vIndices.data() );
}

bool
RageDisplay_GLES2::SupportsSurfaceFormat( RagePixelFormat pixfmt )
{
	switch (g_GLPixFmtInfo[pixfmt].type)
	{
	case GL_UNSIGNED_SHORT_1_5_5_5_REV:
		return false;
		//return GLEW_EXT_bgra && g_bReversePackedPixelsWorks;
	default:
		// ES2 can't convert formats while uploading, so surfaces need a
		// texture format we can use directly.
		return SupportsTextureFormat( pixfmt );
	}
}

/* Bind the program for the current effect and upload any state it hasn't
 * seen yet.  Called right before every draw. */
void
RageDisplay_GLES2::FlushState()
{
	Program *pProg = &g_MainProgram;
	if (g_CurrentEffect != EffectMode_Normal && g_EffectPrograms[g_CurrentEffect].hProgram != 0)
		pProg = &g_EffectPrograms[g_CurrentEffect];

	if (pProg != g_pCurrentProgram)
	{
		glUseProgram( pProg->hProgram );
		g_pCurrentProgram = pProg;
	}

	SendCurrentMatrices();

	if (pProg->iUploadedSerial == State::iSerial)
		return;
	pProg->iUploadedSerial = State::iSerial;

	if (pProg->uLighting != -1) glUniform1i( pProg->uLighting, State::bLighting );
	if (pProg->uSphereMap0 != -1) glUniform1i( pProg->uSphereMap0, State::aSphereMap[0] );
	if (pProg->uSphereMap1 != -1) glUniform1i( pProg->uSphereMap1, State::aSphereMap[1] );
	if (pProg->uTexMode0 != -1) glUniform1i( pProg->uTexMode0, GetTexModeUniform(0) );
	if (pProg->uTexMode1 != -1) glUniform1i( pProg->uTexMode1, GetTexModeUniform(1) );
	if (pProg->uAlphaTest != -1) glUniform1i( pProg->uAlphaTest, State::bAlphaTestEnabled );

	if (State::bLighting)
	{
		ColorUniform( pProg->uMatEmissive, State::matEmissive );
		ColorUniform( pProg->uMatAmbient, State::matAmbient );
		ColorUniform( pProg->uMatDiffuse, State::matDiffuse );
		ColorUniform( pProg->uMatSpecular, State::matSpecular );
		if (pProg->uMatShininess != -1) glUniform1f( pProg->uMatShininess, State::fMatShininess );

		const int n = State::MAX_LIGHTS;
		GLint aEnabled[n];
		GLfloat aAmbient[n*4], aDiffuse[n*4], aSpecular[n*4], aDir[n*3];
		for( int i = 0; i < n; ++i )
		{
			aEnabled[i] = State::aLightEnabled[i];
			memcpy( &aAmbient[i*4], &State::aLightAmbient[i].r, sizeof(float)*4 );
			memcpy( &aDiffuse[i*4], &State::aLightDiffuse[i].r, sizeof(float)*4 );
			memcpy( &aSpecular[i*4], &State::aLightSpecular[i].r, sizeof(float)*4 );
			aDir[i*3+0] = State::aLightDir[i].x;
			aDir[i*3+1] = State::aLightDir[i].y;
			aDir[i*3+2] = State::aLightDir[i].z;
		}
		if (pProg->uLightEnabled != -1) glUniform1iv( pProg->uLightEnabled, n, aEnabled );
		if (pProg->uLightAmbient != -1) glUniform4fv( pProg->uLightAmbient, n, aAmbient );
		if (pProg->uLightDiffuse != -1) glUniform4fv( pProg->uLightDiffuse, n, aDiffuse );
		if (pProg->uLightSpecular != -1) glUniform4fv( pProg->uLightSpecular, n, aSpecular );
		if (pProg->uLightDir != -1) glUniform3fv( pProg->uLightDir, n, aDir );
	}

	if (pProg->uTextureWidth != -1 || pProg->uTextureHeight != -1)
	{
		auto it = g_Textures.find( static_cast<GLuint>(State::aTextures[0]) );
		const bool bFound = it != g_Textures.end();
		if (pProg->uTextureWidth != -1)
			glUniform1i( pProg->uTextureWidth, bFound ? it->second.iWidth : 1 );
		if (pProg->uTextureHeight != -1)
			glUniform1i( pProg->uTextureHeight, bFound ? it->second.iHeight : 1 );
	}
}

void
RageDisplay_GLES2::SendCurrentMatrices()
{
	RageMatrix projection;
	RageMatrixMultiply( &projection, GetCentering(), GetProjectionTop() );
	if (State::bInvertY)
	{
		RageMatrix flip;
		RageMatrixScale( &flip, +1, -1, +1 );
		RageMatrixMultiply( &projection, &flip, &projection );
	}

	// OpenGL has just "modelView", whereas D3D has "world" and "view"
	RageMatrix modelView;
	RageMatrixMultiply( &modelView, GetViewTop(), GetWorldTop() );

	const Program *pProg = g_pCurrentProgram;
	glUniformMatrix4fv( pProg->uProjection, 1, GL_FALSE, (const float*)&projection );
	glUniformMatrix4fv( pProg->uModelView, 1, GL_FALSE, (const float*)&modelView );
	glUniformMatrix4fv( pProg->uTextureMatrix, 1, GL_FALSE, (const float*)GetTextureTop() );
}

void
RageDisplay_GLES2::SetupSpriteVertices( const RageSpriteVertex v[] )
{
	const GLsizei iStride = sizeof(RageSpriteVertex);
	const std::uint8_t *pBase = reinterpret_cast<const std::uint8_t*>( v );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	glEnableVertexAttribArray( ATTR_POSITION );
	glVertexAttribPointer( ATTR_POSITION, 3, GL_FLOAT, GL_FALSE, iStride, pBase + offsetof(RageSpriteVertex, p) );
	glEnableVertexAttribArray( ATTR_COLOR );
	glVertexAttribPointer( ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, iStride, pBase + offsetof(RageSpriteVertex, c) );
	glEnableVertexAttribArray( ATTR_TEXCOORD );
	glVertexAttribPointer( ATTR_TEXCOORD, 2, GL_FLOAT, GL_FALSE, iStride, pBase + offsetof(RageSpriteVertex, t) );
	glEnableVertexAttribArray( ATTR_NORMAL );
	glVertexAttribPointer( ATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, iStride, pBase + offsetof(RageSpriteVertex, n) );
	glDisableVertexAttribArray( ATTR_TEXMATRIXSCALE );
	glVertexAttrib2f( ATTR_TEXMATRIXSCALE, 1, 1 );
}

void
RageDisplay_GLES2::SetEffectMode( EffectMode effect )
{
	if (g_CurrentEffect == effect)
		return;
	g_CurrentEffect = effect;
	State::iSerial++;
}

bool
RageDisplay_GLES2::IsEffectModeSupported( EffectMode effect )
{
	if (effect == EffectMode_Normal)
		return true;
	if (effect < 0 || effect >= NUM_EffectMode)
		return false;
	return g_EffectPrograms[effect].hProgram != 0;
}

RageSurface*
RageDisplay_GLES2::GetTexture( std::uintptr_t iTexture )
{
	if (iTexture == 0)
		return nullptr;
	auto it = g_Textures.find( static_cast<GLuint>(iTexture) );
	if (it == g_Textures.end())
		return nullptr;

	/* ES2 can't read textures directly; attach it to a framebuffer. */
	const TextureInfo &info = it->second;
	const RagePixelFormatDesc &desc = PIXEL_FORMAT_DESC[RagePixelFormat_RGBA8];
	RageSurface *pImage = CreateSurface( info.iWidth, info.iHeight, desc.bpp,
		desc.masks[0], desc.masks[1], desc.masks[2], desc.masks[3] );

	GLint iPrevFBO = 0;
	glGetIntegerv( GL_FRAMEBUFFER_BINDING, &iPrevFBO );
	GLuint iFBO = 0;
	glGenFramebuffers( 1, &iFBO );
	glBindFramebuffer( GL_FRAMEBUFFER, iFBO );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, static_cast<GLuint>(iTexture), 0 );
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
	{
		glPixelStorei( GL_PACK_ALIGNMENT, 1 );
		glReadPixels( 0, 0, info.iWidth, info.iHeight, GL_RGBA, GL_UNSIGNED_BYTE, pImage->pixels );
	}
	glBindFramebuffer( GL_FRAMEBUFFER, iPrevFBO );
	glDeleteFramebuffers( 1, &iFBO );
	return pImage;
}

std::uintptr_t
RageDisplay_GLES2::CreateRenderTarget( const RenderTargetParam &param, int &iTextureWidthOut, int &iTextureHeightOut )
{
	RenderTargetFBO *pTarget = new RenderTargetFBO;
	pTarget->param = param;

	const int iTextureWidth = power_of_two( param.iWidth );
	const int iTextureHeight = power_of_two( param.iHeight );
	iTextureWidthOut = iTextureWidth;
	iTextureHeightOut = iTextureHeight;

	SetTextureUnit( TextureUnit_1 );
	glGenTextures( 1, &pTarget->iTexture );
	glBindTexture( GL_TEXTURE_2D, pTarget->iTexture );
	// Float targets need extensions ES2 may not have; 8-bit is fine for SM's uses.
	const GLenum format = param.bWithAlpha ? GL_RGBA : GL_RGB;
	glTexImage2D( GL_TEXTURE_2D, 0, format, iTextureWidth, iTextureHeight, 0, format, GL_UNSIGNED_BYTE, nullptr );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );

	TextureInfo &info = g_Textures[pTarget->iTexture];
	info.iWidth = iTextureWidth;
	info.iHeight = iTextureHeight;

	GLint iPrevFBO = 0;
	glGetIntegerv( GL_FRAMEBUFFER_BINDING, &iPrevFBO );
	glGenFramebuffers( 1, &pTarget->iFramebuffer );
	glBindFramebuffer( GL_FRAMEBUFFER, pTarget->iFramebuffer );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pTarget->iTexture, 0 );

	if (param.bWithDepthBuffer)
	{
		glGenRenderbuffers( 1, &pTarget->iDepthBuffer );
		glBindRenderbuffer( GL_RENDERBUFFER, pTarget->iDepthBuffer );
		glRenderbufferStorage( GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, iTextureWidth, iTextureHeight );
		glFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, pTarget->iDepthBuffer );
	}

	GLenum status = glCheckFramebufferStatus( GL_FRAMEBUFFER );
	if (status != GL_FRAMEBUFFER_COMPLETE)
		LOG->Warn( "Render target %dx%d is incomplete: 0x%x", iTextureWidth, iTextureHeight, status );

	glBindFramebuffer( GL_FRAMEBUFFER, iPrevFBO );
	glBindTexture( GL_TEXTURE_2D, static_cast<GLuint>(State::aTextures[TextureUnit_1]) );

	std::uintptr_t iHandle = pTarget->iTexture;
	ASSERT( g_RenderTargets.find(iHandle) == g_RenderTargets.end() );
	g_RenderTargets[iHandle] = pTarget;
	return iHandle;
}

std::uintptr_t
RageDisplay_GLES2::GetRenderTarget()
{
	for( auto &rt : g_RenderTargets )
		if (rt.second == g_pCurrentRenderTarget)
			return rt.first;
	return 0;
}

void
RageDisplay_GLES2::SetRenderTarget( std::uintptr_t iTexture, bool bPreserveTexture )
{
	if (iTexture == 0)
	{
		State::bInvertY = false;
		glFrontFace( GL_CCW );

		/* Pop matrixes affected by SetDefaultRenderStates. */
		DISPLAY->CameraPopMatrix();

		glBindFramebuffer( GL_FRAMEBUFFER, 0 );
		SetMainViewport();
		g_pCurrentRenderTarget = nullptr;
		return;
	}

	/* If we already had a render target, disable it. */
	if (g_pCurrentRenderTarget != nullptr)
		SetRenderTarget( 0, true );

	auto it = g_RenderTargets.find( iTexture );
	ASSERT( it != g_RenderTargets.end() );
	RenderTargetFBO *pTarget = it->second;
	glBindFramebuffer( GL_FRAMEBUFFER, pTarget->iFramebuffer );
	g_pCurrentRenderTarget = pTarget;

	glViewport( 0, 0, pTarget->param.iWidth, pTarget->param.iHeight );

	/* Textures are addressed bottom-up; flip so the result isn't upside down.
	 * Flipping reverses the winding order. */
	State::bInvertY = true;
	glFrontFace( GL_CW );

	/* The render target may be in a different OpenGL context, so re-send
	 * state.  Push matrixes affected by SetDefaultRenderStates. */
	DISPLAY->CameraPushMatrix();
	SetDefaultRenderStates();

	glClearColor( 0, 0, 0, 0 );
	SetZWrite( true );

	/* If bPreserveTexture is false, clear the render target.  Only clear the depth
	 * buffer if the target has one; otherwise we're clearing the real depth buffer. */
	if (!bPreserveTexture)
	{
		GLbitfield iBits = GL_COLOR_BUFFER_BIT;
		if (pTarget->param.bWithDepthBuffer)
			iBits |= GL_DEPTH_BUFFER_BIT;
		glClear( iBits );
	}
}

/*
 * Copyright (c) 2012 Colby Klein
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
