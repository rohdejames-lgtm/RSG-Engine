#pragma once

#include "UIDialogWnd.h"
#include "../../xrServerEntities/script_space_forward.h"
#include "../../xrServerEntities/script_export_space.h"

struct SCallbackInfo;

class CUIDialogWndEx : public CUIDialogWnd, public DLL_Pure
{
	typedef CUIDialogWnd inherited;
	typedef xr_vector<SCallbackInfo*> CALLBACKS;
	typedef CALLBACKS::iterator CALLBACK_IT;

private:
	CALLBACKS m_callbacks;
	u32 m_sleep_updates;
	xr_object_id m_sleep_id;
	shared_str m_sleep_bone;
	Fvector m_sleep_adjust;
	float m_sleep_nearest, m_sleep_farthest; // farthest 0: sleeps off the screen, not far away
	virtual void SendMessage(CUIWindow* pWnd, s16 msg, void* pData = NULL);
	SCallbackInfo* NewCallback();
protected:
	bool Load(LPCSTR xml_name);

public:
	void Register(CUIWindow* pChild);
	void Register(CUIWindow* pChild, LPCSTR name);
	CUIDialogWndEx();
	virtual ~CUIDialogWndEx();
	void AddCallback(LPCSTR control_id, s16 event, const ::luabind::functor<void>& lua_function);
	void AddCallback(LPCSTR control_id, s16 event, const ::luabind::functor<void>& functor,
	                 const ::luabind::object& object);
	virtual void Update();
	virtual bool OnMouseAction(float x, float y, EUIMessages mouse_action);
	virtual bool OnKeyboardAction(int dik, EUIMessages keyboard_action);
	virtual bool Dispatch(int cmd, int param) { return true; }

	virtual CUIWindow* ui_cast_window() { return this; }
	virtual bool is_script_dialog() const { return true; }

	// For a HUD marker that has just found itself off the screen: its next Updates, at most so many, are left out as long as
	// game.hud_marker_point says "not on the screen" for this place. 0: no longer
	void sleep_offscreen(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates);
	// The same for one that is on the screen, but too far away to show anything
	void sleep_far(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates, float nearest, float farthest);
	virtual bool sleeps_offscreen();

	/*
	template<typename T>
	IC	T*	GetControl(LPCSTR name);
	*/
DECLARE_SCRIPT_REGISTER_FUNCTION
};
