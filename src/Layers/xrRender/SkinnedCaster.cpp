#include "stdafx.h"
#pragma hdrstop

#include "SkinnedCaster.h"
#include "../xrRenderDX10/dx10BufferUtils.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace
{
constexpr u32 MemoryLimit = 64 * 1024 * 1024; // of all lists; meshes beyond it keep the full one

std::mutex guard;
std::condition_variable wake;
std::deque<std::shared_ptr<SkinnedCaster>> waiting;
std::thread* worker = nullptr; // on the heap: an exit without stop() must not find a running thread in a destructor
std::atomic<bool> stopping{ false };
std::atomic<u32> memory_used{ 0 };

void set_vertex(caster_simplify::Vertex& to, const Fvector& P, const u16* bones, const float* weights, u32 count)
{
	to = {};
	to.p[0] = P.x;
	to.p[1] = P.y;
	to.p[2] = P.z;
	float rest = 1.f;
	for (u32 i = 0; i < count; ++i)
	{
		to.bone[i] = bones[i];
		to.weight[i] = i + 1 < count ? weights[i] : rest;
		rest -= to.weight[i];
	}
}
}

SkinnedCaster::~SkinnedCaster()
{
	_RELEASE(ib);
	memory_used.fetch_sub(bytes, std::memory_order_relaxed);
}

void SkinnedCaster::build()
{
	std::vector<caster_simplify::Vertex> vertices;
	if (*vertices1W)
	{
		vertices.resize(vertices1W.size());
		for (u32 i = 0; i < vertices.size(); ++i)
		{
			const vertBoned1W& v = vertices1W[i];
			const u16 bone = u16(v.matrix);
			set_vertex(vertices[i], v.P, &bone, nullptr, 1);
		}
	}
	else if (*vertices2W)
	{
		vertices.resize(vertices2W.size());
		for (u32 i = 0; i < vertices.size(); ++i)
		{
			// w is the share of the second bone
			const vertBoned2W& v = vertices2W[i];
			const u16 bones[2] = { v.matrix1, v.matrix0 };
			set_vertex(vertices[i], v.P, bones, &v.w, 2);
		}
	}
	else if (*vertices3W)
	{
		vertices.resize(vertices3W.size());
		for (u32 i = 0; i < vertices.size(); ++i)
		{
			const vertBoned3W& v = vertices3W[i];
			set_vertex(vertices[i], v.P, v.m, v.w, 3);
		}
	}
	else if (*vertices4W)
	{
		vertices.resize(vertices4W.size());
		for (u32 i = 0; i < vertices.size(); ++i)
		{
			const vertBoned4W& v = vertices4W[i];
			set_vertex(vertices[i], v.P, v.m, v.w, 4);
		}
	}

	std::vector<uint16_t> list;
	const bool good = !vertices.empty() && index_first + index_count <= indices.size() &&
		caster_simplify::Simplifier(vertices).run(*indices + index_first, index_count, list, levels,
			[] { return stopping.load(std::memory_order_relaxed); });
	const u32 size = u32(list.size() * sizeof(u16));
	if (!good || memory_used.load(std::memory_order_relaxed) + size > MemoryLimit ||
		FAILED(dx10BufferUtils::CreateIndexBuffer(&ib, list.data(), size)))
	{
		ib = nullptr;
		state.store(Failed, std::memory_order_release);
		return;
	}
	bytes = size;
	memory_used.fetch_add(size, std::memory_order_relaxed);
	state.store(Ready, std::memory_order_release);
}

void SkinnedCaster::work()
{
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
	for (;;)
	{
		std::shared_ptr<SkinnedCaster> caster;
		{
			std::unique_lock<std::mutex> lock(guard);
			wake.wait(lock, [] { return stopping.load(std::memory_order_relaxed) || !waiting.empty(); });
			if (stopping.load(std::memory_order_relaxed))
				return;
			caster = std::move(waiting.front());
			waiting.pop_front();
		}
		if (caster.use_count() > 1) // else its model is gone
			caster->build();
	}
}

const caster_simplify::Level* SkinnedCaster::pick(const std::shared_ptr<SkinnedCaster>& caster, float error)
{
	const u32 now = caster->state.load(std::memory_order_acquire);
	if (now == Ready)
	{
		for (u32 i = caster_simplify::LevelCount; --i;)
			if (caster->levels[i].error <= error)
				return &caster->levels[i];
		return &caster->levels[0];
	}
	u32 idle = Idle;
	if (now == Idle && caster->state.compare_exchange_strong(idle, Queued, std::memory_order_relaxed))
	{
		{
			std::lock_guard<std::mutex> lock(guard);
			waiting.push_back(caster);
			if (!worker)
			{
				stopping.store(false, std::memory_order_relaxed);
				worker = new std::thread(work);
			}
		}
		wake.notify_one();
	}
	return nullptr;
}

void SkinnedCaster::stop()
{
	std::thread* ending;
	std::deque<std::shared_ptr<SkinnedCaster>> dropped;
	{
		std::lock_guard<std::mutex> lock(guard);
		stopping.store(true, std::memory_order_relaxed);
		ending = worker;
		worker = nullptr;
		dropped.swap(waiting);
	}
	wake.notify_all();
	if (ending)
	{
		ending->join();
		delete ending;
	}
	for (const auto& caster : dropped)
		caster->state.store(Idle, std::memory_order_relaxed);
}
