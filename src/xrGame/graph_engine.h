////////////////////////////////////////////////////////////////////////////
//	Module 		: graph_engine.h
//	Created 	: 21.03.2002
//  Modified 	: 26.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Graph engine
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "a_star.h"
#include "edge_path.h"
#include "vertex_manager_fixed.h"
#include "vertex_manager_hash_fixed.h"
#include "vertex_allocator_fixed.h"
#include "data_storage_bucket_list.h"
#include "data_storage_binary_heap.h"
#include "path_manager.h"
#include "graph_engine_space.h"
#include "profiler.h"
#include "path_batch.h"
#include "../xrCore/rare_costs.h"
#include <type_traits>

class CGameGraph;

#ifndef AI_COMPILER
#	include "operator_condition.h"
#	include "condition_state.h"
#	include "operator_abstract.h"
#endif // AI_COMPILER

namespace hash_fixed_vertex_manager
{
	IC u32 to_u32(GraphEngineSpace::CWorldState const& other)
	{
		return (other.hash_value());
	}
} // namespace hash_fixed_vertex_manager

using namespace GraphEngineSpace;

class CGraphEngine
{
public:
#ifndef AI_COMPILER
	typedef CDataStorageBinaryHeap CSolverPriorityQueue;
	typedef CDataStorageBinaryHeap CStringPriorityQueue;
#endif // AI_COMPILER
	typedef CDataStorageBucketList<u32, u32, 8 * 1024, false> CPriorityQueue;

	// The vertex number has all 32 bits, the "opened" flag its own place
	typedef CVertexManagerFixed<u32, u32> CVertexManager;

#ifndef AI_COMPILER
	typedef CVertexManagerHashFixed<
		u32,
		_solver_index_type,
		256,
		8 * 1024
	> CSolverVertexManager;
	typedef CVertexManagerHashFixed<
		u32,
		shared_str,
		128,
		1024
	> CStringVertexManager;
#endif // AI_COMPILER
#ifdef AI_COMPILER
	typedef CVertexAllocatorFixed<2*1024*1024>				CVertexAllocator;
#else
	enum { vertex_block = 64 * 1024 };
	typedef CVertexAllocatorFixed<vertex_block> CVertexAllocator;
	typedef CVertexAllocatorFixed<8 * 1024> CSolverVertexAllocator;
	typedef CVertexAllocatorFixed<1024> CStringVertexAllocator;
#endif // AI_COMPILER

	typedef CAStar<
		_dist_type,
		CPriorityQueue,
		CVertexManager,
		CVertexAllocator
	> CAlgorithm;

#ifndef AI_COMPILER
	typedef CAStar<
		_solver_dist_type,
		CSolverPriorityQueue,
		CSolverVertexManager,
		CSolverVertexAllocator,
		true,
		CEdgePath<
			_solver_edge_type,
			true
		>
	> CSolverAlgorithm;

	typedef CAStar<
		float,
		CStringPriorityQueue,
		CStringVertexManager,
		CStringVertexAllocator
	> CStringAlgorithm;
#endif // AI_COMPILER

	CAlgorithm* m_algorithm;

#ifndef AI_COMPILER
	CSolverAlgorithm* m_solver_algorithm;
	CStringAlgorithm* m_string_algorithm;
#endif // AI_COMPILER

private:
	// The search itself; those on the game graph are counted with mt_frame_log 1
	template <
		typename _Graph,
		typename _PathManager
	>
	IC bool find(_PathManager& path_manager);

public:

	IC CGraphEngine(u32 max_vertex_count);
	virtual ~CGraphEngine();
#ifndef AI_COMPILER
	IC const CSolverAlgorithm& solver_algorithm() const;

	// Bytes taken for searches on the level and the game graph: search tiles, buckets and the first block of search
	// vertices. A search over more vertices than that block holds takes further ones for a time
	size_t search_memory() const
	{
		const auto& storage = m_algorithm->data_storage();
		typedef typename std::decay<decltype(storage)>::type CStorage;
		return (sizeof(CStorage) + storage.index_memory() + size_t(vertex_block) * sizeof(typename CStorage::CGraphVertex));
	}
#endif // AI_COMPILER

	template <
		typename _Graph,
		typename _Parameters
	>
	IC bool search(
		const _Graph& graph,
		const shared_str& start_node,
		const shared_str& dest_node,
		xr_vector<shared_str>* node_path,
		_Parameters& parameters
	);

	template <
		typename _Graph,
		typename _Parameters
	>
	IC bool search(
		const _Graph& graph,
		const _index_type& start_node,
		const _index_type& dest_node,
		xr_vector<_index_type>* node_path,
		const _Parameters& parameters
	);

	template <
		typename _Graph,
		typename _Parameters
	>
	IC bool search(
		const _Graph& graph,
		const _index_type& start_node,
		const _index_type& dest_node,
		xr_vector<_index_type>* node_path,
		_Parameters& parameters
	);

	template <
		typename _Graph,
		typename _Parameters,
		typename _PathManager
	>
	IC bool search(
		const _Graph& graph,
		const _index_type& start_node,
		const _index_type& dest_node,
		xr_vector<_index_type>* node_path,
		const _Parameters& parameters,
		_PathManager& path_manager
	);

#ifndef AI_COMPILER
	template <
		typename T1,
		typename T2,
		typename T3,
		typename T4,
		typename T5,
		bool T6,
		typename T7,
		typename T8,
		typename _Parameters
	>
	IC bool search(
		const CProblemSolver<
			T1,
			T2,
			T3,
			T4,
			T5,
			T6,
			T7,
			T8
		>& graph,
		const _solver_index_type& start_node,
		const _solver_index_type& dest_node,
		xr_vector<_solver_edge_type>* node_path,
		const _Parameters& parameters
	);
#endif // AI_COMPILER
};

#include "graph_engine_inline.h"
