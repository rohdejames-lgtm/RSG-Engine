// The engine's own functions that take an item out of an NPC's object planner, for items with low and high ids.
// Built with _GLIBCXX_DEBUG: reading the entry behind the last one ends the test.
#include "engine.h"
#include "src/xrGame/object_handler_space.h"

struct CObject
{
	xr_object_id id;
	xr_object_id ID() const { return id; }
};

// Sorted by key as xrServerEntities/associative_vector.h
struct evaluators
{
	typedef std::vector<std::pair<u32, int>> list;
	typedef list::iterator iterator;
	list data;
	iterator begin() { return data.begin(); }
	iterator end() { return data.end(); }
	iterator lower_bound(u32 key) { return std::lower_bound(data.begin(), data.end(), key, [](const std::pair<u32, int>& a, u32 b) { return a.first < b; }); }
};

struct CObjectHandlerPlanner
{
	typedef u32 _condition_type;
	typedef evaluators EVALUATORS;
	struct SOperator
	{
		u32 m_operator_id;
		const int* m_operator = &some_operator;
		static const int some_operator;
		const int* get_operator() const { return m_operator; }
		bool operator<(const u32& id) const { return m_operator_id < id; }
	};
	typedef std::vector<SOperator> OPERATOR_VECTOR;
	EVALUATORS m_evaluators;
	OPERATOR_VECTOR m_operators;

	// The game does not check whether the entry is there
	void remove_evaluator(u32 key)
	{
		auto i = m_evaluators.lower_bound(key);
		CHECK(i != m_evaluators.end() && i->first == key);
		m_evaluators.data.erase(i);
	}
	void remove_operator(u32 key)
	{
		auto i = std::lower_bound(m_operators.begin(), m_operators.end(), key);
		CHECK(i != m_operators.end() && i->m_operator_id == key);
		m_operators.erase(i);
	}
	// CActionPlanner's part: the action that ran when its item left
	typedef const int COperator;
	typedef const int* _operator_ptr;
	typedef u32 _edge_type;
	u32 m_current_action_id = 0;
	u32 current_action_id() const { return m_current_action_id; }
	COperator& action(u32 id) { return *get_operator(id); }
	_operator_ptr get_operator(const _edge_type& operator_id);
	COperator& current_action();
	void remove_evaluators(CObject* object);
	void remove_operators(CObject* object);
	_condition_type uid(const u32 id1, const u32 id0) const;
	bool object_action(u32 action_id, CObject* object);
	xr_object_id action_object_id(_condition_type action_id) const;

	void add(u32 id)
	{
		for (u32 state = 0; state < 40; ++state)
		{
			const u32 key = uid(id, state);
			m_evaluators.data.insert(m_evaluators.lower_bound(key), {key, 0});
			m_operators.insert(std::lower_bound(m_operators.begin(), m_operators.end(), key), SOperator{key});
		}
	}
	size_t count(u32 id)
	{
		size_t n = 0;
		for (auto& e : m_evaluators.data) n += action_object_id(e.first) == xr_object_id(id);
		for (auto& o : m_operators) n += action_object_id(o.m_operator_id) == xr_object_id(id);
		return n;
	}
};
const int CObjectHandlerPlanner::SOperator::some_operator = 7;
#define THROW(x)
#include "planner.inc"

int main()
{
	const u32 ids[] = {1, 500, 65533, 65534, 65536, 65537, 79891, xr_wide_id_max - 1, xr_wide_id_max};
	for (u32 a : ids)
		for (u32 b : ids)
			for (u32 first : {a, b})
			{
				CObjectHandlerPlanner planner;
				planner.add(xr_wide_id_invalid); // "no item", always there
				planner.add(a);
				if (b != a)
					planner.add(b);
				CObject object = {xr_object_id(first)};
				planner.remove_evaluators(&object);
				planner.remove_operators(&object);
				CHECK(planner.count(first) == 0);
				planner.m_current_action_id = planner.uid(first, 5); // it was in use
				CHECK(&planner.current_action() == &CObjectHandlerPlanner::SOperator::some_operator);
				CHECK(planner.count(xr_wide_id_invalid) == 80);
				CHECK(a == b || planner.count(first == a ? b : a) == 80);
				planner.remove_evaluators(&object); // an item that was never added: ammo, food
				planner.remove_operators(&object);
				object.id = xr_object_id(first == a ? b : a);
				planner.remove_evaluators(&object);
				planner.remove_operators(&object);
				CHECK(planner.m_evaluators.data.size() == 40 && planner.m_operators.size() == 40);
			}
	printf("planner_test: ok\n");
}
