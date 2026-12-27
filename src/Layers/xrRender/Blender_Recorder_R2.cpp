#include "stdafx.h"
#pragma hdrstop

#include "ResourceManager.h"
#include "blenders\Blender_Recorder.h"
#include "blenders\Blender.h"

#include "dxRenderDeviceRender.h"
#include "CopyReaders.h"

void fix_texture_name(LPSTR fn);

#ifdef USE_DX11
// See CopyReaders.h. Who is known to read a copy is drawn only at a time the engine knows:
// - position and heat: the passes of night vision and heat vision (r__nightvision, r__heatvision above 0), the
//   glass of a 3D scope (scopelense(3), in mapScopeHUDFix) and the pass that packs the copy itself. The pass of
//   the 2D scope is drawn whenever r__fakescope is on, so it counts as a reader of every frame if it binds one.
// - scope depth: the glass of a 3D scope (scopelense(2) and (3)). The last pass of the frame binds it by name,
//   by then the engine has filled the texture anew wherever Screen Space Shaders are installed.
static void note_copy_readers(const STextureList& textures, LPCSTR ps, u32 scope_lense)
{
	if (!ps)
		ps = "";
	u32 found = 0;
	for (const auto& stage : textures)
	{
		const CTexture* texture = stage.second._get();
		LPCSTR name = texture ? texture->cName.c_str() : nullptr;
		if (!name || name[0] != '$')
			continue;
		if (0 == stricmp(name, "$user$upscaled_pos") || 0 == stricmp(name, "$user$upscaled_heat"))
		{
			if (0 == strncmp(ps, "ssfx_upscale_pos", 16) || 0 == strncmp(ps, "nightvision", 11)
				|| 0 == strncmp(ps, "heatvision", 10) || scope_lense == 3)
				continue;
			found |= 0 == strncmp(ps, "fakescope", 9) ? CopyReaders::pos_fakescope : CopyReaders::pos_other;
		}
		else if (0 == stricmp(name, "$user$temp_zb"))
		{
			if (scope_lense >= 2)
				continue;
			found |= 0 == strncmp(ps, "combine_2", 9) ? CopyReaders::zb_combine : CopyReaders::zb_other;
		}
	}
	if (!found)
		return;
	const u32 before = CopyReaders::seen.fetch_or(found);
	if (found & ~before & (CopyReaders::pos_other | CopyReaders::zb_other))
		Msg("* shader '%s' reads a copy of the frame that is made for scopes and night vision: it is made in every frame now (r2_ssfx_pos_when_read, r2_copies_when_read)", ps);
}
#endif

void CBlender_Compile::r_Pass(LPCSTR _vs, LPCSTR _ps, bool bFog, BOOL bZtest, BOOL bZwrite, BOOL bABlend,
                              D3DBLEND abSRC, D3DBLEND abDST, BOOL aTest, u32 aRef)
{
	RS.Invalidate();
	ctable.clear();
	passTextures.clear();
	passMatrices.clear();
	passConstants.clear();
	dwStage = 0;

	// Setup FF-units (Z-buffer, blender)
	PassSET_ZB(bZtest, bZwrite);
	PassSET_Blend(bABlend, abSRC, abDST, aTest, aRef);
	PassSET_LightFog(FALSE, bFog);

	// Create shaders
	SPS* ps = DEV->_CreatePS(_ps);
	SVS* vs = DEV->_CreateVS(_vs);
	dest.ps = ps;
	dest.vs = vs;
#if defined(USE_DX10) || defined(USE_DX11)
	SGS* gs = DEV->_CreateGS("null");
	dest.gs = gs;
#	ifdef USE_DX11
	dest.hs = DEV->_CreateHS("null");
	dest.ds = DEV->_CreateDS("null");
	dest.cs = DEV->_CreateCS("null");
#	endif
#endif	//	USE_DX10
	ctable.merge(&ps->constants);
	ctable.merge(&vs->constants);

	// Last Stage - disable
	if (0 == stricmp(_ps, "null"))
	{
		RS.SetTSS(0, D3DTSS_COLOROP, D3DTOP_DISABLE);
		RS.SetTSS(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	}
}

void CBlender_Compile::r_Constant(LPCSTR name, R_constant_setup* s)
{
	R_ASSERT(s);
	R_constant* C = ctable.get(name);
	if (C) C->handler = s;
}

void CBlender_Compile::r_ColorWriteEnable(bool cR, bool cG, bool cB, bool cA)
{
	BYTE Mask = 0;
	Mask |= cR ? D3DCOLORWRITEENABLE_RED : 0;
	Mask |= cG ? D3DCOLORWRITEENABLE_GREEN : 0;
	Mask |= cB ? D3DCOLORWRITEENABLE_BLUE : 0;
	Mask |= cA ? D3DCOLORWRITEENABLE_ALPHA : 0;

	RS.SetRS(D3DRS_COLORWRITEENABLE, Mask);
	RS.SetRS(D3DRS_COLORWRITEENABLE1, Mask);
	RS.SetRS(D3DRS_COLORWRITEENABLE2, Mask);
	RS.SetRS(D3DRS_COLORWRITEENABLE3, Mask);
}

#if !defined(USE_DX10) && !defined(USE_DX11)
u32 CBlender_Compile::i_Sampler(LPCSTR _name) const
{
	//
	string256 name;
	xr_strcpy(name, _name);
	//. andy	if (strext(name)) *strext(name)=0;
	fix_texture_name(name);

	// Find index
	R_constant* C = ctable.get(name);
	if (!C) return u32(-1);

	R_ASSERT(C->type == RC_sampler);
	u32 stage = C->samp.index;

	// Create texture
	// while (stage>=passTextures.size())	passTextures.push_back		(NULL);
	return stage;
}

void CBlender_Compile::i_Texture(u32 s, LPCSTR name)
{
	if (name) passTextures.push_back(mk_pair(s, ref_texture(DEV->_CreateTexture(name))));
}

void CBlender_Compile::i_Projective(u32 s, bool b)
{
	if (b) RS.SetTSS(s, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE | D3DTTFF_PROJECTED);
	else RS.SetTSS(s, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

void CBlender_Compile::i_Address(u32 s, u32 address)
{
	RS.SetSAMP(s, D3DSAMP_ADDRESSU, address);
	RS.SetSAMP(s, D3DSAMP_ADDRESSV, address);
	RS.SetSAMP(s, D3DSAMP_ADDRESSW, address);
}

void CBlender_Compile::i_BorderColor(u32 s, u32 color)
{
	RS.SetSAMP(s, D3DSAMP_BORDERCOLOR, color);
}

void CBlender_Compile::i_Filter_Min(u32 s, u32 f)
{
	RS.SetSAMP(s, D3DSAMP_MINFILTER, f);
}

void CBlender_Compile::i_Filter_Mip(u32 s, u32 f)
{
	RS.SetSAMP(s, D3DSAMP_MIPFILTER, f);
}

void CBlender_Compile::i_Filter_Mag(u32 s, u32 f)
{
	RS.SetSAMP(s, D3DSAMP_MAGFILTER, f);
}

void CBlender_Compile::i_Filter(u32 s, u32 _min, u32 _mip, u32 _mag)
{
	i_Filter_Min(s, _min);
	i_Filter_Mip(s, _mip);
	i_Filter_Mag(s, _mag);
}

u32 CBlender_Compile::r_Sampler(LPCSTR _name, LPCSTR texture, bool b_ps1x_ProjectiveDivide, u32 address, u32 fmin,
                                u32 fmip, u32 fmag)
{
	dwStage = i_Sampler(_name);
	if (u32(-1) != dwStage)
	{
		i_Texture(dwStage, texture);

		// force ANISO-TF for "s_base"
		if ((0 == xr_strcmp(_name, "s_base")) && (fmin == D3DTEXF_LINEAR))
		{
			fmin = D3DTEXF_ANISOTROPIC;
			fmag = D3DTEXF_ANISOTROPIC;
		}

		if (0 == xr_strcmp(_name, "s_base_hud"))
		{
			fmin = D3DTEXF_GAUSSIANQUAD;
			//D3DTEXF_PYRAMIDALQUAD; //D3DTEXF_ANISOTROPIC; //D3DTEXF_LINEAR; //D3DTEXF_POINT; //D3DTEXF_NONE
			fmag = D3DTEXF_GAUSSIANQUAD;
			//D3DTEXF_PYRAMIDALQUAD; //D3DTEXF_ANISOTROPIC; //D3DTEXF_LINEAR; //D3DTEXF_POINT; //D3DTEXF_NONE; 
		}

		if ((0 == xr_strcmp(_name, "s_detail")) && (fmin == D3DTEXF_LINEAR))
		{
			fmin = D3DTEXF_ANISOTROPIC;
			fmag = D3DTEXF_ANISOTROPIC;
		}

		// Sampler states
		i_Address(dwStage, address);
		i_Filter(dwStage, fmin, fmip, fmag);
		//.i_Filter				(dwStage,D3DTEXF_POINT,D3DTEXF_POINT,D3DTEXF_POINT); // show pixels
		if (dwStage < 4) i_Projective(dwStage, b_ps1x_ProjectiveDivide);
	}
	return dwStage;
}

void CBlender_Compile::r_Sampler_rtf(LPCSTR name, LPCSTR texture, bool b_ps1x_ProjectiveDivide)
{
	r_Sampler(name, texture, b_ps1x_ProjectiveDivide, D3DTADDRESS_CLAMP, D3DTEXF_POINT, D3DTEXF_NONE, D3DTEXF_POINT);
}

void CBlender_Compile::r_Sampler_clf(LPCSTR name, LPCSTR texture, bool b_ps1x_ProjectiveDivide)
{
	r_Sampler(name, texture, b_ps1x_ProjectiveDivide, D3DTADDRESS_CLAMP, D3DTEXF_LINEAR, D3DTEXF_NONE, D3DTEXF_LINEAR);
}

void CBlender_Compile::r_Sampler_clw(LPCSTR name, LPCSTR texture, bool b_ps1x_ProjectiveDivide)
{
	u32 s = r_Sampler(name, texture, b_ps1x_ProjectiveDivide, D3DTADDRESS_CLAMP, D3DTEXF_LINEAR, D3DTEXF_NONE,
	                  D3DTEXF_LINEAR);
	if (u32(-1) != s) RS.SetSAMP(s, D3DSAMP_ADDRESSW, D3DTADDRESS_WRAP);
}

void CBlender_Compile::r_End()
{
	SetMapping();
	dest.constants = DEV->_CreateConstantTable(ctable);
	dest.state = DEV->_CreateState(RS.GetContainer());
	dest.T = DEV->_CreateTextureList(passTextures);
	dest.C = 0;
#ifdef _EDITOR
	dest.M					= 0;
#endif
#ifdef USE_DX11
	note_copy_readers(passTextures, dest.ps._get() ? dest.ps->cName.c_str() : nullptr, SH->flags.iScopeLense);
#endif
	SH->passes.push_back(DEV->_CreatePass(dest));
}
#endif	//	USE_DX10
