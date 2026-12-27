#include "stdafx.h"
#include "console_vars.h"

#include "physicscommon.h"

BOOL ph_console::g_bDebugDumpPhysicsStep = 0;
float ph_console::ph_tri_query_ex_aabb_rate = 1.3f;
int ph_console::ph_tri_clear_disable_count = 10;

float ph_console::phBreakCommonFactor = 0.01f;
float ph_console::phRigidBreakWeaponFactor = 1.f;

float ph_console::ph_step_time = fixed_step;

int ph_console::ph_mt_islands = 1;
float ph_console::ph_heap_wake_speed = 0.1f;
int ph_console::ph_quick_shuffle = 1; // the solver shuffles its rows with a small generator
int ph_console::ph_solver_rows8 = 1; // the big solver adds the sums of eight rows side by side, bit for bit the same
int ph_console::ph_step_budget = 15;
int ph_console::ph_activate_budget = 15;
