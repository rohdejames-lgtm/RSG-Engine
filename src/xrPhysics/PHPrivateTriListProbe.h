#pragma once

#include "xrPhysics.h"

namespace CDB { class MODEL; }

// Include after the engine precompiled header. Call only on the load owner
// after stock physics initialization, with physics quiescent and before actor
// spawn. Keep the unpublished ready preview model and its validated mounted
// materials alive through the call. Returns stationary sphere contacts, or -1
// when unavailable or given invalid probe inputs.
XRPHYSICS_API int PHProbePrivateTriListSphere(CDB::MODEL& model, const Fvector& center, float radius);
