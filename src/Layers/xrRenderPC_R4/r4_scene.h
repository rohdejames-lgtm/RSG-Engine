#pragma once

#include "../xrRender/FSkinned.h"
#include "../../xrEngine/frame_log.h"

extern int ps_r2_mt_render_static;
extern int ps_r2_mt_render_dynamic;
extern int ps_r2_mt_finish_lists;

// Only the first opaque pass has one packet per static visual (m_static_seen).
// Sort once, then keep the packets alive and read-only through the last join.
class MainScenePass
{
	using Graph = CDSGraphManager;
	using Queue = R_dsgraph::RenderQueue;
	static constexpr u32 MinPackets = 256;
	static constexpr u32 MinDynamicPackets = 128;

	struct Range
	{
		u32 start = 0;
		u32 count = 0;
	};

	CRender& renderer;
	Graph& graph;
	CBackend& immediate;
	Queue& queue;
	Range ranges[RenderContext::SceneStaticCount];
	u32 workers = 0;
	u32 dynamic_cuts[RenderContext::SceneDynamicCount + 1] = {}; // counted over all passes, in the order they are drawn
	u32 dynamic_chunks = 0;

	// How the moving things are drawn: r2_mt_render_dynamic, and 3 takes the ways in turn, so that the same bodies are
	// timed in all of them. With mt_frame_log 1 the log gets a line for each way every 900 frames
	enum DynamicWay : u32 { OneList, SeveralLists, NoList, DynamicWays };
	struct DynamicCost
	{
		u64 pass; // all of render()
		u64 render_thread; // its part for the moving things: recording, waiting, playing or drawing
		u64 record; // sorting and recording or drawing, all threads together
		u64 longest; // the longest list of each frame
		u64 play; // finishing and executing the lists
		u64 bytes; // constants sent to the driver
		u32 maps, draws, lists, frames;
	};
	inline static DynamicCost dynamic_costs[DynamicWays] = {};
	u64 chunk_ticks[RenderContext::SceneDynamicCount] = {};
	DynamicCost cost = {}; // of this frame
	const bool timed = frame_log::on;

	static u32 dynamic_way()
	{
		return ps_r2_mt_render_dynamic == 3 ? Device.dwFrame % DynamicWays : std::min(u32(ps_r2_mt_render_dynamic), u32(NoList));
	}

	// Why the moving things of a frame were drawn without a list although one was wanted
	enum Refusal : u32 { FewMeshes, SoftwareSkinning, OtherVisual, ColdTexture, Refusals };
	inline static u32 refused[Refusals] = {};

	bool refuse(Refusal why) const
	{
		if (timed)
			++refused[why];
		return false;
	}

	static void log_refused()
	{
		u32 frames = 0;
		for (u32 count : refused)
			frames += count;
		if (!frames)
			return;
		Msg("* moving things, no list possible: %u frames (too few level meshes %u, bones on the processor %u, other kinds of mesh %u, texture not loaded %u)",
			frames, refused[FewMeshes], refused[SoftwareSkinning], refused[OtherVisual], refused[ColdTexture]);
		for (u32& count : refused)
			count = 0;
	}

	u64 now() const { return timed ? CPU::QPC() : 0; }

	void count_constants(const CBackend& commands, u32 draws, u32 maps, u64 bytes)
	{
		cost.draws += commands.stat.calls - draws;
		cost.maps += commands.stat.constant_maps - maps;
		cost.bytes += commands.stat.constant_bytes - bytes;
	}

	void log_cost(u32 way)
	{
		DynamicCost& sum = dynamic_costs[way];
		sum.pass += cost.pass;
		sum.render_thread += cost.render_thread;
		sum.record += cost.record;
		sum.longest += cost.longest;
		sum.play += cost.play;
		sum.bytes += cost.bytes;
		sum.maps += cost.maps;
		sum.draws += cost.draws;
		sum.lists += cost.lists;
		++sum.frames;
		u32 frames = 0;
		for (const DynamicCost& c : dynamic_costs)
			frames += c.frames;
		if (frames < 900)
			return;
		static const LPCSTR names[DynamicWays] = {"one list", "several lists", "no list"};
		for (u32 i = 0; i < DynamicWays; ++i)
		{
			DynamicCost& c = dynamic_costs[i];
			if (c.frames)
			{
				const double ms = 1000. / double(CPU::qpc_freq) / c.frames;
				Msg("* moving things, %s: %u frames, scene pass %.3f ms, render thread %.3f | record %.3f, longest %.3f, play %.3f | %.0f draws, %.1f lists, %.0f maps, %.0f KB",
					names[i], c.frames, c.pass * ms, c.render_thread * ms, c.record * ms, c.longest * ms, c.play * ms,
					double(c.draws) / c.frames, double(c.lists) / c.frames, double(c.maps) / c.frames, double(c.bytes) / c.frames / 1024.);
			}
			c = {};
		}
		log_refused();
	}

	static bool static_mesh(u32 type)
	{
		return type == MT_NORMAL || type == MT_PROGRESSIVE || type == MT_TREE_ST || type == MT_TREE_PM;
	}

	static bool textures_ready(STextureList* textures)
	{
		if (textures)
			for (const auto& entry : *textures)
				if (auto* texture = entry.second._get(); texture && !texture->can_bind_async())
					return false;
		return true;
	}

	// Keep the longest safe run in each chunk. Gaps around videos and cold
	// textures are drawn on the immediate context in their original order.
	Range find_range(u32 begin, u32 end) const
	{
		Range best;
		u32 start = begin;
		STextureList* previous = nullptr;
		bool ready = true;
		for (u32 i = begin; i < end; ++i)
		{
			const auto& packet = queue[i];
			if (packet.pTextures != previous)
			{
				previous = packet.pTextures;
				ready = textures_ready(previous);
			}
			if (!ready || !static_mesh(packet.item.pVisual->Type))
				start = i + 1;
			else if (i + 1 - start > best.count)
				best = { start, i + 1 - start };
		}
		return best;
	}

	void begin(CBackend& commands, u32 id)
	{
		commands.context_id = id;
		commands.stat = {};
		const auto& camera = immediate.xforms;
		commands.set_xform_world(Fidentity);
		commands.set_xform_view(camera.m_v);
		commands.set_xform_project(camera.m_p);
		commands.set_xform_world_prev(camera.m_w_prev);
		commands.set_xform_view_prev(camera.m_v_prev);
		commands.set_xform_project_prev(camera.m_p_prev);
		renderer.Target->bind_scene_targets(commands);
		renderer.rmNormal(commands);
	}

	void start_static()
	{
		PROF_EVENT("Scene: prepare static", PROF_CAT(Rendering));
		const u32 size = u32(queue.size());
		Graph::sort_render_queue(queue);
		const u32 chunks = std::min(size / MinPackets, RenderContext::SceneStaticCount);
		u32 offloaded = 0;
		for (u32 i = 0; i < chunks; ++i)
		{
			const Range range = find_range(size * i / chunks, size * (i + 1) / chunks);
			if (range.count < MinPackets)
				continue;
			const u32 index = workers++;
			ranges[index] = range;
			offloaded += range.count;
			renderer.scene_static_tasks[index].run([this, index, range, caller = GetCurrentThreadId()]
			{
				if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
				PROF_EVENT("Scene: record static", PROF_CAT(Rendering));
				auto& commands = renderer.scene_static_cmd_lists[index];
				begin(commands, RenderContext::SceneStaticFirst + index);
				PROF_TAG("Scene static context", commands.context_id);
				PROF_TAG("Scene static packets", range.count);
				Graph::render_queue_range(commands, queue.data() + range.start, range.count, CRender::PHASE_NORMAL, true);
				if (ps_r2_mt_finish_lists)
					commands.finish_recording();
			});
		}
		PROF_TAG("Scene static workers", workers);
		PROF_TAG("Scene static on workers", offloaded);
	}

	// The render thread records the dynamic list while workers draw static
	// meshes. Streamed vertex data can be discarded before playback, so leave
	// particles, software skinning and unknown visuals on the immediate path.
	// Several lists are worth it without static meshes on workers too, one list is not.
	bool can_record_dynamic(bool several) const
	{
		if (graph.RGraph.mapDynamicPasses[0][0].empty())
			return false;
		if (!workers)
		{
			size_t total = 0;
			for (const auto& pass : graph.RGraph.mapDynamicPasses[0])
				total += pass.size();
			if (!several || total < 2 * MinDynamicPackets)
				return refuse(FewMeshes);
		}
		for (const auto& pass : graph.RGraph.mapDynamicPasses[0])
		{
			STextureList* previous = nullptr;
			for (const auto& packet : pass)
			{
				auto* visual = packet.item.pVisual;
				switch (visual->Type)
				{
				case MT_SKELETON_GEOMDEF_ST:
					if (static_cast<const CSkeletonX_ST*>(visual)->uses_software_skinning())
						return refuse(SoftwareSkinning);
					break;
				case MT_SKELETON_GEOMDEF_PM:
					if (static_cast<const CSkeletonX_PM*>(visual)->uses_software_skinning())
						return refuse(SoftwareSkinning);
					break;
				case MT_PROGRESSIVE:
				case MT_TREE_PM:
					// These meshes remember the last LOD in the visual itself.
					if (graph.m_static_seen.find(visual) != graph.m_static_seen.end())
						return refuse(OtherVisual);
					break;
				default:
					if (!static_mesh(visual->Type))
						return refuse(OtherVisual);
				}
				if (packet.pTextures != previous && !textures_ready(packet.pTextures))
					return refuse(ColdTexture);
				previous = packet.pTextures;
			}
		}
		return true;
	}

	// A packet without an object of its own is lit like the one before it, so no chunk may start there
	u32 cut_dynamic(u32 at) const
	{
		u32 base = 0;
		for (const auto& pass : graph.RGraph.mapDynamicPasses[0])
		{
			const u32 size = u32(pass.size());
			for (; at < base + size; ++at)
				if (IRenderable* object = pass[at - base].item.pObject; object && object->renderable_ROS())
					return at;
			base += size;
		}
		return base;
	}

	void record_dynamic_chunk(u32 index)
	{
		PROF_EVENT("r_dsgraph_render_dynamic", PROF_CAT(Rendering));
		const u64 start = now();
		auto& commands = renderer.scene_dynamic_cmd_lists[index];
		begin(commands, RenderContext::SceneDynamicFirst + index);
		const u32 from = dynamic_cuts[index];
		const u32 to = dynamic_cuts[index + 1];
		u32 base = 0;
		for (const auto& pass : graph.RGraph.mapDynamicPasses[0])
		{
			const u32 size = u32(pass.size());
			const u32 first = std::max(from, base);
			const u32 last = std::min(to, base + size);
			if (first < last)
				Graph::render_queue_range(commands, pass.data() + (first - base), last - first, CRender::PHASE_NORMAL, false);
			base += size;
		}
		PROF_TAG("Scene dynamic draws", commands.stat.calls);
		if (ps_r2_mt_finish_lists)
			commands.finish_recording();
		chunk_ticks[index] = now() - start;
	}

	// The queues stay as they are until submit_dynamic. A visual belongs to one object; the passes of one mesh remember
	// the same LOD in it. Script attachments submit one visual several times: two chunks may then write its last_lod, which
	// does no harm, a draw takes the LOD of its own packet, and which copy gives the matrix for the next motion vector is
	// open. What the parts of a body share is behind its UCalc_Mutex.
	void record_dynamic(bool several)
	{
		const u64 start = now();
		u32 total = 0;
		for (auto& pass : graph.RGraph.mapDynamicPasses[0])
			if (!pass.empty())
			{
				Graph::sort_render_queue(pass);
				total += u32(pass.size());
			}
		cost.record = now() - start; // the sort; the lists follow in submit_dynamic
		dynamic_chunks = 1;
		if (several)
			dynamic_chunks = std::clamp(total / MinDynamicPackets, 1u, RenderContext::SceneDynamicCount);
		for (u32 i = 1; i < dynamic_chunks; ++i)
			dynamic_cuts[i] = std::max(dynamic_cuts[i - 1], cut_dynamic(total * i / dynamic_chunks));
		dynamic_cuts[dynamic_chunks] = total;
		PROF_TAG("Scene dynamic chunks", dynamic_chunks);
		if (dynamic_chunks == 1)
		{
			record_dynamic_chunk(0);
			return;
		}
		renderer.scene_dynamic_jobs.reset(dynamic_chunks);
		for (u32 i = 0; i < dynamic_chunks - 1; ++i)
			renderer.scene_dynamic_tasks[i].run([this, caller = GetCurrentThreadId()]
			{
				if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
				renderer.scene_dynamic_jobs.work([this](u32 chunk) { record_dynamic_chunk(chunk); });
			});
		renderer.scene_dynamic_jobs.work([this](u32 chunk) { record_dynamic_chunk(chunk); });
	}

	void submit_dynamic()
	{
		if (dynamic_chunks > 1)
		{
			PROF_EVENT("Scene: join dynamic", PROF_CAT(Rendering));
			for (u32 i = 0; i < dynamic_chunks; ++i)
				renderer.scene_dynamic_jobs.wait(i);
			for (u32 i = 0; i < dynamic_chunks - 1; ++i)
				renderer.scene_dynamic_tasks[i].wait();
		}
		PROF_EVENT("Scene: submit dynamic", PROF_CAT(Rendering));
		const u64 start = now();
		for (u32 i = 0; i < dynamic_chunks; ++i)
		{
			auto& commands = renderer.scene_dynamic_cmd_lists[i];
			cost.record += chunk_ticks[i];
			cost.longest = std::max(cost.longest, chunk_ticks[i]);
			count_constants(commands, 0, 0, 0);
			submit(commands);
		}
		cost.lists = dynamic_chunks;
		cost.play = now() - start;
		if (!graph.bus_mask_runs())
			for (auto& pass : graph.RGraph.mapDynamicPasses[0])
				pass.clear();
	}

	void submit(CBackend& commands)
	{
		commands.submit();
	}

	void restore_scene()
	{
		// ExecuteCommandList(FALSE) reset the pipeline. Invalidate preserves
		// the view and projection matrices and drops their constant bindings.
		immediate.Invalidate();
		immediate.set_xform_world(Fidentity);
		renderer.Target->bind_scene_targets(immediate);
		renderer.rmNormal(immediate);
	}

	void finish_static(bool dynamic_deferred)
	{
		{
			PROF_EVENT("Scene: join static", PROF_CAT(Rendering));
			for (u32 i = 0; i < workers; ++i)
				renderer.scene_static_tasks[i].wait();
		}
		PROF_EVENT("Scene: submit static", PROF_CAT(Rendering));
		u32 cursor = 0;
		for (u32 i = 0; i < workers; ++i)
		{
			const auto& range = ranges[i];
			if (cursor < range.start)
			{
				if (i)
					restore_scene();
				else
					immediate.set_xform_world(Fidentity);
				Graph::render_queue_range(immediate, queue.data() + cursor, range.start - cursor, CRender::PHASE_NORMAL, true);
			}
			submit(renderer.scene_static_cmd_lists[i]);
			cursor = range.start + range.count;
		}
		// A second pass may reference the same visual, so it follows all
		// first-pass recordings. Skip the pipeline restore between lists.
		bool extra_pass = false;
		for (u32 i = 1; i < SHADER_PASSES_MAX; ++i)
			extra_pass |= !graph.RGraph.mapStaticPasses[0][i].empty();
		if (workers && (cursor < queue.size() || extra_pass || !dynamic_deferred))
			restore_scene();
		if (cursor < queue.size())
		{
			if (!workers)
				immediate.set_xform_world(Fidentity);
			Graph::render_queue_range(immediate, queue.data() + cursor, u32(queue.size()) - cursor, CRender::PHASE_NORMAL, true);
		}
		queue.clear();
		if (extra_pass)
			graph.r_dsgraph_render_static(0);
	}

public:
	explicit MainScenePass(CRender& owner) : renderer(owner), graph(owner.GMBase),
		immediate(graph.cmd_list), queue(graph.RGraph.mapStaticPasses[0][0]) {}

	void render()
	{
		PROF_TAG("Scene static total", u32(queue.size()));
		const u64 start = now();
		const bool split = renderer.o.mt_render && ps_r2_mt_render_static && queue.size() >= MinPackets;
		if (split)
			start_static();
		else
			graph.r_dsgraph_render_static(0);

		u32 way = dynamic_way();
		const bool in_turn = ps_r2_mt_render_dynamic == 3;
		const bool recordable = (way != NoList || in_turn) && can_record_dynamic(way == SeveralLists && !in_turn);
		const bool dynamic = way != NoList && recordable;
		if (!dynamic)
			way = NoList;
		PROF_TAG("Scene dynamic deferred", u32(dynamic));
		if (dynamic)
		{
			if (graph.bus_mask_runs())
				graph.r_dsgraph_bus_keep_xforms();
			const u64 begun = now();
			record_dynamic(way == SeveralLists);
			cost.render_thread += now() - begun;
		}
		if (split)
			finish_static(dynamic);
		if (dynamic)
		{
			const u64 begun = now();
			submit_dynamic();
			restore_scene();
			cost.render_thread += now() - begun;
		}
		else
		{
			if (graph.bus_mask_runs())
				graph.r_dsgraph_bus_keep_xforms();
			const auto before = immediate.stat;
			const u64 begun = now();
			graph.r_dsgraph_render_dynamic(0, !graph.bus_mask_runs());
			cost.render_thread = cost.record = cost.longest = now() - begun;
			count_constants(immediate, before.calls, before.constant_maps, before.constant_bytes);
		}
		if (timed)
		{
			cost.pass = now() - start;
			// Frames that cannot be recorded would only be in one of the three sums
			if (recordable || !in_turn)
				log_cost(way);
		}
	}
};
