#include "stdafx.h"
#include "dx10SamplerStateCache.h"

#include "../dx10StateUtils.h"

using dx10StateUtils::operator==;

dx10SamplerStateCache SSManager;

dx10SamplerStateCache::dx10SamplerStateCache():
	m_uiMaxAnisotropy(1), m_uiMipLODBias(0.0f)
{
	m_StateArray.reserve(MaxStates);
	ResetDeviceState();
}

dx10SamplerStateCache::~dx10SamplerStateCache()
{
	ClearStateArray();
}

dx10SamplerStateCache::SHandle dx10SamplerStateCache::GetState(D3D_SAMPLER_DESC& desc)
{
	SHandle hResult;
	std::lock_guard<std::mutex> lock(m_Lock);

	//	MaxAnisitropy is reset by ValidateState if not aplicable
	//	to the filter mode used.
	desc.MaxAnisotropy = m_uiMaxAnisotropy;
	desc.MipLODBias = m_uiMipLODBias;
	dx10StateUtils::ValidateState(desc);

	u32 crc = dx10StateUtils::GetHash(desc);

	hResult = FindState(desc, crc);

	if (hResult == hInvalidHandle)
	{
		StateRecord rec;
		rec.m_crc = crc;
		rec.m_pState = nullptr;
		CreateState(desc, &rec.m_pState);
		rec.m_Variants.push_back({m_uiMaxAnisotropy, m_uiMipLODBias, rec.m_pState});
		hResult = m_StateArray.size();
		R_ASSERT2(hResult < MaxStates, "too many different texture samplers");
		m_StateArray.push_back(rec);
	}

	return hResult;
}

void dx10SamplerStateCache::CreateState(StateDecs desc, IDeviceState** ppIState)
{
	CHK_DX(HW.pDevice->CreateSamplerState( &desc, ppIState));
}

dx10SamplerStateCache::SHandle dx10SamplerStateCache::FindState(const StateDecs& desc, u32 StateCRC)
{
	u32 res = 0xffffffff;
	u32 i = 0;
	for (; i < m_StateArray.size(); ++i)
	{
		if (m_StateArray[i].m_crc == StateCRC)
		{
			StateDecs descCandidate;
			m_StateArray[i].m_pState->GetDesc(&descCandidate);
			if (descCandidate == desc)
				//return i;
				//	TEST
			{
				//return i;
				res = i;
				break;
			}
			//else
			//{
			//	VERIFY(0);
			//}
		}
	}

	return res != 0xffffffff ? i : (u32)hInvalidHandle;
}

void dx10SamplerStateCache::ClearStateArray()
{
	std::lock_guard<std::mutex> lock(m_Lock);
	for (u32 i = 0; i < m_StateArray.size(); ++i)
	{
		for (StateVariant& variant : m_StateArray[i].m_Variants)
			_RELEASE(variant.m_pState);
		m_StateArray[i].m_pState = nullptr;
	}

	m_StateArray.clear_not_free();
}

void dx10SamplerStateCache::PrepareSamplerStates(
	HArray& samplers,
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
	SHandle pCurrentState[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
	u32& uiMin,
	u32& uiMax
) const
{
	//	It seems that sizeof pSS is 4 wor win32!
	ZeroMemory(pSS, sizeof(pSS[0])*D3D_COMMONSHADER_SAMPLER_SLOT_COUNT);

	for (u32 i = 0; i < samplers.size(); ++i)
	{
		if (samplers[i] != hInvalidHandle)
		{
			VERIFY(samplers[i]<m_StateArray.size());
			pSS[i] = m_StateArray[samplers[i]].m_pState;
		}
	}

	uiMin = 0;
	uiMax = D3D_COMMONSHADER_SAMPLER_SLOT_COUNT - 1;
}

void dx10SamplerStateCache::VSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aVSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->VSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::PSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aPSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->PSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::GSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aGSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->GSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

#ifdef USE_DX11
void dx10SamplerStateCache::HSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aHSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->HSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::DSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aDSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->DSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::CSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aCSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->CSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}
#endif


// Puts the sampler for the current anisotropy and mip bias in use in every record. Anisotropy changes twice a
// frame (the scene pass switches it on and off): this used to release and create every sampler each time, which
// cost time and pulled samplers away from command lists being recorded on other threads. Now each one is made
// once and kept, so a recording thread always reads a living sampler
void dx10SamplerStateCache::SelectVariants()
{
	for (u32 i = 0; i < m_StateArray.size(); ++i)
	{
		StateRecord& rec = m_StateArray[i];
		if (!rec.m_pState)
			continue;

		IDeviceState* found = nullptr;
		for (const StateVariant& variant : rec.m_Variants)
		{
			if (variant.m_uiMaxAnisotropy == m_uiMaxAnisotropy && variant.m_uiMipLODBias == m_uiMipLODBias)
			{
				found = variant.m_pState;
				break;
			}
		}

		if (!found)
		{
			StateDecs desc;
			rec.m_pState->GetDesc(&desc);

			//	MaxAnisitropy is reset by ValidateState if not aplicable
			//	to the filter mode used.
			//	Reason: all checks for aniso applicability are done
			//	in ValidateState.
			desc.MaxAnisotropy = m_uiMaxAnisotropy;
			desc.MipLODBias = m_uiMipLODBias;
			dx10StateUtils::ValidateState(desc);
			CreateState(desc, &found);
			if (!found)
				continue;
			rec.m_Variants.push_back({m_uiMaxAnisotropy, m_uiMipLODBias, found});
		}

		rec.m_pState = found;
	}
}

void dx10SamplerStateCache::SetMaxAnisotropy(u32 uiMaxAniso)
{
	std::lock_guard<std::mutex> lock(m_Lock);
	clamp(uiMaxAniso, (u32)1, (u32)16);

	if (m_uiMaxAnisotropy == uiMaxAniso)
		return;

	m_uiMaxAnisotropy = uiMaxAniso;
	SelectVariants();
}

void dx10SamplerStateCache::SetMipLODBias(float uiMipLODBias)
{
    if (ps_ssfx_upscaler != Device.Upscalers::NONE)
    {
        if (ps_ssfx_upscaler_automipmap)
        {
            // Formula from the DLSS/FSR programming guide
            uiMipLODBias = log2(float(Device.Real_Width) / Device.Target_Width) - 1.0f;
            Msg("- UPSCALING : Auto Mip-Map Bias [ %f ]", uiMipLODBias);
        }
        else
            Msg("- UPSCALING : Auto Mip-Map disabled by command.");
    }

    std::lock_guard<std::mutex> lock(m_Lock);

    if (m_uiMipLODBias == uiMipLODBias)
        return;

    m_uiMipLODBias = uiMipLODBias;
    SelectVariants();
}


void dx10SamplerStateCache::ResetDeviceState()
{
	for (int i = 0; i < sizeof(m_aPSSamplers) / sizeof(m_aPSSamplers[0]); ++i)
	{
		m_aPSSamplers[i] = (SHandle)hInvalidHandle;
		m_aVSSamplers[i] = (SHandle)hInvalidHandle;
		m_aGSSamplers[i] = (SHandle)hInvalidHandle;
#ifdef USE_DX11
		m_aHSSamplers[i] = (SHandle)hInvalidHandle;
		m_aDSSamplers[i] = (SHandle)hInvalidHandle;
		m_aCSSamplers[i] = (SHandle)hInvalidHandle;
#endif
	}
}
