// The queue of script animations of an NPC: one thread plays (the end callback), the game thread adds, clears and thinks.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <thread>
#define VERIFY(x)
#define IC inline
struct MotionID { int v = 0; explicit operator bool() const { return v != 0; } bool operator==(const MotionID& o) const { return v == o.v; } };
struct CBlend { void* CallbackParam; };
struct Script { MotionID m; int* own; Script(int v) : own(new int(v)) { m.v = v; } Script(const Script& o) : m(o.m), own(new int(o.m.v)) {} ~Script() { delete own; } MotionID animation() const { return m; } };
struct CStalkerAnimationPair { MotionID m; int ended = 0; MotionID animation() const { return m; } void reset() { m.v = 0; } void on_animation_end() { ++ended; } };
struct Object;
struct CStalkerAnimationManager {
	typedef std::deque<Script> SCRIPT_ANIMATIONS;
	SCRIPT_ANIMATIONS m_script_animations; CStalkerAnimationPair m_script;
	std::atomic<bool> m_script_animation_ended{false}; bool m_call_script_callback = false, m_start_new_script_animation = false;
	const SCRIPT_ANIMATIONS& script_animations() const { return m_script_animations; }
	CStalkerAnimationPair& script() { return m_script; }
	static void script_play_callback(CBlend*); void take_ended_script_animation(); void pop_script_animation(); void clear_script_animations();
	int told = 0;
	void think() { // play_delayed_callbacks and play_script, as far as the queue goes
		TAKE
		if (m_call_script_callback) { m_call_script_callback = false; ++told; }
		if (!m_script_animations.empty()) { m_script.m = m_script_animations.front().animation(); if (*m_script_animations.front().own != m_script.m.v) abort(); }
		else m_script.reset(); }
};
struct Object { CStalkerAnimationManager a; CStalkerAnimationManager& animation() { return a; } };
typedef Object CAI_Stalker;
#include "real.inc"
int main(int argc, char** argv)
{
	Object o; auto& a = o.a; CBlend b{&o};
	// one after the other: the order of things a script sees
	a.m_script_animations.push_back(1); a.m_script_animations.push_back(1); a.m_script_animations.push_back(2); a.think();
	a.script_play_callback(&b); a.think();
	bool ok = a.m_script_animations.size() == 2 && a.told == 1 && a.m_script.m.v == 1; // the same animation twice: only one goes
	a.script_play_callback(&b); a.clear_script_animations(); a.m_script_animations.push_back(1); a.think();
	ok = ok && a.m_script_animations.size() == 1 && a.told == 2; // an end before clear does not take the one added after it
	a.clear_script_animations(); a.think(); ok = ok && a.m_script_animations.empty() && a.told == 2;
	std::atomic<bool> stop{false};
	std::thread player([&] { while (!stop) { a.script_play_callback(&b); for (volatile int i = 0; i < 40; ++i); } });
	const int rounds = atoi(argv[1]);
	for (int r = 0; r < rounds; ++r) { if (r % 3 == 0) a.clear_script_animations(); a.m_script_animations.push_back(1 + r % 7); a.m_script_animations.push_back(1 + r % 5); a.think(); }
	stop = true; player.join(); a.clear_script_animations(); a.think(); ok = ok && a.m_script_animations.empty();
	printf("%d rounds, one thread ends animations, one adds and clears: %s, %d ends told\n", rounds, ok ? "ok" : "WRONG", a.told); return !ok;
}
