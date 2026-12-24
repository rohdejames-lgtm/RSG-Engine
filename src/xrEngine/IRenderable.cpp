#include "stdafx.h"
#include "shader_bus.h"
#include "../xrcdb/ispatial.h"
#include "irenderable.h"
#include "ICollidable.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../Include/xrRender/Kinematics.h"
#include "../Include/xrRender/KinematicsAnimated.h"

ENGINE_API int mt_bones_no_wait = 1;

IRenderable::IRenderable()
{
	ISpatialOwner::spatial_create(g_SpatialSpace, this, STYPE_RENDERABLE);

	renderable.xform.identity();
	renderable.visual = nullptr;
	renderable.pROS = nullptr;
	renderable.pROS_Allowed = TRUE;
}

extern ENGINE_API xr_atomic_bool g_bRendering;

IRenderable::~IRenderable()
{
	VERIFY(!g_bRendering);
	Render->model_Delete(renderable.visual);
	if (IRender_ObjectSpecific* light = renderable.pROS.exchange(nullptr)) Render->ros_destroy(light);
	renderable.visual = NULL;
	ShaderBus::object_forget(this);
}

IRender_ObjectSpecific* IRenderable::renderable_ROS()
{
	IRender_ObjectSpecific* light = renderable.pROS.load(std::memory_order_acquire);
	if (light || !renderable.pROS_Allowed)
		return light;
	// The game thread and several recording threads may ask for a new object at once: the first light state counts
	IRender_ObjectSpecific* own = Render->ros_create(this);
	if (renderable.pROS.compare_exchange_strong(light, own, std::memory_order_acq_rel, std::memory_order_acquire))
		return own;
	Render->ros_destroy(own);
	return light;
}

// The caller holds renderable_lock
void IRenderable::calculate_pose(bool with_track_callback)
{
	IKinematics* kinematics = renderable.visual ? renderable.visual->dcast_PKinematics() : nullptr;
	if (!kinematics)
		return;

	IKinematicsAnimated* animated = kinematics->dcast_PKinematicsAnimated();
	const bool track_callback = animated && animated->GetUpdateTracksCalback();
	if (track_callback && !with_track_callback)
		return;

	kinematics->CalculateBones(TRUE);
	// The end of an animation may have replaced the model
	if (!track_callback && renderable.visual && renderable.visual->dcast_PKinematics() == kinematics)
		pose_time.store(Device.dwTimeGlobal, std::memory_order_release);
}

bool IRenderable::renderable_Posed() const
{
	return pose_time.load(std::memory_order_acquire) == Device.dwTimeGlobal;
}

void IRenderable::renderable_Pose(bool with_track_callback)
{
	if (renderable_Posed())
		return;
	xrCriticalSectionGuard guard(&renderable_lock);
	calculate_pose(with_track_callback);
}

bool IRenderable::renderable_TryPose(bool with_track_callback)
{
	if (renderable_Posed())
		return true;
	xrCriticalSectionTryGuard guard(&renderable_lock);
	if (!guard.owns_lock())
		return false;
	calculate_pose(with_track_callback);
	return true;
}

void IRenderable::renderable_Render_safed(IDSGraphManager* DM)
{
	xrCriticalSectionGuard guard(&renderable_lock);

	if (renderable.visual)
	{
		if (IKinematics* kinematics = renderable.visual->dcast_PKinematics())
			kinematics->CalculateBones(TRUE);
	}

	renderable_Render(DM);
}
