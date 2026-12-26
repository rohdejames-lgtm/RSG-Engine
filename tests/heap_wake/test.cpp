// Physics of many bodies, with the engine's own ODE sources:
// 1. ph_bodies_slower looks at the own bodies of an island only, also while another island's chain hangs behind
// 2. a body that lies on a sleeping one through a contact with one fixed side stays where it is, in both orders of the
//    two sides, and the sleeper is not touched (ph_heap_wake_speed)
// 3. separate islands stepped on several threads give the same bits as one after the other (ph_islands_parallel)
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <thread>
#include <vector>
#include <atomic>
#include <ode/ode.h>
#include "objects.h"
#include "joint.h"
#include "PHHeapWake.h"

// The step tells the shapes of a body that it moved; these bodies have none
void dGeomMoved(dGeomID) {}
dGeomID dGeomGetBodyNext(dGeomID) { return 0; }
void dGeomSetBody(dGeomID, dBodyID) {}

static int faults = 0;
#define CHECK(what) do { if (!(what)) { ++faults; printf("FAULT line %d: %s\n", __LINE__, #what); } } while (0)

static dBodyID new_body(dWorldID world, dReal x, dReal y, dReal z)
{
	dBodyID body = dBodyCreate(world);
	dMass mass;
	dMassSetSphere(&mass, 1.f, 0.2f);
	dBodySetMass(body, &mass);
	dBodySetPosition(body, x, y, z);
	return body;
}

// The engine's dJointGroupEmpty leaves the contacts in the list of the world; CPHIsland::Unmerge then puts the list back
// to the joints that stay. The same here
struct own_joints
{
	dxWorld* world; dxJoint* first; int count;
	own_joints(dxWorld* w) : world(w), first(w->firstjoint), count(w->nj) {}
	void put_back()
	{
		world->firstjoint = first;
		world->nj = count;
		if (first) first->tome = (dObject**)&world->firstjoint;
	}
};

static void own_bodies()
{
	dWorldID a = dWorldCreate(), b = dWorldCreate();
	dBodyID a_body[3], b_body[2];
	for (int i = 0; i < 3; ++i) a_body[i] = new_body(a, 0, dReal(i), 0);
	for (int i = 0; i < 2; ++i) b_body[i] = new_body(b, 5, dReal(i), 0);
	// what CPHIsland::Merge does with the bodies: the first island's chain goes behind the second's last body
	dxBody* a_first = a->firstbody; // CPHIsland keeps these two as m_first_body
	dxBody* b_first = b->firstbody;
	dxBody* b_last = b_first;
	while (b_last->next) b_last = (dxBody*)b_last->next;
	b_last->next = a_first;

	CHECK(ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	CHECK(ph_bodies_slower(b_first, 2, 0.1f, 1.f));
	dBodySetLinearVel(b_body[0], 3.f, 0, 0); // the other object is fast: the first one still counts as slow
	CHECK(ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	CHECK(!ph_bodies_slower(b_first, 2, 0.1f, 1.f));
	dBodySetLinearVel(b_body[0], 0, 0, 0);
	dBodySetLinearVel(a_body[0], 0, 0.11f, 0); // a_body[0] is the last of its chain
	CHECK(!ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	CHECK(ph_bodies_slower(b_first, 2, 0.1f, 1.f)); // and b does not look past its own two
	dBodySetLinearVel(a_body[0], 0, 0.09f, 0);
	CHECK(ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	dBodySetAngularVel(a_body[1], 0, 0, 1.1f);
	CHECK(!ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	dBodySetAngularVel(a_body[1], 0, 0, std::nan(""));
	CHECK(!ph_bodies_slower(a_first, 3, 0.1f, 1.f));
	dBodySetAngularVel(a_body[1], 0, 0, 0);
	CHECK(ph_bodies_slower(a_first, 0, 0.1f, 1.f)); // no bodies

	CHECK(ph_body_of_world(a_body[0], a) == a_body[0]);
	CHECK(ph_body_of_world(a_body[0], b) == 0);
	CHECK(ph_body_of_world(0, a) == 0);
	b_last->next = 0; // unmerge
}

// 'upper' lies on 'sleeper'; g1_is_upper says which side of the contact it is. ODE's normal points into the first side
static void rest_on_sleeper(bool g1_is_upper, bool quick)
{
	dWorldID sleeping = dWorldCreate(), moving = dWorldCreate();
	dWorldSetGravity(moving, 0, -9.81f, 0);
	dBodyID sleeper = new_body(sleeping, 0, 0, 0);
	dBodyDisable(sleeper);
	const dReal radius = 0.2f, start = 2 * radius;
	dBodyID upper = new_body(moving, 0, start, 0);
	dxBody before;
	memcpy((void*)&before, (void*)sleeper, sizeof(dxBody));
	dJointGroupID group = dJointGroupCreate(0);
	own_joints own(moving);
	dReal lowest = start, highest = start;
	for (int step = 0; step < 500; ++step)
	{
		const dReal depth = radius - (dBodyGetPosition(upper)[1] - radius);
		if (depth > 0)
		{
			dContact c;
			memset(&c, 0, sizeof(c));
			c.surface.mu = 1.f;
			c.geom.pos[1] = radius;
			c.geom.normal[1] = g1_is_upper ? 1.f : -1.f;
			c.geom.depth = depth;
			dBodyID body_1 = g1_is_upper ? upper : sleeper, body_2 = g1_is_upper ? sleeper : upper;
			body_1 = ph_body_of_world(body_1, moving);
			body_2 = ph_body_of_world(body_2, moving);
			CHECK((body_1 == upper) != (body_2 == upper));
			dJointAttach(dJointCreateContact(moving, group, &c), body_1, body_2);
		}
		if (quick) dWorldQuickStep(moving, 0.01f); else dWorldStep(moving, 0.01f);
		dJointGroupEmpty(group);
		own.put_back();
		const dReal y = dBodyGetPosition(upper)[1];
		if (y < lowest) lowest = y;
		if (y > highest) highest = y;
	}
	// it neither sinks in nor is thrown off, and lies still at the end
	CHECK(lowest > start - 0.02f);
	CHECK(highest < start + 0.02f);
	CHECK(fabs(dBodyGetLinearVel(upper)[1]) < 0.11f);
	CHECK(ph_bodies_slower(moving->firstbody, 1, 0.11f, 1.f));
	CHECK(!memcmp((void*)&before, (void*)sleeper, sizeof(dxBody))); // no joint hung on the sleeper, nothing moved
}

// A body wedged in under a fixed side and pulled up, as when a dead body is dragged from under a sleeping one: its speed
// stays under the limit for good, only the force shows that something drives it
static void pushed_while_held()
{
	dWorldID moving = dWorldCreate();
	dWorldSetGravity(moving, 0, -9.81f, 0);
	dBodyID body = new_body(moving, 0, 0.2f, 0), other = new_body(moving, 3, 0.2f, 0);
	dMass mass;
	dBodyGetMass(body, &mass);
	const dReal speed = 0.1f, turn = speed * ph_heap_wake_turn, time = ph_heap_wake_push_time;
	const dReal pull = 3.f * 9.81f * mass.mass; // the capture pulls with a multiple of the weight
	dJointGroupID group = dJointGroupCreate(0);
	own_joints own(moving);
	bool slow = true, pushed = true;
	for (int step = 0; step < 100; ++step)
	{
		dBodyAddForce(body, 0, pull, 0);
		slow = slow && ph_bodies_slower(body, 1, speed, turn);
		pushed = pushed && ph_bodies_pushed(body, 1, speed / time, turn / time);
		dContact c;
		memset(&c, 0, sizeof(c));
		c.surface.mu = 1.f;
		c.geom.pos[1] = 0.4f;
		c.geom.normal[1] = -1.f; // the fixed side lies on top and pushes the body down
		c.geom.depth = std::max(dReal(0), dBodyGetPosition(body)[1] - 0.2f);
		dJointAttach(dJointCreateContact(moving, group, &c), body, 0);
		dWorldStep(moving, 0.01f);
		dJointGroupEmpty(group);
		own.put_back();
	}
	CHECK(slow); // the speed never told
	CHECK(pushed); // the force did, in every step
	CHECK(!ph_bodies_pushed(body, 1, speed / time, turn / time)); // the step used the force up: nothing drives it now
	// limits: a push below one that reaches the speed within the time does not count, one above does; turning likewise
	const dReal limit = speed / time * mass.mass;
	dBodyAddForce(body, 0.9f * limit, 0, 0);
	CHECK(!ph_bodies_pushed(body, 1, speed / time, turn / time));
	dBodyAddForce(body, 0.2f * limit, 0, 0);
	CHECK(ph_bodies_pushed(body, 1, speed / time, turn / time));
	dBodySetForce(body, 0, 0, 0);
	const dReal turn_limit = turn / time * (mass.I[0] + mass.I[5] + mass.I[10]) / 3.f;
	dBodyAddTorque(body, 0, 0.9f * turn_limit, 0);
	CHECK(!ph_bodies_pushed(body, 1, speed / time, turn / time));
	dBodyAddTorque(body, 0, 0.2f * turn_limit, 0);
	CHECK(ph_bodies_pushed(body, 1, speed / time, turn / time));
	dBodySetTorque(body, 0, 0, 0);
	dBodyAddForce(body, std::nan(""), 0, 0);
	CHECK(ph_bodies_pushed(body, 1, speed / time, turn / time));
	dBodySetForce(body, 0, 0, 0);
	// only the own bodies: 'other' is the last made, so the first of the list; 'body' comes behind it
	dBodyAddForce(body, 0, pull, 0);
	CHECK(!ph_bodies_pushed(moving->firstbody, 1, speed / time, turn / time));
	CHECK(ph_bodies_pushed(moving->firstbody, 2, speed / time, turn / time));
}

// One island: a few bodies that fall on the ground and on each other
struct island
{
	dWorldID world;
	dJointGroupID group;
	std::vector<dBodyID> bodies;
	void make(int seed)
	{
		world = dWorldCreate();
		dWorldSetGravity(world, 0, -9.81f, 0);
		group = dJointGroupCreate(0);
		const int count = 1 + seed % 5;
		for (int i = 0; i < count; ++i)
		{
			bodies.push_back(new_body(world, 0.01f * dReal(seed % 7), 0.2f + 0.39f * dReal(i), 0));
			if (i) // and a ball joint to the one below, as in a body of several parts
			{
				dJointID ball = dJointCreateBall(world, 0);
				dJointAttach(ball, bodies[i - 1], bodies[i]);
				dJointSetBallAnchor(ball, 0, 0.39f * dReal(i), 0);
			}
		}
	}
	void contacts()
	{
		for (dBodyID body : bodies)
		{
			const dReal depth = 0.2f - dBodyGetPosition(body)[1];
			if (depth <= 0) continue;
			dContact c;
			memset(&c, 0, sizeof(c));
			c.surface.mu = 1.f;
			c.geom.pos[0] = dBodyGetPosition(body)[0];
			c.geom.normal[1] = 1.f;
			c.geom.depth = depth;
			dJointAttach(dJointCreateContact(world, group, &c), body, 0);
		}
	}
	void step(bool quick)
	{
		own_joints own(world);
		contacts();
		if (quick) dWorldQuickStep(world, 0.01f); else dWorldStep(world, 0.01f);
		dJointGroupEmpty(group);
		own.put_back();
	}
};

static void islands_side_by_side(int steps)
{
	const int count = 160, threads = 8;
	std::vector<island> serial(count), parallel(count);
	for (int i = 0; i < count; ++i) { serial[i].make(i); parallel[i].make(i); }
	for (int s = 0; s < steps; ++s)
	{
		for (island& i : serial) i.step(false);
		std::atomic<int> next(0);
		std::vector<std::thread> pool;
		auto work = [&] { for (int i; (i = next++) < count;) parallel[i].step(false); };
		for (int t = 1; t < threads; ++t) pool.emplace_back(work);
		work();
		for (std::thread& t : pool) t.join();
	}
	int differ = 0;
	for (int i = 0; i < count; ++i)
		for (size_t b = 0; b < serial[i].bodies.size(); ++b)
		{
			const dxBody *one = serial[i].bodies[b], *two = parallel[i].bodies[b];
			if (memcmp(one->pos, two->pos, sizeof(one->pos)) || memcmp(one->lvel, two->lvel, sizeof(one->lvel)) ||
				memcmp(one->avel, two->avel, sizeof(one->avel)) || memcmp(one->q, two->q, sizeof(one->q)))
				++differ;
			CHECK(std::isfinite(two->pos[1]) && two->pos[1] > -0.1f && two->pos[1] < 3.f);
		}
	CHECK(differ == 0);
	// the quick solver shuffles its rows with a random number of its own thread: the same bits are not to be had, only sense
	for (int s = 0; s < steps; ++s)
	{
		std::atomic<int> next(0);
		std::vector<std::thread> pool;
		auto work = [&] { for (int i; (i = next++) < count;) parallel[i].step(true); };
		for (int t = 1; t < threads; ++t) pool.emplace_back(work);
		work();
		for (std::thread& t : pool) t.join();
	}
	for (island& i : parallel)
		for (dBodyID body : i.bodies)
			CHECK(std::isfinite(dBodyGetPosition(body)[1]) && dBodyGetPosition(body)[1] > -0.1f && dBodyGetPosition(body)[1] < 3.f);
}

int main(int argc, char** argv)
{
	own_bodies();
	for (int order = 0; order < 2; ++order)
		for (int quick = 0; quick < 2; ++quick)
			rest_on_sleeper(!!order, !!quick);
	pushed_while_held();
	islands_side_by_side(argc > 1 ? atoi(argv[1]) : 300);
	printf(faults ? "heap_wake: %d FAULTS\n" : "heap_wake: ok\n", faults);
	return faults ? 1 : 0;
}
