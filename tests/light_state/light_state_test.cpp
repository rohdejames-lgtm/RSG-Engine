#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>
struct IRender_ObjectSpecific { int value = 7; };
static std::atomic<int> made{0}, gone{0};
struct IRenderable
{
	struct
	{
#ifdef OLD
		IRender_ObjectSpecific* pROS = nullptr;
#else
		std::atomic<IRender_ObjectSpecific*> pROS{nullptr};
#endif
		int pROS_Allowed = 1;
	} renderable;
	IRender_ObjectSpecific* renderable_ROS();
};
static struct
{
	IRender_ObjectSpecific* ros_create(IRenderable*) { ++made; return new IRender_ObjectSpecific; }
	void ros_destroy(IRender_ObjectSpecific*& p) { ++gone; delete p; p = nullptr; }
} the_render, *Render = &the_render;
#include "ros.inc"

int main()
{
	enum { Threads = 4, Objects = 20000 };
	std::vector<IRenderable> objects(Objects);
	std::vector<IRender_ObjectSpecific*> got[Threads];
	std::atomic<int> at[Threads] = {};
	std::vector<std::thread> pool;
	for (int t = 0; t < Threads; ++t)
		pool.emplace_back([&, t]
		{
			for (int i = 0; i < Objects; ++i)
			{
				at[t] = i; // everybody at the same object
				for (auto& other : at) while (other < i) std::this_thread::yield();
				got[t].push_back(objects[i].renderable_ROS());
			}
			at[t] = Objects;
		});
	for (std::thread& t : pool) t.join();
	int several = 0, wrong = 0;
	for (int i = 0; i < Objects; ++i)
	{
		IRender_ObjectSpecific* last = objects[i].renderable.pROS;
		bool same = true;
		for (auto& g : got) same = same && g[i] == last;
		several += !same; wrong += !last || last->value != 7;
		delete last;
	}
	const int left = made - gone - Objects;
	IRenderable none; none.renderable.pROS_Allowed = 0;
	std::printf("%d objects, 4 threads: %d with several light states, %d never freed\n", Objects, several, left);
#ifdef OLD
	return several == 0; // the fault has to show here, or this test proves nothing
#else
	return several || left || wrong || none.renderable_ROS();
#endif
}
