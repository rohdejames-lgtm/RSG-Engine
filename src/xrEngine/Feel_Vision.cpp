#include "stdafx.h"
#include "feel_vision.h"
#include "render.h"
#include "xr_collide_form.h"
#include "igame_level.h"
#include "cl_intersect.h"
#include "gamemtllib.h"

using Feel::Vision;

bool sight_opaque(const CDB::TRI& tri)
{
	return GMLib.GetMaterialByIdx(tri.material)->fVisTransparencyFactor == 0.f;
}

Vision::Vision(CObject* owner) :
	pure_relcase(&Vision::feel_vision_relcase),
    pure_relcase_visual(&Vision::feel_vision_relcase),
	m_owner(owner)
{
    feel_visible.clear();
}

Vision::~Vision()
{
}

struct SFeelParam
{
	Vision* parent;
	Vision::feel_visible_Item* item;
	float vis;
	float vis_threshold;

	SFeelParam(Vision* _parent, Vision::feel_visible_Item* _item, float _vis_threshold) : parent(_parent), item(_item), vis(1.f), vis_threshold(_vis_threshold) {}
};

#ifdef SPATIAL_CHANGE
IC BOOL feel_vision_test_callback(const collide::ray_defs& rd, CObject* object, LPVOID user_data)
{
	/* Return FALSE to see through object. */
	if (object && (object->SpatialComponent->spatial.type & STYPE_FEELVISIONIGNORE)) // none: a script attachment
	{
		return FALSE;
	}
	return TRUE;
}
#endif

void Vision::o_new(CObject* O)
{
	xrSRWLockGuard guard(&lock_visible, false);
	feel_visible.push_back(feel_visible_Item());
	feel_visible_Item& I = feel_visible.back();
	I.O = O;
	I.Cache_vis = 1.f;
	I.Cache.verts[0].set(0, 0, 0);
	I.Cache.verts[1].set(0, 0, 0);
	I.Cache.verts[2].set(0, 0, 0);
	I.fuzzy = -EPS_S;
	I.cp_LP = O->get_new_local_point_on_mesh(I.bone_id);
	I.cp_LAST = O->get_last_local_point_on_mesh(I.cp_LP, I.bone_id);
}

void Vision::o_delete(CObject* O)
{
	xrSRWLockGuard guard(&lock_visible, false);
	auto it = std::find_if(feel_visible.begin(), feel_visible.end(),
		[O](const feel_visible_Item& item) { return item.O == O; });

	if (it != feel_visible.end()) {
		feel_visible.erase(it);
	}
}

void Vision::feel_vision_clear()
{
	{
		xrSRWLockGuard guard(&lock_query, false);
		seen.clear();
		query.clear();
		diff.clear();
	}
	{
		xrSRWLockGuard guard(&lock_visible, false);
		feel_visible.clear();
	}
}

void Vision::feel_vision_relcase(CObject* object)
{
	{
		xrSRWLockGuard guard(&lock_query, false);
        seen.erase(std::remove(seen.begin(), seen.end(), object), seen.end());
        query.erase(std::remove(query.begin(), query.end(), object), query.end());
        diff.erase(std::remove(diff.begin(), diff.end(), object), diff.end());
	}
	{
		xrSRWLockGuard guard(&lock_visible, false);
        feel_visible.erase(
            std::remove_if(feel_visible.begin(), feel_visible.end(), [object](const feel_visible_Item& item) { return item.O == object; }), feel_visible.end());
	}
}

void Vision::feel_vision_query(Fmatrix& mFull)
{
	xrSRWLockGuard guard(&lock_query, false);
	
	Frustum.CreateFromMatrix(mFull, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

	// Traverse object database
	g_SpatialSpace->q_frustum
	(
		r_spatial,
		0,
		STYPE_VISIBLEFORAI,
		Frustum
	);

	// Determine visibility for dynamic part of scene
	seen.clear_and_reserve();
	for (u32 o_it = 0; o_it < r_spatial.size(); o_it++)
	{
		const ISpatialShared& spatial = r_spatial[o_it];
		CObject* object = spatial->dcast_CObject();
		if (object && feel_vision_isRelevant(object))
			seen.push_back(object);
	}
	if (seen.size() > 1)
	{
		std::sort(seen.begin(), seen.end());
		xr_vector<CObject*>::iterator end = std::unique(seen.begin(), seen.end());
		if (end != seen.end()) seen.erase(end, seen.end());
	}
}

void Vision::feel_vision_update(Fvector& P, float dt, float vis_threshold)
{
	PROF_EVENT("feel_vision_update", PROF_CAT(AI));
	{
		xrSRWLockGuard guard(&lock_query, false);
		// B-A = objects, that become visible
		if (!seen.empty())
		{
			xr_vector<CObject*>::iterator E = std::remove(seen.begin(), seen.end(), m_owner);
			seen.resize(E - seen.begin());

			{
				diff.resize(_max(seen.size(), query.size()));
				xr_vector<CObject*>::iterator	E_ = std::set_difference(
					seen.begin(), seen.end(),
					query.begin(), query.end(),
					diff.begin());
				diff.resize(E_ - diff.begin());
				for (u32 i = 0; i < diff.size(); i++)
					o_new(diff[i]);
			}
		}

		// A-B = objects, that are invisible
		if (!query.empty())
		{
			diff.resize(_max(seen.size(), query.size()));
			xr_vector<CObject*>::iterator	E = std::set_difference(
				query.begin(), query.end(),
				seen.begin(), seen.end(),
				diff.begin());
			diff.resize(E - diff.begin());
			for (u32 i = 0; i < diff.size(); i++)
				o_delete(diff[i]);
		}

		// Copy results and perform traces
		query = seen;
	}
	o_trace(P, dt, vis_threshold);
}

void Vision::o_trace(Fvector& P, float dt, float vis_threshold)
{
	RQR.r_clear();
	xrSRWLockGuard guard(&lock_visible, true);

	// All rays of this pass start at the eye: first the rays, then one search for the moving objects of all of them,
	// then each ray with its own part of the answers
	const collide::rq_target target = collide::rq_target(
		collide::rqtStatic | /**/collide::rqtObject | /**/collide::rqtObstacle);
	const u32 masks[2] = {CObjectSpace::spatial_types(target), STYPE_VISIBLEFORAI};
	trace_items.clear();
	trace_rays.clear();
	for (feel_visible_Item& Item : feel_visible)
	{
		trace_items.push_back(trace_item());
		trace_item& T = trace_items.back();
		T.range = 0.f;
		T.known = false;
		T.vis = 1.f;
		T.ray = u32(-1);
		T.form = (0 != Item.O->CFORM());
		if (!T.form)
			continue;

		T.position = Item.O->Position();
		T.point = Item.O->get_last_local_point_on_mesh(Item.cp_LP, Item.bone_id);
		T.dir.sub(T.point, P);
		T.range = T.dir.magnitude();
		if (fis_zero(T.range) || !(T.range > fuzzy_guaranteed))
			continue;

		T.dir.div(T.range);
		// check cache
		float _u, _v, _range;
		if (Item.Cache.result && Item.Cache.similar(P, T.dir, T.range))
		{
			// similar with previous query
			T.known = true;
			T.vis = Item.Cache_vis;
			// Log("cache 0");
		}
		else if (CDB::TestRayTri(P, T.dir, Item.Cache.verts, _u, _v, _range, false) && (_range > 0 && _range < T.range))
		{
			T.known = true;
			T.vis = 0.f;
			// Log("cache 1");
		}

		// An object in the way can only set vis to 0: no need to look for one if vis is too low already
		if (T.known && (T.vis < vis_threshold))
			continue;

		T.ray = trace_rays.size();
		spatial_ray ray;
		ray.start = P;
		ray.dir = T.dir;
		ray.range = T.range;
		ray.wants = T.known ? 2 : 3;
		ray.skip = Item.O->SpatialComponent.get(); // it does not hide itself, but its materials count if it is an obstacle
		ray.skip_for = 2;
		trace_rays.push_back(ray);
	}
	if (!trace_rays.empty())
		g_SpatialSpace->q_rays(trace_objects, masks, &trace_rays.front(), trace_rays.size(),
		                       m_owner ? m_owner->SpatialComponent.get() : nullptr);

	const trace_item* T = trace_items.empty() ? nullptr : &trace_items.front();
	xr_vector<feel_visible_Item>::iterator Dst = feel_visible.begin(), E = feel_visible.end();
	for (; Dst != E; Dst++, T++)
	{
		// Trace on a copy and store it whole, so a reader never gets a half-updated item
		feel_visible_Item Item = *Dst;
		feel_visible_Item* I = &Item;
		struct SStore
		{
			xrSRWLock& lock;
			feel_visible_Item& dst;
			const feel_visible_Item& src;

			~SStore()
			{
				xrSRWLockGuard guard(&lock, false);
				dst = src;
			}
		} store = {lock_result, *Dst, Item};

		if (!T->form)
		{
			I->fuzzy = -1;
			continue;
		}

		// verify relation
		// if (positive(I->fuzzy) && I->O->Position().similar(I->cp_LR_dst,lr_granularity) && P.similar(I->cp_LR_src,lr_granularity))
		// continue;

		I->cp_LR_dst = T->position;
		I->cp_LR_src = P;
		I->cp_LAST = T->point;

		//
		const float f = T->range;
		if (fis_zero(f))
		{
			I->fuzzy = 1.f;
			continue;
		}

		if (f > fuzzy_guaranteed)
		{
			const Fvector& D = T->dir;
			// setup ray defs & feel params
			collide::ray_defs RD(P, D, f, CDB::OPT_CULL, target);
			SFeelParam feel_params(this, &*I, vis_threshold);
			feel_params.vis = T->vis;
			if (!T->known)
			{
				// cache outdated. real query.
				VERIFY(!fis_zero(RD.dir.magnitude()));

				auto cb = [](collide::rq_result& result, LPVOID params) -> BOOL
				{
					SFeelParam* fp = (SFeelParam*)params;
					float vis = fp->parent->feel_vision_mtl_transp(result.O, result.element);
					fp->vis *= vis;
					if (nullptr == result.O && fis_zero(vis))
					{
						CDB::TRI* T = g_pGameLevel->ObjectSpace.GetStaticTris() + result.element;
						Fvector* V = g_pGameLevel->ObjectSpace.GetStaticVerts();
						fp->item->Cache.verts[0].set(V[T->verts[0]]);
						fp->item->Cache.verts[1].set(V[T->verts[1]]);
						fp->item->Cache.verts[2].set(V[T->verts[2]]);
					}
					return BOOL(fp->vis > fp->vis_threshold);
				};

#ifdef SPATIAL_CHANGE
				if (g_pGameLevel->ObjectSpace.RayQuerySight(RQR, RD, cb, &feel_params, feel_vision_test_callback, m_owner, sight_opaque, &trace_objects, T->ray))
#else
				if (g_pGameLevel->ObjectSpace.RayQuerySight(RQR, RD, cb, &feel_params, nullptr, m_owner, sight_opaque, &trace_objects, T->ray))
#endif
				{
					I->Cache_vis = feel_params.vis;
					I->Cache.set(P, D, f, TRUE);
				}
				else
				{
					// feel_params.vis = 0.f;
					// I->Cache_vis = feel_params.vis ;
					I->Cache.set(P, D, f, FALSE);
				}
				// Log("query");
			}
			// Log("Vis",feel_params.vis);

			RD.flags = CDB::OPT_ONLYFIRST;

			bool collision_found = false;

			// Without the owner and the object itself, see q_rays
			if ((T->ray != u32(-1)) && !(feel_params.vis < feel_params.vis_threshold))
				trace_objects.each(T->ray, 1, [&](ISpatial* Ptr)
				{
#ifdef SPATIAL_CHANGE
					if (Ptr->spatial.type & STYPE_FEELVISIONIGNORE)
						/* See through objects that have the flag. */
						return true;
#endif

					RQR.r_clear();
					ICollidable* collidable = Ptr->dcast_Collidable();
					if (!collidable) // its owner has been destroyed since the search
						return true;
					if (collidable->collidable.model && !collidable->collidable.model->_RayQuery(RD, RQR))
						return true;

					collision_found = true;
					return false;
				});

			if (collision_found)
				feel_params.vis = 0.f;

			if (feel_params.vis < feel_params.vis_threshold)
			{
				// INVISIBLE, choose next point
				I->fuzzy -= fuzzy_update_novis * dt;
				clamp(I->fuzzy, -.5f, 1.f);
				I->cp_LP = I->O->get_new_local_point_on_mesh(I->bone_id);
			}
			else
			{
				// VISIBLE
				I->fuzzy += fuzzy_update_vis * dt;
				clamp(I->fuzzy, -.5f, 1.f);
			}
		}
		else
		{
			// VISIBLE, 'cause near
			I->fuzzy += fuzzy_update_vis * dt;
			clamp(I->fuzzy, -.5f, 1.f);
		}
	}
	trace_objects.clear();
}
