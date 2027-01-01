// Test of the node memory of CLevelGraph, for the builder only: see level_graph_check.cpp
#pragma once

class CLevelGraph;

namespace level_graph_check
{
	// Is the test asked for. Both calls below do nothing without it
	bool wanted();
	// Right after the nodes are read: plants the fault that is asked for, if any
	void plant(CLevelGraph& graph);
	// When the AI map of a level is ready: compares, writes one line [AI-NODES] PASS or FAIL, takes the fault out again
	void run(CLevelGraph& graph, LPCSTR level_name);
	// A page of a paged world came in, entry = id >> 15: every node is found again by its place, every link leads back
	void page(CLevelGraph& graph, u32 entry);
}
