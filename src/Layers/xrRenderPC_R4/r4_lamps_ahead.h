#pragma once

#include "../../xrEngine/frame_log.h"
#include "../xrRender/SkinOnce.h"
#include <atomic>
#include <thread>

extern int ps_r2_mt_lamps_ahead;

// The shadow maps of all lamps of the frame, recorded ahead (r2_mt_lamps_ahead).
// A lamp takes up to three quarters of the side of the atlas, so many atlases follow one another in a frame, each with
// few lamps. LocalShadowAtlas works on one atlas at a time, with four graphs at most: the render thread waits for each,
// and a lamp alone in its batch is done by the render thread. Here the lamps of all atlases lie in one line. Workers
// and the render thread take them from it, two at a time, and the render thread plays an atlas and lights the scene
// with it while the next ones are being recorded.
//
// Each recorder has a graph and a D3D context of its own and takes the parts of the line in rising order. So the lists
// of one context are played in the order they were recorded, which the constant buffers rely on (CBackend::Recording).
class LampsAhead
{
	using Pool = CDSGraphManagerPool;
	using ID = Pool::GraphContextID;

public:
	static constexpr u32 LampsPerPart = 2; // a list costs the render thread time, a long one makes it wait
	static constexpr u32 LampContexts = Pool::ContextLampLast + 1 - Pool::ContextLamp0;
	// The first shadow graph is left to the render thread, for lamps that need the immediate context
	static constexpr ID Late = Pool::ContextSunCascade0;
	static constexpr u32 MaxRecorders = LampContexts + Pool::WorkerContextCount - 1;
	static_assert(MaxRecorders - 1 == RenderContext::LampTaskCount);

	struct Lamp
	{
		light* source = nullptr;
		bool casts = false;
		bool late = false; // the recorder left it to the render thread
		bool grass_left = false; // the recorder drew all but the grass, which only the render thread draws
		bool decorative = false; // with casters: they are the objects tied to the lamp
		std::unique_ptr<CDSGraphManager::Casters> casters; // of a late lamp, collected by the recorder
	};
	using Line = std::vector<Lamp>; // xr_vector copies its elements, a lamp can only be moved

private:
	struct Part
	{
		u32 first = 0, count = 0;
		CBackend::Recording recording;
		std::atomic<bool> done{ false };
	};

	struct Log
	{
		u64 all, wait, record, play;
		u32 frames, lamps, atlases, lists, draws, late;
	};
	inline static Log log = {};

	CRender& renderer;
	Line& lamps;
	std::unique_ptr<Part[]> parts;
	u32 part_count = 0;
	u32 played = 0;
	u32 recorders = 0;
	u32 command_contexts[MaxRecorders] = {};
	u32 late_command_context = 0;
	std::atomic<u32> next{ 0 };
	std::atomic<u64> record_ticks{ 0 };
	const bool timed = frame_log::tables;
	u64 started = 0;

	static ID graph_id(u32 recorder)
	{
		return static_cast<ID>(recorder < LampContexts ? Pool::ContextLamp0 + recorder : Pool::ContextSunCascade1 + (recorder - LampContexts));
	}

	u64 now() const { return timed ? CPU::QPC() : 0; }

	u32 lease(ID id)
	{
		renderer.DSGraphPool.allocate_shadow_context(id, 0, STYPE_RENDERABLE | STYPE_RENDERABLESHADOW,
			{ true, false, false, false, true, false, false }, CRender::PHASE_SMAP);
		auto& commands = renderer.DSGraphPool.get_context(id).cmd_list;
		// Set again for every list. Without it release_context() does not close a list that was never begun
		const u32 command_context = commands.context_id;
		commands.context_id = CHW::IMM_CTX_ID;
		return command_context;
	}

	CDSGraphManager& begin(ID id, u32 command_context)
	{
		auto& graph = renderer.DSGraphPool.get_context(id);
		graph.cmd_list.context_id = command_context;
		graph.cmd_list.stat = {};
		return graph;
	}

	// draw(lamp, graph id, true): collects and records. False if the render thread has to record what was collected
	template <typename Draw>
	bool record_next(u32 recorder, const Draw& draw)
	{
		const u32 index = next.fetch_add(1, std::memory_order_relaxed);
		if (index >= part_count)
			return false;
		PROF_EVENT("Lamps ahead: record", PROF_CAT(Rendering));
		const u64 start = now();
		Part& part = parts[index];
		const ID id = graph_id(recorder);
		auto& graph = begin(id, command_contexts[recorder]);
		for (u32 i = part.first; i < part.first + part.count; ++i)
		{
			graph.first_object = i * 7; // neighbours begin with different bodies
			lamps[i].late = !draw(lamps[i], id, true);
			graph.clear_scene();
		}
		graph.cmd_list.take_recording(part.recording);
		if (timed)
			record_ticks.fetch_add(now() - start, std::memory_order_relaxed);
		part.done.store(true, std::memory_order_release);
		return true;
	}

public:
	// line: the lamps in the order they are drawn, those of one atlas side by side
	LampsAhead(CRender& owner, Line& line) : renderer(owner), lamps(line) {}
	LampsAhead(const LampsAhead&) = delete;
	LampsAhead& operator=(const LampsAhead&) = delete;

	template <typename Draw>
	void start(const Draw& draw)
	{
		started = now();
		skin_once::begin();
		const u32 count = u32(lamps.size());
		parts.reset(new Part[count]);
		for (u32 i = 0; i < count; ++part_count)
		{
			Part& part = parts[part_count];
			part.first = i;
			const u16 atlas = lamps[i].source->vis.smap_ID;
			while (i < count && part.count < LampsPerPart && lamps[i].source->vis.smap_ID == atlas)
				++i, ++part.count;
		}

		static const u32 processors = std::max(2u, std::thread::hardware_concurrency());
		recorders = std::min({ part_count, MaxRecorders, std::max(2u, processors - 1) });
		for (u32 i = 0; i < recorders; ++i)
			command_contexts[i] = lease(graph_id(i));
		late_command_context = lease(Late);
		PROF_TAG("Lamps ahead: lamps", count);
		PROF_TAG("Lamps ahead: recorders", recorders);
		// Recorder 0 is the render thread
		for (u32 i = 1; i < recorders; ++i)
			renderer.lamp_tasks[i - 1].run([this, i, &draw, caller = GetCurrentThreadId()]
			{
				if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
				while (record_next(i, draw)) {}
			});
	}

	// Plays the lists of the lamps [first, first + count), which are one atlas
	template <typename Draw, typename Grass>
	void play(u32 first, u32 count, const Draw& draw, const Grass& draw_grass)
	{
		++log.atlases;
		while (played < part_count && parts[played].first < first + count)
		{
			Part& part = parts[played++];
			VERIFY(part.first >= first);
			// Instead of waiting the render thread takes its share of the line
			while (!part.done.load(std::memory_order_acquire) && record_next(0, draw)) {}
			if (!part.done.load(std::memory_order_acquire))
			{
				PROF_EVENT("Lamps ahead: wait", PROF_CAT(Rendering));
				const u64 begun = now();
				for (u32 spin = 0; !part.done.load(std::memory_order_acquire); ++spin)
				{
					if (spin < 2000)
						_mm_pause();
					else
						std::this_thread::yield();
				}
				log.wait += now() - begun;
			}

			const u64 begun = now();
			if (part.recording.list)
			{
				++log.lists;
				log.draws += part.recording.stat.calls;
			}
			CBackend::play_recording(part.recording);
			log.play += now() - begun;

			for (u32 i = part.first; i < part.first + part.count; ++i)
			{
				Lamp& lamp = lamps[i];
				if (!lamp.late && !lamp.grass_left)
					continue;
				++log.late;
				auto& graph = begin(Late, late_command_context);
				if (lamp.late)
					draw(lamp, Late, false);
				else
					draw_grass(lamp.source, graph);
				graph.clear_scene();
				CBackend::Recording recording;
				graph.cmd_list.take_recording(recording);
				CBackend::play_recording(recording);
			}
		}
	}

	// After the last play(): every part is done, the tasks only have to find that out
	void finish()
	{
		VERIFY(played == part_count);
		for (u32 i = 1; i < recorders; ++i)
			renderer.lamp_tasks[i - 1].wait();
		skin_once::end();
		for (u32 i = 0; i < recorders; ++i)
			renderer.DSGraphPool.release_context(graph_id(i));
		renderer.DSGraphPool.release_context(Late);
		if (!timed)
		{
			log = {};
			return;
		}
		log.all += now() - started;
		log.record += record_ticks.load(std::memory_order_relaxed);
		log.lamps += u32(lamps.size());
		if (++log.frames < 900)
			return;
		const double ms = 1000. / double(CPU::qpc_freq) / log.frames;
		const double each = 1. / log.frames;
		Msg("* lamps ahead, %u passes: %.3f ms from start to end, of that waiting %.3f, playing %.3f | recording %.3f on all threads | "
			"%.1f lamps (%.1f by the render thread alone), %.1f atlases, %.1f lists, %.0f draws",
			log.frames, log.all * ms, log.wait * ms, log.play * ms, log.record * ms,
			log.lamps * each, log.late * each, log.atlases * each, log.lists * each, log.draws * each);
		log = {};
	}
};
