#pragma once
#include <atomic>
#include "../xrGame/ParticlesObject.h"

class CPS_Instance;

class CParticlesAsync
{
public:
	static void Play();
	static void Wait();
	// Main thread: is the simulation of this frame over? Never waits
	static bool Finished();

	static void ForceUpdate(intrusive_ptr<CPS_Instance> Obj);
	static bool NeedForceUpdate();

private:
	void UpdateParticle(intrusive_ptr<CPS_Instance> particle) const;
	static void Start();

public:
	CParticlesAsync();

private:
	volatile bool IsStarted = false;
	std::atomic<u32> FinishedFrame{ u32(-1) };
};
