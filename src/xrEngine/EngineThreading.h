#pragma once

namespace XRay::Engine
{
	void PreRenderThread();
	void ParticleThread();
    void PreRenderPostTransformsThread();
	void CalculateBonesThread();
	void GameThread();

	// GameThread as a pool task, or on a thread of its own with mt_game_thread 1 or mt_ccd.
	// All on the main thread; Wait comes before secondary_tasks.wait()
	void StartGameThread();
	void WaitGameThread();
	void StopGameThread(); // end of the program
	void PlaceThreads(); // once a frame, follows mt_ccd
}
