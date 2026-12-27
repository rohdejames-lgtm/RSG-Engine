////////////////////////////////////////////////////////////////////////////
//	Module 		: graph_engine_inline.h
//	Created 	: 21.03.2002
//  Modified 	: 03.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Graph engine inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC CGraphEngine::CGraphEngine(u32 max_vertex_count)
{
	m_algorithm = xr_new<CAlgorithm>(max_vertex_count);
	m_algorithm->data_storage().set_min_bucket_value(_dist_type(0));
	m_algorithm->data_storage().set_max_bucket_value(_dist_type(2000));

#ifndef AI_COMPILER
	m_solver_algorithm = xr_new<CSolverAlgorithm>(16 * 1024);
	m_string_algorithm = xr_new<CStringAlgorithm>(1024);
#endif // AI_COMPILER
}

IC CGraphEngine::~CGraphEngine()
{
	xr_delete(m_algorithm);
#ifndef AI_COMPILER
	xr_delete(m_solver_algorithm);
	xr_delete(m_string_algorithm);
#endif // AI_COMPILER
}

#ifndef AI_COMPILER
IC const CGraphEngine::CSolverAlgorithm& CGraphEngine::solver_algorithm() const
{
	return (*m_solver_algorithm);
}
#endif // AI_COMPILER

template <
	typename _Graph,
	typename _PathManager
>
IC bool CGraphEngine::find(_PathManager& path_manager)
{
#ifndef AI_COMPILER
	if (std::is_same<_Graph, CGameGraph>::value && rare_costs::on)
	{
		const u64 start = CPU::QPC();
		const bool found = m_algorithm->find(path_manager);
		const u64 ticks = CPU::QPC() - start;
		auto& storage = m_algorithm->data_storage();
		const u32 visited = storage.get_visited_node_count();
		rare_costs::add(rare_costs::game_graph_search, ticks, visited);
		// The goal is still the best open point, its f the length of the route. From 2000 on all points share the last
		// bucket; a search without result has seen the whole graph
		if (!found || storage.get_best().f() >= _dist_type(2000))
			rare_costs::add(rare_costs::game_graph_long, ticks, visited);
		return found;
	}
#endif
	return m_algorithm->find(path_manager);
}

template <
	typename _Graph,
	typename _Parameters
>
IC bool CGraphEngine::search(
	const _Graph& graph,
	const _index_type& start_node,
	const _index_type& dest_node,
	xr_vector<_index_type>* node_path,
	const _Parameters& parameters
)
{
	if (start_node == _index_type(-1) || dest_node == _index_type(-1))
		return false;

#ifndef AI_COMPILER
	if (!g_path_context) Device.Statistic->AI_Path.Begin();
	START_PROFILE("graph_engine", PROF_CAT(Navigation))
		START_PROFILE("graph_engine/search", PROF_CAT(Navigation))
#endif
			typedef CPathManager<_Graph, CAlgorithm::CDataStorage, _Parameters, _dist_type, _index_type, _iteration_type
			> CPathManagerGeneric;

			CPathManagerGeneric path_manager;

			// The range of the engine; the path search of a large level sets its own in setup
			m_algorithm->data_storage().set_min_bucket_value(_dist_type(0));
			m_algorithm->data_storage().set_max_bucket_value(_dist_type(2000));
			m_algorithm->data_storage().set_sorted(true);
			path_manager.setup(
				&graph,
				&m_algorithm->data_storage(),
				node_path,
				start_node,
				dest_node,
				parameters
			);

			bool successfull = find<_Graph>(path_manager);

#ifndef AI_COMPILER
			if (!g_path_context) Device.Statistic->AI_Path.End();
#endif
			return (successfull);
#ifndef AI_COMPILER
		STOP_PROFILE
	STOP_PROFILE
#endif
}

template <
	typename _Graph,
	typename _Parameters
>
IC bool CGraphEngine::search(
	const _Graph& graph,
	const _index_type& start_node,
	const _index_type& dest_node,
	xr_vector<_index_type>* node_path,
	_Parameters& parameters
)
{
	if (start_node == _index_type(-1) || dest_node == _index_type(-1))
		return false;

#ifndef AI_COMPILER
	if (!g_path_context) Device.Statistic->AI_Path.Begin();
	START_PROFILE("graph_engine", PROF_CAT(Navigation))
		START_PROFILE("graph_engine/search", PROF_CAT(Navigation))
#endif
			typedef CPathManager<_Graph, CAlgorithm::CDataStorage, _Parameters, _dist_type, _index_type, _iteration_type
			> CPathManagerGeneric;

			CPathManagerGeneric path_manager;

			// The range of the engine; the path search of a large level sets its own in setup
			m_algorithm->data_storage().set_min_bucket_value(_dist_type(0));
			m_algorithm->data_storage().set_max_bucket_value(_dist_type(2000));
			m_algorithm->data_storage().set_sorted(true);
			path_manager.setup(
				&graph,
				&m_algorithm->data_storage(),
				node_path,
				start_node,
				dest_node,
				parameters
			);

			bool successfull = find<_Graph>(path_manager);

#ifndef AI_COMPILER
			if (!g_path_context) Device.Statistic->AI_Path.End();
#endif
			return (successfull);
#ifndef AI_COMPILER
		STOP_PROFILE
	STOP_PROFILE
#endif
}

template <
	typename _Graph,
	typename _Parameters,
	typename _PathManager
>
IC bool CGraphEngine::search(
	const _Graph& graph,
	const _index_type& start_node,
	const _index_type& dest_node,
	xr_vector<_index_type>* node_path,
	const _Parameters& parameters,
	_PathManager& path_manager
)
{
	if (start_node == _index_type(-1) || dest_node == _index_type(-1))
		return false;

#ifndef AI_COMPILER
	if (!g_path_context) Device.Statistic->AI_Path.Begin();
	START_PROFILE("graph_engine", PROF_CAT(Navigation))
		START_PROFILE("graph_engine/search", PROF_CAT(Navigation))
#endif
			// The range of the engine; the path search of a large level sets its own in setup
			m_algorithm->data_storage().set_min_bucket_value(_dist_type(0));
			m_algorithm->data_storage().set_max_bucket_value(_dist_type(2000));
			m_algorithm->data_storage().set_sorted(true);
			path_manager.setup(
				&graph,
				&m_algorithm->data_storage(),
				node_path,
				start_node,
				dest_node,
				parameters
			);

			bool successfull = find<_Graph>(path_manager);

#ifndef AI_COMPILER
			if (!g_path_context) Device.Statistic->AI_Path.End();
#endif
			return (successfull);
#ifndef AI_COMPILER
		STOP_PROFILE
	STOP_PROFILE
#endif
}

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
IC bool CGraphEngine::search(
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
)
{
#ifndef AI_COMPILER
	if (!g_path_context) Device.Statistic->AI_Path.Begin();
	START_PROFILE("graph_engine", PROF_CAT(Navigation))
		START_PROFILE("graph_engine/proble_solver", PROF_CAT(Navigation))
#endif
			typedef CProblemSolver<T1, T2, T3, T4, T5, T6, T7, T8> CSProblemSolver;
			typedef CPathManager<CSProblemSolver, CSolverAlgorithm::CDataStorage, _Parameters, _solver_dist_type,
			                     _solver_index_type, GraphEngineSpace::_iteration_type> CSolverPathManager;

			CSolverPathManager path_manager;

			path_manager.setup(
				&graph,
				&m_solver_algorithm->data_storage(),
				node_path,
				start_node,
				dest_node,
				parameters
			);

			bool successfull = m_solver_algorithm->find(path_manager);

#ifndef AI_COMPILER
			if (!g_path_context) Device.Statistic->AI_Path.End();
#endif
			return (successfull);
#ifndef AI_COMPILER
		STOP_PROFILE
	STOP_PROFILE
#endif
}

template <
	typename _Graph,
	typename _Parameters
>
IC bool CGraphEngine::search(
	const _Graph& graph,
	const shared_str& start_node,
	const shared_str& dest_node,
	xr_vector<shared_str>* node_path,
	_Parameters& parameters
)
{
#ifndef AI_COMPILER
	if (!g_path_context) Device.Statistic->AI_Path.Begin();
	START_PROFILE("graph_engine", PROF_CAT(Navigation))
		START_PROFILE("graph_engine/search", PROF_CAT(Navigation))
#endif

			typedef CPathManager<_Graph, CStringAlgorithm::CDataStorage, _Parameters, float, shared_str, u32>
				CPathManagerGeneric;

			CPathManagerGeneric path_manager;

			path_manager.setup(
				&graph,
				&m_string_algorithm->data_storage(),
				node_path,
				start_node,
				dest_node,
				parameters
			);

			bool successfull = m_string_algorithm->find(path_manager);

#ifndef AI_COMPILER
			if (!g_path_context) Device.Statistic->AI_Path.End();
#endif
			return (successfull);
#ifndef AI_COMPILER
		STOP_PROFILE
	STOP_PROFILE
#endif
}

#endif // AI_COMPILER
