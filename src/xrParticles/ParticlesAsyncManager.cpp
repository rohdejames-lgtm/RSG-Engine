#include "stdafx.h"
#include "ParticlesAsyncManager.h"

#include "../Include/xrRender/ParticleCustom.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../xrEngine/IGame_Persistent.h"

static CParticlesAsync Instance;

void CParticlesAsync::Play()
{
	if (DevicePtr && !Device.ParticleWorkerCallback)
		Device.ParticleWorkerCallback.bind(&CParticlesAsync::Start);

	if (!psDeviceFlags.test(mtParticles))
	{
		Instance.Start();
	}
}

void CParticlesAsync::Start()
{
	Instance.IsStarted = true;

	{
		PROF_EVENT("Particle Update", PROF_CAT(VFX));
        auto& active = g_pGamePersistent->ps_active;
        const auto update = [&active](size_t i)
        {
            if (!active[i]->m_bDead)
                Instance.UpdateParticle(active[i]);
        };

        // A handful of systems costs less than handing them out
        if (mt_particles_split && active.size() >= 16)
            xr_parallel_for(size_t(0), size_t(active.size()), update);
        else
            for (size_t i = 0; i < active.size(); ++i)
                update(i);
    }

    PROF_EVENT("Particle Shedule", PROF_CAT(VFX));
    for (intrusive_ptr<CPS_Instance>& particle : g_pGamePersistent->ps_active)
	{
		particle->Update(Device.dwTimeDelta);
	}

	Instance.IsStarted = false;
	Instance.FinishedFrame.store(Device.dwFrame, std::memory_order_release);
}

bool CParticlesAsync::Finished()
{
	return Instance.FinishedFrame.load(std::memory_order_acquire) == Device.dwFrame;
}

void CParticlesAsync::Wait()
{
	if (psDeviceFlags.test(mtParticles))
	{
		PROF_EVENT("Particles Wait", PROF_CAT(Wait));
		Device.particle_task.wait();
	}
}

void CParticlesAsync::ForceUpdate(intrusive_ptr<CPS_Instance> Obj)
{
	if (!Instance.IsStarted)
		return;

	Instance.UpdateParticle(Obj);
}

bool CParticlesAsync::NeedForceUpdate()
{
	return Instance.IsStarted;
}

CParticlesAsync::CParticlesAsync()
{
	if (!DevicePtr)
		return;

	if (g_dedicated_server)
		return;

    Device.ParticleWorkerCallback.bind(&CParticlesAsync::Start);
}

void CParticlesAsync::UpdateParticle(intrusive_ptr<CPS_Instance> particle) const
{
	u32 dt = Device.dwTimeGlobal - particle->dwLastTime;
	IParticleCustom* V = smart_cast<IParticleCustom*>(particle->renderable.visual);

	if (V == nullptr)
		return;

	PROF_EVENT("Particle OnFrame", PROF_CAT(VFX));
	V->OnFrame(dt);

	particle->dwLastTime = Device.dwTimeGlobal;
}
