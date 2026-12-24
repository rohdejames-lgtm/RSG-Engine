#include "stdafx.h"
#include "shader_bus.h"
#include "../xrcdb/ispatial.h"
#include "irenderable.h"
#include "ICollidable.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../Include/xrRender/Kinematics.h"
#include "../Include/xrRender/KinematicsAnimated.h"

ENGINE_API int mt_bones_no_wait = 0;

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
	if (renderable.pROS) Render->ros_destroy(renderable.pROS);
	renderable.visual = NULL;
	renderable.pROS = NULL;
	ShaderBus::object_forget(this);
}

IRender_ObjectSpecific* IRenderable::renderable_ROS()
{
	if (0 == renderable.pROS && renderable.pROS_Allowed) renderable.pROS = Render->ros_create(this);
	return renderable.pROS;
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
