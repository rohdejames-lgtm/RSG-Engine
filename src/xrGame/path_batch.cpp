#include "stdafx.h"
#include "path_batch.h"
#include "ai_space.h"
#include "level_graph.h"
#include "game_graph.h"
#include "graph_engine.h"
#include "movement_manager.h"
#include "level_path_manager.h"
#include "detail_path_manager.h"
#include "level_path_builder.h"

__declspec(thread) CPathContext* g_path_context = nullptr;

CPathContext::CPathContext(const u32 max_vertex_count) : engine(xr_new<CGraphEngine>(max_vertex_count)) {}

CPathContext::~CPathContext() { xr_delete(engine); }

size_t CPathContext::memory() const { return engine->search_memory() + marks.memory(); }

namespace path_batch
{
	int workers = 0;
	int level_path_max_per_frame = 0;

	// Limit of searches started per frame (Quark movement_manager.cpp, level_path_builder.h).
	// Counted where a search is asked for, so it holds for a batch and for one by one.
	bool admit()
	{
		if (level_path_max_per_frame <= 0)
			return true;

		static u32 frame = u32(-1);
		static u32 admitted = 0;
		if (frame != Device.dwFrame)
		{
			frame = Device.dwFrame;
			admitted = 0;
		}

		if (admitted >= u32(level_path_max_per_frame))
			return false;

		++admitted;
		return true;
	}

	static xr_vector<CLevelPathBuilder*> queued;
	static xr_vector<CLevelPathBuilder*> running;
	static xr_vector<CPathContext*> contexts; // one per worker, made when first needed
	static xrCriticalSection restrictions;

	restriction_lock::restriction_lock()
	{
		if (g_path_context)
			restrictions.Enter();
	}

	restriction_lock::~restriction_lock()
	{
		if (g_path_context)
			restrictions.Leave();
	}

	static void run()
	{
		if (queued.empty())
			return;

		running.swap(queued);

		// Any step here can cancel a request, which leaves an empty entry
		for (u32 i = 0; i < running.size(); ++i)
			if (running[i])
				running[i]->object().prepare_level_path();

		const u32 count = running.size();
		// never more search spaces than threads to run them, whatever a settings file from another PC says
		const u32 used = _min(count, _min(u32(_max(workers, 1)), _max(CPU::pool_threads, u32(1))));
		const u32 vertex_count = ai().level_graph().search_vertex_count();
		while (contexts.size() < used)
		{
			CPathContext* context = xr_new<CPathContext>(_max(vertex_count, u32(ai().game_graph().header().vertex_count())));
			contexts.push_back(context);
			Msg("* mt_paths: %d search spaces for %d vertices each, %.1f MB at first", contexts.size(), vertex_count,
			    double(context->memory()) / 1048576.);
		}

		Device.Statistic->AI_Path.Begin();
		xr_atomic_u32 next(0);
		xr_parallel_for(u32(0), used, [&next, count](u32 worker)
		{
			PROF_EVENT("path_batch", PROF_CAT(Navigation));
			CPathContext* const previous = g_path_context;
			g_path_context = contexts[worker];
			for (u32 i; (i = next++) < count;)
				if (running[i])
				{
					g_path_context->open_all();
					running[i]->compute();
				}
			g_path_context = previous;
		});
		Device.Statistic->AI_Path.End();

		for (u32 i = 0; i < running.size(); ++i)
			if (running[i])
				running[i]->object().finish_level_path();

		running.clear();
	}

	void add(CLevelPathBuilder* builder)
	{
		// run() is one entry of seqParallel, so nothing else in that list runs beside it
		if (queued.empty())
			Device.seqParallel.push_back(xr_delegate<void()>(&run));
		queued.push_back(builder);
	}

	void remove(CLevelPathBuilder* builder)
	{
		queued.erase(std::remove(queued.begin(), queued.end(), builder), queued.end());
		std::replace(running.begin(), running.end(), builder, (CLevelPathBuilder*)nullptr);
	}

	void free_contexts()
	{
		for (u32 i = 0; i < contexts.size(); ++i)
		{
			const auto& storage = contexts[i]->engine->m_algorithm->data_storage();
			Msg("* mt_paths: search space %u took %.1f MB, %u of %u search tiles", i + 1, double(contexts[i]->memory()) / 1048576.,
			    storage.tiles_used(), storage.tile_count());
			xr_delete(contexts[i]);
		}
		contexts.clear();
	}
}
