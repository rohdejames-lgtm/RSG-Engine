#ifndef PH_HEAP_WAKE_H
#define PH_HEAP_WAKE_H
// Dead bodies in a heap: when a touch leaves a sleeping body asleep (ph_heap_wake_speed).
// Needs dxBody and dxWorld of ODE; nothing else of the engine, so tests/heap_wake builds it alone.

// Turning speed that counts like the speed along a line: a limb of 0.1 m that turns at 1 rad/s moves its end at 0.1 m/s
const dReal ph_heap_wake_turn = 10.f;

// Are 'count' bodies from 'first' on all slower than the limits? Goes by the list of an island
inline bool ph_bodies_slower(const dxBody* first, int count, dReal linear, dReal angular)
{
	const dReal linear_sq = linear * linear, angular_sq = angular * angular;
	for (const dxBody* body = first; body && count > 0; body = (const dxBody*)body->next, --count)
	{
		const dReal* l = body->lvel;
		const dReal* a = body->avel;
		// written so that a speed that is not a number counts as fast
		if (!(l[0] * l[0] + l[1] * l[1] + l[2] * l[2] < linear_sq) || !(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] < angular_sq))
			return false;
	}
	return true;
}

// A push counts like speed when it alone would bring a body to the speed limit within this time (seconds)
const dReal ph_heap_wake_push_time = 0.1f;

// Is one of 'count' bodies from 'first' on pushed or turned by a force from outside (a hit, a pull, a blast) that gives it
// more than the given gain of speed per second? The weight is not in these sums, ODE adds it inside the step.
// A body that a fixed side holds cannot get fast, so its speed alone does not show that something drives it
inline bool ph_bodies_pushed(const dxBody* first, int count, dReal linear_accel, dReal angular_accel)
{
	for (const dxBody* body = first; body && count > 0; body = (const dxBody*)body->next, --count)
	{
		const dReal* f = body->facc;
		const dReal* t = body->tacc;
		const dReal f_max = linear_accel * body->mass.mass;
		const dReal t_max = angular_accel * (body->mass.I[0] + body->mass.I[5] + body->mass.I[10]) / 3.f; // mean of the three axes
		// written so that a force that is not a number counts as a push
		if (!(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] < f_max * f_max) || !(t[0] * t[0] + t[1] * t[1] + t[2] * t[2] < t_max * t_max))
			return true;
	}
	return false;
}

// The body if it is one of 'world', else none: a contact holds the body of another object like the ground
inline dxBody* ph_body_of_world(dxBody* body, const dxWorld* world)
{
	return body && body->world == world ? body : 0;
}

#endif
