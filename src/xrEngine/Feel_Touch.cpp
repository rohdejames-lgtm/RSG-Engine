#include "stdafx.h"
#include "igame_level.h"
#include "feel_touch.h"
#include "xr_object.h"
using namespace Feel;

Touch::Touch() : pure_relcase(&Touch::feel_touch_relcase)
{
}

Touch::~Touch()
{
}

bool Touch::feel_touch_contact(CObject* O)
{
	return true;
}

void Touch::feel_touch_deny(CObject* O, DWORD T)
{
	DenyTouch D;
	D.O = O;
	D.Expire = Device.dwTimeGlobal + T;
	feel_touch_disable.push_back(D);
}

void Touch::feel_touch_update(Fvector& C, float R)
{
	// Check if denied objects expire in time
	DWORD dwT = Device.dwTimeGlobal;
	for (u32 dit = 0; dit < feel_touch_disable.size(); dit++)
	{
		if (feel_touch_disable[dit].Expire < dwT)
		{
			feel_touch_disable.erase_fast(feel_touch_disable.begin() + dit);
			dit--;
		}
	}

	// Find nearest objects
	q_nearest.clear_not_free();
	q_nearest.reserve(feel_touch.size());
	g_pGameLevel->ObjectSpace.GetNearest(q_nearest, C, R, NULL);
	xr_vector<CObject*>::iterator n_begin = q_nearest.begin();
	xr_vector<CObject*>::iterator n_end = q_nearest.end();
	// What is touched is moved to the front of the list, up to here: so the second loop need not ask again. Its answers
	// hold until something is told about a new or a lost touch (scripts, taken items): from then on all are asked again
	xr_vector<CObject*>::iterator n_touched = n_begin;
	bool answers_hold = true;
	if (n_end != n_begin)
	{
		// Process results (NEW)
		for (xr_vector<CObject*>::iterator it = n_begin; it != n_end; it++)
		{
			CObject* O = *it;
			if (O->getDestroy()) continue; // Don't touch candidates for destroy
			if (!feel_touch_contact(O)) continue; // Actual contact

			std::swap(*it, *n_touched);
			++n_touched;

			if (std::find(feel_touch.begin(), feel_touch.end(), O) == feel_touch.end())
			{
				// check for deny
				BOOL bDeny = FALSE;
				for (u32 dit = 0; dit < feel_touch_disable.size(); dit++)
					if (O == feel_touch_disable[dit].O)
					{
						bDeny = TRUE;
						break;
					}

				// _new _
				if (!bDeny)
				{
					answers_hold = false;
					feel_touch.push_back(O);
					feel_touch_new(O);
				}
			}
		}
	}

	// Process results (DELETE)
	for (int d = 0; d < int(feel_touch.size()); d++)
	{
		CObject* O = feel_touch[d];
		bool lost = !!O->getDestroy(); // Don't touch candidates for destroy
		if (!lost)
		{
			const xr_vector<CObject*>::iterator known = std::find(n_begin, n_end, O);
			// What is no longer near is asked all the same: monsters note anomalies in their answer
			if (answers_hold && known != n_end)
				lost = known >= n_touched;
			else
				lost = !feel_touch_contact(O) || known == n_end;
		}
		if (lost)
		{
			// _delete_
			answers_hold = false;
			feel_touch.erase_fast(feel_touch.begin() + d);
			feel_touch_delete(O);
			d--;
		}
	}

	//. Engine.Sheduler.Slice ();
}

void Touch::feel_touch_relcase(CObject* O)
{
	xr_vector<CObject*>::iterator I = std::find(feel_touch.begin(), feel_touch.end(), O);
	if (I != feel_touch.end())
	{
		feel_touch.erase_fast(I);
		feel_touch_delete(O);
	}
	xr_vector<DenyTouch>::iterator Id = feel_touch_disable.begin(), IdE = feel_touch_disable.end();
	for (; Id != IdE; ++Id) if ((*Id).O == O)
	{
		feel_touch_disable.erase_fast(Id);
		break;
	}
}
