// The engine's blend functions (extract.py) with a drawing thread and a game thread on the same skeletons.
//   race    threads as in a frame; for the thread sanitizer, also checks the lists after every frame
//   order   the same, with a lock that records which lock is taken while which is held, and finds circles
//   trace   one thread, prints everything that happens: old and new code must print the same
//   cost    time of the locks when no other thread wants them
//   replace a callback that starts a new animation in the place of the one that ended
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

// ---- the few engine names the functions use ----
typedef uint8_t u8;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;
typedef int BOOL;
typedef const char* LPCSTR;
typedef void* LPVOID;
#define TRUE 1
#define FALSE 0
#define IC inline
#define ICF inline
#define VERIFY(x) ((void)0)
#define VERIFY3(...) ((void)0)
#define NODEFAULT __builtin_unreachable()
#define _DBG_SINGLE_USE_MARKER
#define PROF_EVENT(...)
#define PROF_CAT(x)
#define CopyMemory memcpy
#define ZeroMemory(p, n) memset((void*)(p), 0, n)
const float EPS = 0.00001f, EPS_S = 0.0000001f;
const float SAMPLE_FPS = 30.f, SAMPLE_SPF = 1.f / SAMPLE_FPS;
const u16 BI_NONE = u16(-1);
const int MAX_PARTS = 5;
template <class T> void clamp(T& v, T a, T b) { v = v < a ? a : v > b ? b : v; }
#include "FixedVector.h"

class CBlend;
typedef void (*PlayCallback)(CBlend* P);
#include "animation_blend.h"

const u32 MAX_BLENDED = 16, MAX_CHANNELS = 4, MAX_BLENDED_POOL = MAX_BLENDED * MAX_PARTS * MAX_CHANNELS;
typedef svector<CBlend*, MAX_BLENDED * MAX_CHANNELS> BlendSVec;
typedef BlendSVec::iterator BlendSVecIt;

struct
{
	u32 dwTimeGlobal = 1000, dwFrame = 1;
} RDEVICE;
struct
{
	template <class... T> void fatal(T...) { abort(); }
} Debug;
#define DEBUG_INFO 0
int psSkeletonUpdate = 32;
int ps_r2_first_key_when_added = 1;
struct
{
	int randI(int n) { return n / 2; }
} Random;

// ---- locks, with a record of the order for "order" ----
static bool watch_order;
static std::mutex order_lock;
static std::map<const void*, std::string> lock_names;
static std::map<const void*, std::set<const void*>> taken_after; // [held] -> taken while held
static thread_local std::vector<const void*> held;

static bool leads_to(const void* from, const void* to, std::set<const void*>& seen)
{
	if (from == to)
		return true;
	if (!seen.insert(from).second)
		return false;
	for (const void* next : taken_after[from])
		if (leads_to(next, to, seen))
			return true;
	return false;
}

static std::atomic<int> circles{0};

static void note_enter(const void* lock)
{
	if (std::find(held.begin(), held.end(), lock) == held.end())
	{
		std::lock_guard<std::mutex> g(order_lock);
		for (const void* h : held)
		{
			std::set<const void*> seen;
			if (taken_after[h].count(lock))
				continue;
			if (leads_to(lock, h, seen) && !circles++)
				printf("circle: %s is wanted while %s is held, and the other way round\n", lock_names[lock].c_str(),
				       lock_names[h].c_str());
			taken_after[h].insert(lock);
		}
	}
	held.push_back(lock);
}

struct xrCriticalSection
{
	std::recursive_mutex m;
	void Enter()
	{
		// Reports a circle instead of hanging in it
		if (watch_order)
		{
			note_enter(this);
			while (!m.try_lock())
			{
				if (circles)
				{
					printf("stopped before it hangs\n");
					fflush(stdout);
					_Exit(3);
				}
				std::this_thread::yield();
			}
			return;
		}
		m.lock();
	}
	void Leave()
	{
		if (watch_order)
			held.erase(std::find(held.rbegin(), held.rend(), this).base() - 1);
		m.unlock();
	}
};
struct xrCriticalSectionGuard
{
	xrCriticalSection& cs;
	xrCriticalSectionGuard(xrCriticalSection& c) : cs(c) { cs.Enter(); }
	xrCriticalSectionGuard(xrCriticalSection* c) : cs(*c) { cs.Enter(); }
	~xrCriticalSectionGuard() { cs.Leave(); }
};
struct xrSRWLock
{
	std::shared_mutex m;
};
struct xrSRWLockGuard
{
	xrSRWLock* l;
	bool shared;
	xrSRWLockGuard(xrSRWLock* lock, bool s) : l(lock), shared(s) { s ? l->m.lock_shared() : l->m.lock(); }
	~xrSRWLockGuard() { shared ? l->m.unlock_shared() : l->m.unlock(); }
};

// ---- a skeleton with the members the functions touch ----
struct CMotion
{
	float length;
	float GetLength() const { return length; }
};
struct CPartDef
{
	std::vector<u32> bones;
};
struct CPartition
{
	std::vector<CPartDef> parts;
	CPartDef* operator[](u16 i) { return i < parts.size() ? &parts[i] : nullptr; }
	const CPartDef* part(u16 i) const { return i < parts.size() ? &parts[i] : nullptr; }
};
struct CBoneData
{
	u16 id;
	std::vector<CBoneData*> children;
	u16 GetSelfID() const { return id; }
};
typedef std::vector<CBoneData*>::iterator vecBonesIt;
struct SMotionsSlot
{
	std::vector<std::vector<CMotion>*> bone_motions;
};
struct IterateBlendsCallback
{
	virtual void operator()(CBlend& B) = 0;
};
class IKinematicsAnimated;
struct IUpdateTracksCallback
{
	virtual bool operator()(float dt, IKinematicsAnimated& k) = 0;
};
class IKinematicsAnimated
{
};
class CBlendInstance
{
public:
	typedef svector<CBlend*, MAX_BLENDED> BlendSVec;
	typedef BlendSVec::iterator BlendSVecIt;
	xrSRWLock blend_lock;
	BlendSVec Blend;
	void blend_add(CBlend* H);
	void blend_remove(CBlend* H);
};

const int BONES = 20;
static void sync_point() { std::this_thread::yield(); }

class CKinematicsAnimated : public IKinematicsAnimated
{
public:
	xrCriticalSection UCalc_Mutex, renderable_lock; // the second one belongs to the object that wears the skeleton
#ifdef NEW_CODE
	std::atomic<u32> Update_LastTime{0};
	void UpdateTracksLocked(float dt, bool b_force, bool leave_blends);
#else
	u32 Update_LastTime = 0;
#endif
	CBlendInstance blend_instances[BONES];
	std::vector<SMotionsSlot> m_Motions;
	std::vector<std::vector<CMotion>> motions;
	CPartition partition, *m_Partition = &partition;
	std::vector<CBoneData*> bone_list, *bones = &bone_list;
	IBlendDestroyCallback* m_blend_destroy_callback = nullptr;
	IUpdateTracksCallback* m_update_tracks_callback = nullptr;
	svector<CBlend, MAX_BLENDED_POOL> blend_pool;
	BlendSVec blend_cycles[MAX_PARTS], blend_fx;
	u16 iRoot = 0;
	u32 UCalc_Time = 0;
	int UCalc_Visibox = 0, UCalc_Interval = 100, Update_Visibility = 0;
	bool UCalc_ThisFrame = false;
	void (*Update_Callback)(CKinematicsAnimated*) = nullptr;
	float pose = 0;

	CKinematicsAnimated()
	{
		for (int b = 0; b < BONES; ++b)
			bone_list.push_back(new CBoneData{u16(b), {}});
		for (int b = 1; b < BONES; ++b)
			bone_list[(b - 1) / 2]->children.push_back(bone_list[b]);
		partition.parts.resize(4); // the fifth is missing, as on NPCs
		for (int b = 0; b < BONES; ++b)
			partition.parts[b % 4].bones.push_back(b);
		motions.resize(BONES);
		for (auto& list : motions)
			for (int m = 0; m < 12; ++m)
				list.push_back({0.1f + 0.07f * m});
		m_Motions.resize(1);
		for (auto& list : motions)
			m_Motions[0].bone_motions.push_back(&list);
		IBlend_Startup();
	}
	~CKinematicsAnimated()
	{
		for (auto* b : bone_list)
			delete b;
	}

	CBlendInstance& LL_GetBlendInstance(u16 b) { return blend_instances[b]; }
	u16 LL_GetBoneRoot() { return iRoot; }
	std::string* getDebugName() { static std::string s; return &s; }
	IBlendDestroyCallback* GetBlendDestroyCallback() { return m_blend_destroy_callback; }
	IUpdateTracksCallback* GetUpdateTracksCalback() { return m_update_tracks_callback; }
	void ChannelFactorsStartup() {}
	void Visibility_Update() {}
	void CalculateBBox() {}
	int LL_GetBonesVisible() { return 1; }

	void Bone_Motion_Start(CBoneData* bd, CBlend* handle);
	void Bone_Motion_Stop(CBoneData* bd, CBlend* handle);
	void Bone_Motion_Start_IM(CBoneData* bd, CBlend* handle);
	void Bone_Motion_Stop_IM(CBoneData* bd, CBlend* handle);
	void LL_IterateBlends(IterateBlendsCallback& callback);
	void LL_FadeCycle(u16 part, float falloff, u8 mask_channel = 1);
	void LL_CloseCycle(u16 part, u8 mask_channel = 1);
	void IBlendSetup(CBlend& B, u16 part, u8 channel, MotionID motion_ID, BOOL bMixing, float blendAccrue,
	                 float blendFalloff, float Speed, BOOL noloop, PlayCallback Callback, LPVOID CallbackParam);
	void IFXBlendSetup(CBlend& B, MotionID motion_ID, float blendAccrue, float blendFalloff, float Power, float Speed,
	                   u16 bone);
	CBlend* LL_PlayCycle(u16 part, MotionID motion_ID, BOOL bMixing, float blendAccrue, float blendFalloff,
	                     float Speed, BOOL noloop, PlayCallback Callback, LPVOID CallbackParam, u8 channel);
	CBlend* LL_PlayFX(u16 bone, MotionID motion_ID, float blendAccrue, float blendFalloff, float Speed, float Power);
	void DestroyCycle(CBlend& B);
	void LL_UpdateTracks(float dt, bool b_force, bool leave_blends);
	void LL_UpdateFxTracks(float dt);
	void UpdateTracks();
	void IBlend_Startup();
	CBlend* IBlend_Create();
	void OnCalculateBones();
	void CalculateBones(BOOL bForceExact);

	// Reads what LL_BuldBoneMatrixDequatize reads
	void Bone_Calculate(CBoneData* bd, const int*)
	{
		{
			CBlendInstance& I = LL_GetBlendInstance(bd->id);
			xrSRWLockGuard guard(&I.blend_lock, true);
			for (CBlend* B : I.Blend)
				pose += B->timeCurrent * B->blendAmount + m_Motions[B->motionID.slot].bone_motions[bd->id]->at(B->motionID.idx).length + B->channel;
		}
		for (CBoneData* c : bd->children)
			Bone_Calculate(c, nullptr);
	}
};
const int Fidentity = 0;

#include "extracted.inc"

// CIKLimb::foot_matrix_predict, called from the update callback while the skeleton is calculated
static void foot_ik(CKinematicsAnimated* K)
{
	std::vector<CBlend> saved;
	BlendSVec& legs = K->blend_cycles[0];
	const u32 count = legs.size();
	for (u32 i = 0; i < count; ++i)
		saved.push_back(*legs[i]);
	for (u32 i = 0; i < count; ++i)
		if (legs[i]->update(0.1f, 0))
			legs[i]->blendAmount = 0;
	K->Bone_Calculate(K->bone_list[0], nullptr);
	sync_point();
	for (u32 i = 0; i < count && i < legs.size(); ++i)
#ifdef NEW_CODE
		legs[i]->undo_update(saved[i]);
#else
		*legs[i] = saved[i];
#endif
}

// Every used blend is in the list of its part once and on exactly the bones of its part; free ones are nowhere
static int check_lists(CKinematicsAnimated& K, const char* when)
{
	std::map<const CBlend*, int> listed;
	for (int p = 0; p < MAX_PARTS; ++p)
		if (K.blend_cycles[p].size() > MAX_BLENDED * MAX_CHANNELS - 10)
			return printf("%s: part %d plays %d blends, this test starts too many\n", when, p,
			              int(K.blend_cycles[p].size()));
	for (int p = 0; p < MAX_PARTS; ++p)
		for (CBlend* B : K.blend_cycles[p])
		{
			++listed[B];
			if (B->bone_or_part != p)
				return printf("%s: a blend of part %d is in the list of part %d\n", when, B->bone_or_part, p);
		}
	std::map<const CBlend*, int> on_bones;
	for (int b = 0; b < BONES; ++b)
		for (CBlend* B : K.blend_instances[b].Blend)
		{
			++on_bones[B];
			if (b % 4 != B->bone_or_part)
				return printf("%s: bone %d plays a blend of part %d\n", when, b, B->bone_or_part);
		}
	for (const CBlend& B : K.blend_pool)
	{
		const bool used = B.blend_state() != CBlend::eFREE_SLOT;
		if (listed[&B] != int(used))
			return printf("%s: blend %d, used %d, is in %d lists\n", when, int(&B - K.blend_pool.begin()), used,
			              listed[&B]);
		if (!used && on_bones[&B])
			return printf("%s: free blend %d is still on %d bones\n", when, int(&B - K.blend_pool.begin()),
			              on_bones[&B]);
	}
	return 0;
}

static std::atomic<int> callbacks{0};
static void count_callback(CBlend* B)
{
	if (!B->CallbackParam)
		abort();
	++callbacks;
}
// CAI_Bloodsucker::animation_end_jump: cNameVisual_set works under the lock that drawing holds
static void replace_model_callback(CBlend* B)
{
	auto* K = (CKinematicsAnimated*)B->CallbackParam;
	xrCriticalSectionGuard guard(K->renderable_lock);
	++callbacks;
}

static int run_threads(bool order, int frames)
{
	watch_order = order;
	const int N = 3;
	CKinematicsAnimated K[N];
	for (int i = 0; i < N; ++i)
	{
		K[i].Update_Callback = foot_ik;
		lock_names[&K[i].UCalc_Mutex] = "UCalc_Mutex of " + std::to_string(i);
		lock_names[&K[i].renderable_lock] = "renderable_lock of " + std::to_string(i);
	}
	const PlayCallback callback = order ? replace_model_callback : count_callback;
	std::mt19937 rng(7);
	for (int frame = 0; frame < frames; ++frame)
	{
		RDEVICE.dwFrame++;
		RDEVICE.dwTimeGlobal += 40;
		const u32 seed = rng();
		auto draw = [&](int first) {
			for (int n = 0; n < N; ++n)
			{
				CKinematicsAnimated& S = K[(n + first) % N];
				xrCriticalSectionGuard guard(S.renderable_lock);
				S.CalculateBones(TRUE);
				sync_point();
			}
		};
		auto think = [&] {
			std::mt19937 r(seed);
			for (int n = 0; n < 3 * N; ++n)
			{
				CKinematicsAnimated& S = K[r() % N];
				switch (r() % 5)
				{
				case 0:
					S.UpdateTracks();
					break;
				case 1:
					S.LL_CloseCycle(r() % 4, 1);
					break;
				case 2:
					S.CalculateBones(TRUE);
					break;
				default:
				{
					// Nothing closes what loops on another channel than 0
					const u8 channel = r() % 5 ? 0 : 2;
					CBlend* B = S.LL_PlayCycle(r() % 4, MotionID(0, r() % 12), r() % 4 != 0, 8.f, 6.f, 1.f,
					                           channel || r() % 3 != 0, callback, &S, channel);
#ifdef NEW_CODE
					if (B)
					{
						xrCriticalSectionGuard guard(S.UCalc_Mutex); // as CStalkerAnimationPair
						B->timeCurrent = B->timeTotal * 0.5f;
					}
#else
					if (B)
						B->timeCurrent = B->timeTotal * 0.5f;
#endif
					break;
				}
				}
				sync_point();
			}
		};
		if (order)
		{
			// The order record needs no real overlap, and a real hang would hide it
			std::thread a(think);
			a.join();
			std::thread b(draw, 0);
			b.join();
		}
		std::thread a(draw, 0), b(draw, 1), c(think);
		a.join();
		b.join();
		c.join();
		for (auto& S : K)
			if (check_lists(S, "after a frame"))
				return 2;
	}
	if (!callbacks)
		return printf("no callback ran\n"), 4;
	printf("%d frames, %d callbacks, %d circles\n", frames, int(callbacks), int(circles));
	return circles ? 3 : 0;
}

static void trace_callback(CBlend* B)
{
	auto* K = (CKinematicsAnimated*)B->CallbackParam;
	printf("callback %d\n", int(B - K->blend_pool.begin()));
	if (callbacks % 5 == 0)
		B->stop_at_end_callback = TRUE; // CPhysicObject::run_anim_forward from a script
	if (callbacks % 7 == 0)
		K->LL_FadeCycle(B->bone_or_part, 3.f, 0xff);
	// Something else is played by the end of an animation, as Lua does
	if (++callbacks % 3 == 0)
		K->LL_PlayCycle((B->bone_or_part + callbacks / 3) % 4, MotionID(0, callbacks % 12), TRUE, 5.f, 4.f, 1.f, TRUE,
		                trace_callback, K, 0);
}

static int run_trace()
{
	CKinematicsAnimated K;
	K.Update_Callback = foot_ik;
	std::mt19937 r(11);
	for (int frame = 0; frame < 20000; ++frame)
	{
		RDEVICE.dwFrame++;
		RDEVICE.dwTimeGlobal += r() % 50;
		switch (r() % 8)
		{
		case 0:
			K.UpdateTracks();
			break;
		case 1:
			K.LL_CloseCycle(r() % 4, 1);
			break;
		case 2:
			K.LL_PlayFX(r() % BONES, MotionID(0, r() % 12), 8.f, 6.f, 1.f, 1.f);
			break;
		case 3:
		case 4:
		{
			const u32 a = r(), b = r();
			K.LL_PlayCycle(a % 5, MotionID(0, b % 12), a % 7 != 0, 8.f, 6.f, a % 11 ? 1.f : -1.f, b % 3 != 0,
			               b % 2 ? trace_callback : nullptr, &K, a % 5 == 4 ? 2 : 0);
			break;
		}
		default:
			K.CalculateBones(TRUE);
		}
		printf("%d %.9g", frame, K.pose);
		for (const CBlend& B : K.blend_pool)
			if (B.blend_state() != CBlend::eFREE_SLOT)
				printf(" %d:%d,%d,%d,%.9g,%.9g,%d", int(&B - K.blend_pool.begin()), B.bone_or_part, B.motionID.idx,
				       int(B.blend_state()), B.timeCurrent, B.blendAmount, B.stop_at_end_callback);
		printf("\n");
	}
	return callbacks < 100;
}

static int ends;
static void replace_callback(CBlend* B)
{
	auto* K = (CKinematicsAnimated*)B->CallbackParam;
	if (++ends < 5)
		K->LL_PlayCycle(1, MotionID(0, 2), FALSE, 8.f, 6.f, 1.f, TRUE, replace_callback, K, 0);
}

static int run_replace()
{
	CKinematicsAnimated K;
	K.LL_PlayCycle(1, MotionID(0, 2), FALSE, 8.f, 6.f, 1.f, TRUE, replace_callback, &K, 0);
	for (int i = 0; i < 100; ++i)
	{
		RDEVICE.dwFrame++;
		RDEVICE.dwTimeGlobal += 40;
		K.UpdateTracks();
	}
	printf("%d of 5 animations told their end\n", ends);
	return ends != 5 || check_lists(K, "replace");
}

// 200 skeletons on one thread, nobody else wants the locks: what the game thread pays
static int run_cost()
{
	static CKinematicsAnimated K[200];
	std::mt19937 r(3);
	double best_play = 1e9, best_again = 1e9;
	for (int frame = 0; frame < 3000; ++frame)
	{
		RDEVICE.dwFrame++;
		RDEVICE.dwTimeGlobal += 12;
		const auto a = std::chrono::steady_clock::now();
		for (auto& S : K)
			S.LL_PlayCycle(0, MotionID(0, r() % 12), TRUE, 8.f, 6.f, 1.f, TRUE, nullptr, nullptr, 0);
		const auto b = std::chrono::steady_clock::now();
		for (auto& S : K)
			S.LL_CloseCycle(1, 1);
		const auto c = std::chrono::steady_clock::now();
		best_play = std::min(best_play, std::chrono::duration<double, std::micro>(b - a).count());
		best_again = std::min(best_again, std::chrono::duration<double, std::micro>(c - b).count());
	}
	printf("200 skeletons: LL_PlayCycle with update %.1f us, LL_CloseCycle of nothing %.1f us\n", best_play, best_again);
	return 0;
}

int main(int argc, char** argv)
{
	const std::string mode = argc > 1 ? argv[1] : "";
	const int frames = argc > 2 ? atoi(argv[2]) : 2000;
	if (mode == "race")
		return run_threads(false, frames);
	if (mode == "order")
		return run_threads(true, frames);
	if (mode == "cost")
		return run_cost();
	if (mode == "trace")
		return run_trace();
	if (mode == "replace")
		return run_replace();
	return 1;
}
