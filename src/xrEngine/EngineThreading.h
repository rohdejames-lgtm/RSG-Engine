#pragma once

namespace XRay::Engine
{
	void PreRenderThread();
	void ParticleThread();
    void PreRenderPostTransformsThread();
	void CalculateBonesThread();
	void GameThread();
}
