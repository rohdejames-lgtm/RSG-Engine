#pragma once

#include "../xrcdb/xr_collide_defs.h"
#include "../xrcdb/ISpatial.h"
#include "render.h"
#include "pure_relcase.h"
#include "xr_object.h"

class IRender_Sector;
class ISpatial;

extern BOOL g_ai_enhanced_vision;

// For CObjectSpace::RayQuerySight: a surface without any transparency for sight ends every sight ray
ENGINE_API bool sight_opaque(const CDB::TRI& tri);

namespace Feel
{
	const float fuzzy_update_vis = 1000.f; // speed of fuzzy-logic desisions
	const float fuzzy_update_novis = 1000.f; // speed of fuzzy-logic desisions
	const float fuzzy_guaranteed = 0.001f; // distance which is supposed 100% visible
	const float lr_granularity = 0.1f; // assume similar positions

	class ENGINE_API Vision:
		private pure_relcase,
        private pure_relcase_visual
	{
	private:
		xr_vector<CObject*> seen;
		xr_vector<CObject*> query;
		xr_vector<CObject*> diff;
		collide::rq_results RQR;
		xr_vector<ISpatialShared> r_spatial;
		// o_trace: what is known of each item before the rays are traced
		struct trace_item
		{
			Fvector position; // of the object
			Fvector point; // on it, where the ray ends
			Fvector dir;
			float range;
			bool form; // the object has a collision form
			bool known; // vis comes from the item's cache
			float vis;
			u32 ray; // number in trace_rays, u32(-1): no moving object is asked for
		};
		xr_vector<trace_item> trace_items;
		xr_vector<spatial_ray> trace_rays;
		spatial_ray_answers trace_objects;
		CObject* m_owner;
		CFrustum Frustum;
		xrSRWLock lock_query, lock_visible;
		// One item's results: the ray task holds lock_visible shared for its whole pass, like the readers
		xrSRWLock lock_result;

		void o_new(CObject* E);
		void o_delete(CObject* E);
		// P by value: callers give the eye of an object that may be updated meanwhile, and all rays must start at one place
		void o_trace(Fvector P, float dt, float vis_threshold);
	public:
		Vision(CObject* owner);
		virtual ~Vision();

		struct feel_visible_Item
		{
			collide::ray_cache Cache;
			Fvector cp_LP;
			Fvector cp_LR_src;
			Fvector cp_LR_dst;
			Fvector cp_LAST; // last point found to be visible
			CObject* O;
			float fuzzy; // note range: (-1[no]..1[yes])
			float Cache_vis;
			u16 bone_id;
		};

		xr_vector<feel_visible_Item> feel_visible;
	public:
		void feel_vision_clear();
		void feel_vision_query(Fmatrix& mFull);
		void feel_vision_update(Fvector& P, float dt, float vis_threshold);
		void __stdcall feel_vision_relcase(CObject* object);

		void feel_vision_get(xr_vector<CObject*>& R)
		{
            R.clear();
            xrSRWLockGuard guard(&lock_visible, true);
            if (feel_visible.size() > 0xffff)
            {
                Msg("![feel_vision_get] abnormally high size of feel_visible, clear and skip");
                feel_visible.clear_and_free();
                return;
            }			
			xrSRWLockGuard result_guard(&lock_result, true);
			for (const feel_visible_Item& item : feel_visible)
			{
				if (item.O && !item.O->getDestroy() && positive(item.fuzzy))
					R.push_back(item.O);
			}
		}

		// True if feel_vision_get would list this object
		bool feel_vision_sees(const CObject* object)
		{
			xrSRWLockGuard guard(&lock_visible, true);
			if (feel_visible.size() > 0xffff)
				return false;
			xrSRWLockGuard result_guard(&lock_result, true);
			for (const feel_visible_Item& item : feel_visible)
			{
				if ((item.O == object) && item.O && !item.O->getDestroy() && positive(item.fuzzy))
					return true;
			}
			return false;
		}

		Fvector feel_vision_get_vispoint(CObject* _O)
		{
			Fvector feel_zero_point = { 0.f,0.f,0.f };
			if (!_O || _O->getDestroy() || feel_visible.empty())
				return feel_zero_point;

			xrSRWLockGuard guard(&lock_visible, true);
			xrSRWLockGuard result_guard(&lock_result, true);
			auto it = std::find_if(feel_visible.begin(), feel_visible.end(),
				[_O](const feel_visible_Item& item) {
                    if (g_ai_enhanced_vision)
                        return _O == item.O;
                    else
                        return _O == item.O && positive(item.fuzzy);
				});

			if (it != feel_visible.end())
			{
				return it->cp_LAST;
			}

			return feel_zero_point;
		}

		virtual bool feel_vision_isRelevant(CObject* O) = 0;
		virtual float feel_vision_mtl_transp(CObject* O, u32 element) = 0;
	};
};
