// What an animation id that the model does not have leaves behind in CKinematicsAnimated when the caller catches the
// exception. The engine is built without /EH, so no destructor runs on the way from the throw to the catch; the guard
// below does the same
#include "common.h"

const u16 BI_NONE = u16(-1);
const int MAX_PARTS = 5;
#define _DBG_SINGLE_USE_MARKER
const float EPS = 0.00001f, EPS_S = 0.0000001f;
const float SAMPLE_FPS = 30.f, SAMPLE_SPF = 1.f / SAMPLE_FPS;
class CBlend;
typedef void (*PlayCallback)(CBlend* P);
template <class T> void clamp(T& v, T a, T b) { v = v < a ? a : v > b ? b : v; }
struct
{
	u32 dwTimeGlobal = 1000, dwFrame = 1;
} RDEVICE;
#include "animation_blend.h"
const u32 MAX_CHANNELS = 4;
struct
{
	template <class... T> void fatal(T...) { abort(); }
} Debug;

struct xrCriticalSection
{
	std::recursive_timed_mutex m;
};
struct xrCriticalSectionGuard
{
	xrCriticalSection& cs;
	xrCriticalSectionGuard(xrCriticalSection& c) : cs(c) { cs.m.lock(); }
	~xrCriticalSectionGuard()
	{
		if (!std::uncaught_exceptions())
			cs.m.unlock();
	}
};

struct CMotion
{
	float GetLength() const { return 1; }
};
struct CMotionDef
{
	u16 bone_or_part;
	float Accrue() { return 1; }
	float Falloff() { return 1; }
	float Speed() { return 1; }
	BOOL StopAtEnd() { return 0; }
};
const int MOTIONS = 12;
struct shared_motions
{
	std::vector<CMotionDef> defs = std::vector<CMotionDef>(MOTIONS);
	std::vector<CMotionDef> memory = std::vector<CMotionDef>(65536); // the engine's operator[] does not look at the size
	std::vector<CMotionDef>* motion_defs() { return &defs; }
	CMotionDef* motion_def(u16 idx) { return &memory[idx]; }
};
struct SMotionsSlot
{
	shared_motions motions;
	std::vector<std::vector<CMotion>*> bone_motions;
};
struct CPartDef
{
	std::vector<u32> bones;
};
struct CPartition
{
	CPartDef parts[4];
	CPartDef* operator[](u16 i) { return &parts[i]; }
	CPartDef* part(u16 i) { return i < 4 ? &parts[i] : nullptr; }
};

class CKinematicsAnimated
{
public:
	xrCriticalSection UCalc_Mutex;
	std::vector<SMotionsSlot> m_Motions;
	std::vector<CMotion> root = std::vector<CMotion>(MOTIONS);
	CPartition partition, *m_Partition = &partition;
	std::vector<int*> bone_list, *bones = &bone_list;
	struct pool : std::vector<CBlend>
	{
		CBlend* begin() { return data(); }
		CBlend* end() { return data() + size(); }
	} blend_pool;
	std::vector<CBlend*> blend_cycles[MAX_PARTS];

	CKinematicsAnimated()
	{
		m_Motions.resize(2);
		for (auto& slot : m_Motions)
			slot.bone_motions.push_back(&root);
		CBlend free;
		memset((void*)&free, 0, sizeof(free));
		blend_pool.assign(64, free);
	}
	u16 LL_GetBoneRoot() { return 0; }
	struct name : std::string
	{
		LPCSTR operator*() const { return c_str(); }
	};
	name getDebugName() { return {}; }
	void LL_FadeCycle(u16 part, float, u8) { LL_CloseCycle(part, 1); }
	void LL_CloseCycle(u16 part, u8)
	{
		for (CBlend* B : blend_cycles[part])
			B->set_free_state();
		blend_cycles[part].clear();
	}
	void UpdateTracks() {}
	void Bone_Motion_Start_IM(int*, CBlend*) {}
	CMotionDef* PlayableMotionDef(MotionID id);
	CBlend* IBlend_Create();
	void IBlendSetup(CBlend& B, u16 part, u8 channel, MotionID motion_ID, BOOL bMixing, float blendAccrue,
	                 float blendFalloff, float Speed, BOOL noloop, PlayCallback Callback, LPVOID CallbackParam);
	CBlend* LL_PlayCycle(u16 part, MotionID motion_ID, BOOL bMixing, float blendAccrue, float blendFalloff,
	                     float Speed, BOOL noloop, PlayCallback Callback, LPVOID CallbackParam, u8 channel = 0);
	CBlend* LL_PlayCycle(u16 part, MotionID motion_ID, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam,
	                     u8 channel = 0);
	CBlend* PlayCycle(MotionID motion_ID, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam, u8 channel = 0);

	int used() const
	{
		int n = 0;
		for (size_t i = 0; i < blend_pool.size(); ++i)
			n += blend_pool[i].blend_state() != CBlend::eFREE_SLOT;
		return n;
	}
};

#include "skeleton.inc"

int main()
{
	CKinematicsAnimated K;
	CHECK(K.PlayCycle(MotionID(1, 3), TRUE, 0, 0));
	CHECK(K.PlayCycle(MotionID(1, MOTIONS - 1), TRUE, 0, 0));
	const int used = K.used();
	CHECK(used == 1);

	int caught = 0;
	const MotionID wrong[] = {MotionID(1, MOTIONS), MotionID(0, 5000)};
	for (int round = 0; round < 2; ++round)
		for (MotionID id : wrong)
			try
			{
				CBlend* B = round ? K.LL_PlayCycle(1, id, TRUE, 0, 0) : K.PlayCycle(id, TRUE, 0, 0);
				CHECK(!B);
			}
			catch (...)
			{
				++caught;
			}

	bool free = false;
	std::thread drawing([&] {
		free = K.UCalc_Mutex.m.try_lock_for(std::chrono::milliseconds(500));
		if (free)
			K.UCalc_Mutex.m.unlock();
	});
	drawing.join();
	printf("4 wrong ids: %d exceptions, blends in use %d before and %d after, a drawing thread %s\n", caught, used,
	       K.used(), free ? "gets the skeleton" : "waits for the skeleton for ever");
	return free && !caught && K.used() <= used ? 0 : 1;
}
