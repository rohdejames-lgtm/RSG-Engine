// ModelPool.h: interface for the CModelPool class.
//////////////////////////////////////////////////////////////////////
#pragma once

// refs
class dxRender_Visual;

namespace PS
{
	struct SEmitter;
};

// defs
class ECORE_API CModelPool
{
private:
	friend class CRender;

	struct str_pred
	{
		IC bool operator()(const shared_str& x, const shared_str& y) const
		{
			return xr_strcmp(x, y) < 0;
		}
	};

	struct ModelDef
	{
		shared_str name;
		dxRender_Visual* model;
		u32 refs;
		// r__models_idle_levels
		u32 last_level; // number of the level in which an instance was last made from it or given back
		bool keep; // prefetched, or held by another base without a reference: never given up

		ModelDef()
		{
			refs = 0;
			model = 0;
			last_level = 0;
			keep = false;
		}

		// Order by pointer
		bool operator<(const ModelDef& other) const { return model < other.model; }
		bool operator<(const dxRender_Visual* other) const { return model < other; }
		friend bool operator<(dxRender_Visual* ptr, const ModelDef& other) { return ptr < other.model; }
	};

	typedef xr_multimap<shared_str, dxRender_Visual*, str_pred> POOL;
	typedef POOL::iterator POOL_IT;
	typedef xr_map<dxRender_Visual*, shared_str> REGISTRY;
	typedef REGISTRY::iterator REGISTRY_IT;
private:
	xr_vector<ModelDef> Models; // Reference / Base
	xr_vector<dxRender_Visual*> ModelsToDelete; // 
    xr_vector<dxRender_Visual*> ModelsToDeleteDeffer; // 
	REGISTRY Registry; // Just pairing of pointer / Name
	POOL Pool; // Unused / Inactive
	BOOL bLogging;
	xrCriticalSection deffered_del_lock;
	xrSRWLock ModelsLock;
	xrCriticalSection PoolLock; // guards Pool, Registry and ModelsToDelete
	// r__models_idle_levels, both guarded by ModelsLock
	u32 m_level; // number of the level loaded now; loading a save of the same level does not count
	shared_str m_level_name;

	void Destroy();
	void KeepBase(const shared_str& name);
public:
	CModelPool();
	virtual ~CModelPool();
	dxRender_Visual* Instance_Create(u32 Type);
	dxRender_Visual* Instance_Duplicate(dxRender_Visual* V, bool add_ref = true);
	dxRender_Visual* Instance_Load(LPCSTR N, BOOL allow_register, bool assert = true);
	dxRender_Visual* Instance_Load(LPCSTR N, IReader* data, BOOL allow_register);
	dxRender_Visual* Instance_Register(LPCSTR N, dxRender_Visual* V);
	dxRender_Visual* Instance_Find(LPCSTR N, bool add_ref = false);

	dxRender_Visual* CreatePE(PS::CPEDef* source);
	dxRender_Visual* CreatePG(PS::CPGDef* source);
	dxRender_Visual* Create(LPCSTR name, IReader* data = 0, bool assert = true);
	dxRender_Visual* CreateChild(LPCSTR name, IReader* data);
	void DeleteDeffered(dxRender_Visual* &V);
	void Delete(dxRender_Visual* & V, BOOL bDiscard = FALSE);
	void Discard(dxRender_Visual* & V, BOOL b_complete);
	void DeleteInternal(dxRender_Visual* & V, BOOL bDiscard = FALSE);
	void DeleteQueue();
	void DeleteQueuedDeffer();

	void Logging(BOOL bEnable) { bLogging = bEnable; }

	void Prefetch();
	void Prefetch_One(LPCSTR N, bool assert = true);
	bool Exists(LPCSTR N, bool no_prefetch = false);
	void ClearPool(BOOL b_complete);

	// r__models_idle_levels
	struct idle_stats
	{
		u32 bases; // before
		u32 unused; // of them without an instance anywhere
		u32 given_up;
	};
	void Keep(LPCSTR N); // never give this one up
	void LevelBegin(LPCSTR level_name);
	// Only while a level is unloaded on the main thread: nothing else may make models, shaders or textures then
	void GiveUpIdle(u32 idle_levels, idle_stats& stats);

	void dump();

	void memory_stats(u32& vb_mem_video, u32& vb_mem_system, u32& ib_mem_video, u32& ib_mem_system);
#ifdef _EDITOR
	void					OnDeviceDestroy		();
	void 					Render				(dxRender_Visual* m_pVisual, const Fmatrix& mTransform, int priority, bool strictB2F, float m_fLOD);
	void 					RenderSingle		(dxRender_Visual* m_pVisual, const Fmatrix& mTransform, float m_fLOD);
#endif
};
