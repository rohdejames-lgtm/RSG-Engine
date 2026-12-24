////////////////////////////////////////////////////////////////////////////
//	Module 		: object_handler_space.h
//	Created 	: 08.05.2004
//  Modified 	: 08.05.2004
//	Author		: Dmitriy Iassenev
//	Description : Object handler space
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "../xrCore/wide_id.h"

namespace ObjectHandlerSpace
{
	// A property or an operator of an object is one number: the object id above the property. An id has up to 20
	// bits (xrCore/wide_id.h), the lists below stay far under 4096. No item is the invalid id 65535
	const u32 object_id_shift = 12;
	const u32 state_mask = (1u << object_id_shift) - 1;
	static_assert(xr_wide_id_bits + object_id_shift <= 32, "object ids do not fit above the property");

	enum EWorldProperties
	{
		eWorldPropertyItemID = u32(0),
		eWorldPropertyHidden,
		eWorldPropertyShown,
		eWorldPropertyStrapped,
		eWorldPropertyStrapped2Idle,
		eWorldPropertySwitch1,
		eWorldPropertySwitch2,
		eWorldPropertyAimed1,
		eWorldPropertyAimed2,
		eWorldPropertyAiming1,
		eWorldPropertyAiming2,
		eWorldPropertyEmpty1,
		eWorldPropertyEmpty2,
		eWorldPropertyFull1,
		eWorldPropertyFull2,
		eWorldPropertyReady1,
		eWorldPropertyReady2,
		eWorldPropertyFiring1,
		eWorldPropertyFiringNoReload1,
		eWorldPropertyFiring2,
		eWorldPropertyAmmo1,
		eWorldPropertyAmmo2,
		eWorldPropertyIdle,
		eWorldPropertyIdleStrap,
		eWorldPropertyDropped,
		eWorldPropertyQueueWait1,
		eWorldPropertyQueueWait2,
		eWorldPropertyAimingReady1,
		eWorldPropertyAimingReady2,
		eWorldPropertyAimForceFull1,
		eWorldPropertyAimForceFull2,

		eWorldPropertyThrowStarted,
		eWorldPropertyThrowIdle,
		eWorldPropertyThrow,
		eWorldPropertyThreaten,

		eWorldPropertyPrepared,
		eWorldPropertyUsed,
		eWorldPropertyUseEnough,

		eWorldPropertyNoItems = u32((xr_wide_id_invalid << object_id_shift) | eWorldPropertyItemID),
		eWorldPropertyNoItemsIdle = u32((xr_wide_id_invalid << object_id_shift) | eWorldPropertyIdle),
		eWorldPropertyDummy = u32(-1),
	};

	enum EWorldOperators
	{
		eWorldOperatorShow = u32(0),
		eWorldOperatorDoShow,
		eWorldOperatorHide,
		eWorldOperatorDrop,
		eWorldOperatorStrapping,
		eWorldOperatorStrapping2Idle,
		eWorldOperatorUnstrapping,
		eWorldOperatorUnstrapping2Idle,
		eWorldOperatorStrapped,
		eWorldOperatorIdle,
		eWorldOperatorAim1,
		eWorldOperatorAim2,
		eWorldOperatorAimForceFull1,
		eWorldOperatorAimForceFull2,
		eWorldOperatorReload1,
		eWorldOperatorReload2,
		eWorldOperatorForceReload1,
		eWorldOperatorForceReload2,
		eWorldOperatorFire1,
		eWorldOperatorFireNoReload,
		eWorldOperatorFire2,
		eWorldOperatorSwitch1,
		eWorldOperatorSwitch2,
		eWorldOperatorQueueWait1,
		eWorldOperatorQueueWait2,
		eWorldOperatorAimingReady1,
		eWorldOperatorAimingReady2,
		eWorldOperatorGetAmmo1,
		eWorldOperatorGetAmmo2,

		eWorldOperatorThrowStart,
		eWorldOperatorThrowIdle,
		eWorldOperatorThrow,
		eWorldOperatorThreaten,
		eWorldOperatorAfterThreaten,

		eWorldOperatorPrepare,
		eWorldOperatorUse,

		eWorldOperatorNoItemsIdle = u32((xr_wide_id_invalid << object_id_shift) | eWorldOperatorIdle),
		eWorldOperatorDummy = u32(-1),
	};
};
