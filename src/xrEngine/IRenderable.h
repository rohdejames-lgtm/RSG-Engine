#ifndef IRENDERABLE_H_INCLUDED
#define IRENDERABLE_H_INCLUDED

#include "render.h"
#include "../xrCore/xrSyncronize.h"

namespace ShaderBus
{
	struct object_values;
}

//////////////////////////////////////////////////////////////////////////
// definition ("Renderable")
class ENGINE_API IRenderable:
	public ISpatialOwner
{
public:
	xrCriticalSection renderable_lock;
private:
	// dwTimeGlobal of the last pose worked out through this object. A pose can be made invalid after that, so it only
	// tells where there is nothing to gain; renderable_Render_safed asks the skeleton itself
	xr_atomic_u32 pose_time{0};
	void calculate_pose(bool with_track_callback);
public:

	struct
	{
		Fmatrix xform;
		IRenderVisual* visual;
		std::atomic<IRender_ObjectSpecific*> pROS;
		BOOL pROS_Allowed;
		// shader bus object mask bits a mod set on this object
		u32 bus_mask = 0;
		// own values on shader bus obj_ lanes, null while it has none
		ShaderBus::object_values* bus_values = nullptr;
	} renderable;
	static_assert(sizeof(renderable) == 96, "renderable grew");

public:
	IRenderable();
	virtual ~IRenderable();
	IRender_ObjectSpecific* renderable_ROS();
	BENCH_SEC_SCRAMBLEVTBL2
	virtual void renderable_Render(IDSGraphManager* DM) = 0;
	void renderable_Render_safed(IDSGraphManager* DM);
	// mt_bones_no_wait: works out the pose of this frame if it is not there, under renderable_lock.
	// A skeleton with a callback for its tracks is asked as often as before: only by the bones task and when it is drawn
	void renderable_Pose(bool with_track_callback);
	bool renderable_Posed() const;
	// As renderable_Pose, but false when another thread is at this object
	bool renderable_TryPose(bool with_track_callback);
	virtual void renderable_RenderUI() {}
	virtual BOOL renderable_ShadowGenerate() { return FALSE; };
	virtual BOOL renderable_ShadowReceive() { return FALSE; };
	// the renderable whose draw carries this one, null when it draws alone
	virtual IRenderable* renderable_Root() { return nullptr; }
	// the game object id a draw of this renderable belongs to, u16(-1) for none
	virtual xr_object_id renderable_ObjectID() { return xr_object_id::invalid(); }

	virtual float GetHotness() { return 0.0; }			//--DSR-- HeatVision
	virtual float GetTransparency() { return 0.0; }		//--DSR-- HeatVision
	virtual float GetGlowing() { return 0.0; }			//--DSR-- SilencerOverheat

	virtual IRenderable* dcast_Renderable() override { return this; }
};

#endif // IRENDERABLE_H_INCLUDED
