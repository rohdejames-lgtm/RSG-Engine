#include "pch_script.h"
#include "UIScriptWnd.h"
#include "object_broker.h"
#include "../callback_info.h"


// level_script.cpp
int hud_marker_point(xr_object_id id, LPCSTR bone, const Fvector& adjust, Fvector& pos, Fvector2& ui);
bool hud_marker_far(xr_object_id id, const Fvector& pos, float nearest, float farthest);

CUIDialogWndEx::CUIDialogWndEx()
{
	m_sleep_updates = 0;
	m_sleep_adjust.set(0.f, 0.f, 0.f);
	m_sleep_nearest = m_sleep_farthest = 0.f;
}

void CUIDialogWndEx::sleep_offscreen(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates)
{
	m_sleep_updates = updates;
	m_sleep_id = id;
	m_sleep_bone = bone;
	m_sleep_adjust = adjust;
	m_sleep_nearest = m_sleep_farthest = 0.f;
}

void CUIDialogWndEx::sleep_far(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates, float nearest, float farthest)
{
	sleep_offscreen(id, bone, adjust, updates);
	m_sleep_nearest = nearest;
	m_sleep_farthest = farthest;
}

bool CUIDialogWndEx::sleeps_offscreen()
{
	if (!m_sleep_updates)
		return false;

	Fvector pos;
	Fvector2 ui;
	const int where = hud_marker_point(m_sleep_id, m_sleep_bone.c_str(), m_sleep_adjust, pos, ui);
	const bool sleeps = m_sleep_farthest > 0.f
		                    ? where == 2 && hud_marker_far(m_sleep_id, pos, m_sleep_nearest, m_sleep_farthest)
		                    : where < 2; // 2: on the screen, 3: the model has changed
	if (!sleeps)
	{
		m_sleep_updates = 0;
		return false;
	}
	--m_sleep_updates;
	return true;
}

CUIDialogWndEx::~CUIDialogWndEx()
{
	delete_data(m_callbacks);
}

void CUIDialogWndEx::Register(CUIWindow* pChild)
{
	pChild->SetMessageTarget(this);
}

void CUIDialogWndEx::Register(CUIWindow* pChild, LPCSTR name)
{
	pChild->SetWindowName(name);
	pChild->SetMessageTarget(this);
}

void CUIDialogWndEx::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
	event_comparer ec(pWnd, msg);

	CALLBACK_IT it = std::find_if(m_callbacks.begin(), m_callbacks.end(), ec);
	if (it == m_callbacks.end())
		return inherited::SendMessage(pWnd, msg, pData);

	((*it)->m_callback)();

	//	if ( (*it)->m_cpp_callback )	
	//		(*it)->m_cpp_callback(pData);
}

bool CUIDialogWndEx::Load(LPCSTR xml_name)
{
	return true;
}

SCallbackInfo* CUIDialogWndEx::NewCallback()
{
	m_callbacks.push_back(xr_new<SCallbackInfo>());
	return m_callbacks.back();
}

void CUIDialogWndEx::AddCallback(LPCSTR control_id, s16 evt, const ::luabind::functor<void>& functor,
                                 const ::luabind::object& object)
{
	// Find existing callback for this control+event and replace it
	for (auto& cb : m_callbacks)
	{
		if (cb->m_control_name == control_id && cb->m_event == evt)
		{
			cb->m_callback.set(functor, object);
			return;
		}
	}
	// No existing callback, create new one
	SCallbackInfo* c = NewCallback();
	c->m_callback.set(functor, object);
	c->m_control_name = control_id;
	c->m_event = evt;
}


bool CUIDialogWndEx::OnKeyboardAction(int dik, EUIMessages keyboard_action)
{
	return inherited::OnKeyboardAction(dik, keyboard_action);
}

bool CUIDialogWndEx::OnMouseAction(float x, float y, EUIMessages mouse_action)
{
	return inherited::OnMouseAction(x, y, mouse_action);
}

void CUIDialogWndEx::Update()
{
	inherited::Update();
}
