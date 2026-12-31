#ifndef igame_level_h_defined
#define igame_level_h_defined

#pragma once

#include "iinputreceiver.h"
#include "xr_object_list.h"
#include "../xrcdb/xr_area.h"

// refs
class ENGINE_API CCameraManager;
class ENGINE_API CCursor;
class ENGINE_API CCustomHUD;
class ENGINE_API ISpatial;

namespace Feel
{
	class ENGINE_API Sound;
}

class ENGINE_API CServerInfo
{
private:
	struct SItem_ServerInfo
	{
		string128 name;
		u32 color;
	};

	enum { max_item = 15 };

	svector<SItem_ServerInfo, max_item> data;

public:
	u32 Size() { return data.size(); }
	void ResetData() { data.clear(); }

	void AddItem(LPCSTR name_, LPCSTR value_, u32 color_ = RGB(255, 255, 255));
	void AddItem(shared_str& name_, LPCSTR value_, u32 color_ = RGB(255, 255, 255));

	IC SItem_ServerInfo& operator[](u32 id)
	{
		VERIFY(id < max_item);
		return data[id];
	}

	CServerInfo()
	{
	};

	~CServerInfo()
	{
	};
};

//-----------------------------------------------------------------------------------------------------------
#include <memory>
#include <optional>

namespace rsg_wm14_preview { struct LoadPins; }
class CStreamReader;

class ENGINE_API IGame_Level :
	public DLL_Pure,
	public IInputReceiver,
	public pureRender,
	public pureFrame,
	public IEventReceiver
{
protected:
	// Network interface
	CObject* pCurrentEntity;
	CObject* pCurrentViewEntity;

	// Static sounds
	xr_vector<ref_sound> Sounds_Random;
	u32 Sounds_Random_dwNextTime;
	BOOL Sounds_Random_Enabled;
	CCameraManager* m_pCameras;

	// temporary
	xr_vector<ISpatialShared> snd_ER;
public:
private:
    // Released after ObjectSpace and the renderer's unload.
    std::unique_ptr<rsg_wm14_preview::LoadPins> m_wm14_preview;
protected:
    virtual bool LoadWm14WallIntactCollision(const IReader&, const wchar_t*, bool,
        const unsigned char*, size_t, std::optional<CDB::MODEL>*) { return false; }
    void RunWm14MountedPrivateSphereProbe();
    [[noreturn]] static void AbortWm14WallIntactLoad(LPCSTR reason, LPCSTR input = nullptr);
public:
    bool HasWm14WallIntactPreview() const { return m_wm14_preview != nullptr; }
    CStreamReader* OpenWm14WallIntactGeometry(bool alternate);

	CObjectList Objects;
	CObjectSpace ObjectSpace;
	CCameraManager& Cameras() { return *m_pCameras; };

	BOOL bReady;

	CInifile* pLevel;

    bool schedulerFlush = false;
public: // deferred sound events
	struct _esound_delegate
	{
		Feel::Sound* dest;
		ref_sound_data_ptr source;
		float power;
	};

	xr_vector<_esound_delegate> snd_Events;
private:
	struct hearing_state;
	hearing_state* m_hearing; // mt_hearing
	void hearing_ahead_work();
public:
	// Main, global functions
	IGame_Level();
	virtual ~IGame_Level();

	virtual shared_str name() const = 0;
	virtual void GetLevelInfo(CServerInfo* si) = 0;

	virtual bool net_Start(const char* op_server, const char* op_client) = 0;
	virtual void net_Load(const char* name) = 0;
	virtual void net_Save(const char* name) = 0;
	virtual void net_Stop();
	virtual void net_Update() = 0;

	virtual bool Load(u32 dwNum);
	bool WantsWm14WallIntactLoad(u32 id) const;
	virtual bool Load_GameSpecific_Before() { return TRUE; }; // before object loading
	virtual bool Load_GameSpecific_After() { return TRUE; }; // after object loading
	virtual void Load_GameSpecific_CFORM(CDB::TRI* T, u32 count) = 0;

	virtual void _BCL OnFrame(void);
	// Main thread, before the object updates of the frame: may update some of the objects itself, which are left out then
	virtual void OnObjectsUpdate(const xr_vector<CObject*>& objects) {}
	// Main thread, right after the frame's object updates and before any task of the frame is started
	virtual void OnAfterFrameMove() {}
	virtual void OnRender(void);

	virtual shared_str OpenDemoFile(const char* demo_file_name) = 0;
	virtual void net_StartPlayDemo() = 0;

	// Main interface
	CObject* CurrentEntity(void) const { return pCurrentEntity; }
	CObject* CurrentViewEntity(void) const { return pCurrentViewEntity; }
	void SetEntity(CObject* O); // { pCurrentEntity=pCurrentViewEntity=O; }
	void SetViewEntity(CObject* O); // { pCurrentViewEntity=O; }

	void SoundEvent_Register(ref_sound_data_ptr S, float range);
	void SoundEvent_Dispatch();
	// mt_hearing: between the two, sounds registered by the calling thread are only collected; the second call works out
	// who hears them, on several cores, and leaves the same events in the same order
	void SoundEvent_Collect();
	void SoundEvent_Collected();
	// mt_hearing_ahead: main thread, in the start of the frame, outside of its parallel loops: before the objects move, and
	// again after that. Once the sound task is done, its sounds are heard by a task beside the start; SoundEvent_Collected
	// takes the result. Does nothing when this frame's sounds are taken already
	void SoundEvent_Ahead();
	void SoundEvent_OnDestDestroy(Feel::Sound*);
	// mt_hearing 2: before the listeners judge the sounds of a frame; scripts may still run here
	virtual void SoundEvent_BeforeJudging() {}

	// Loader interface
	//ref_shader LL_CreateShader (int S, int T, int M, int C);
	void LL_CheckTextures();
	virtual void SetEnvironmentGameTimeFactor(u64 const& GameTime, float const& fTimeFactor) = 0;
};

//-----------------------------------------------------------------------------------------------------------
extern ENGINE_API IGame_Level* g_pGameLevel;

template <typename _class_type>
void relcase_register(_class_type* self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
{
	g_pGameLevel->Objects.relcase_register(
		CObjectList::RELCASE_CALLBACK(
			self,
			function_to_bind)
	);
}

template <typename _class_type>
void relcase_unregister(_class_type* self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
{
	g_pGameLevel->Objects.relcase_unregister(
		CObjectList::RELCASE_CALLBACK(
			self,
			function_to_bind)
	);
}
#endif
