#pragma once

struct XRPHYSICS_API ph_console
{
	static BOOL g_bDebugDumpPhysicsStep; //= 0;
	static float ph_tri_query_ex_aabb_rate; //= 1.3f;
	static int ph_tri_clear_disable_count; //= 10;
	static float phBreakCommonFactor; //= 0.01f;
	static float phRigidBreakWeaponFactor; //= 1.f;
	static float ph_step_time; //=fixed_step;
	static int ph_mt_islands; //= 1;
	static float ph_heap_wake_speed; //= 0.1f;
	static int ph_quick_shuffle; //= 1;
	static int ph_solver_rows8; //= 1;
	static int ph_step_budget; //= 15;
	static int ph_activate_budget; //= 15;
};
