#pragma once
// ai_counters 1, the script memory part. Called by ai_counters::on_frame, main thread, no script running
namespace lua_counters
{
	void start();
	void stop();
	void report(u32 frames);
}
