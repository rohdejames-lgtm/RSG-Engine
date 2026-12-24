// Two OnFrame a frame, as CHUDManager and Device.seqFrame call them. What is drawn after the second one must be the same
// with ui_script_dialogs_once 0 (also: every single update in the old order) and 1; with 1 script dialogs are updated
// once, all others twice as before.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define PROF_EVENT(...)
#define xr_vector std::vector

struct CUIWindow
{
	bool shown = false, enabled = true, script = false;
	int number = 0, updates = 0, seen = -1;
	std::function<void(CUIWindow&)> on_update;
	void Show(bool b) { shown = b; enabled = b; }
	void Enable(bool b) { enabled = b; }
	bool IsShown() { return shown; }
	bool IsEnabled() { return enabled; }
	bool is_script_dialog() const { return script; }
	int asleep = 0, asked = 0; // game.hud_marker_sleep
	bool sleeps_offscreen() { ++asked; return asleep && asleep--; }
	void Update() { on_update(*this); }
};
typedef CUIWindow CUIDialogWnd;

struct dlgItem
{
	CUIWindow* wnd;
	bool enabled = true;
	dlgItem(CUIWindow* w) : wnd(w) {}
	bool operator==(const dlgItem& i) const { return wnd == i.wnd && enabled == i.enabled; }
};

struct holder_base
{
	enum EScriptDialogs { eScriptDialogsAlways, eScriptDialogsLater, eScriptDialogsOnce };
	EScriptDialogs m_script_dialogs = eScriptDialogsAlways;
	std::vector<dlgItem> m_dialogsToRender, m_dialogsToRender_new;
	bool m_b_in_update = false, m_b_in_render = false;
	CUIDialogWnd* top = nullptr;
	CUIDialogWnd* TopInputReceiver() { return top; }
	void SetMainInputReceiver(CUIDialogWnd*, bool) { top = nullptr; }
	virtual void AddDialogToRender(CUIWindow*) = 0;
	virtual void RemoveDialogToRender(CUIWindow*) = 0;
	virtual void OnFrame() = 0;
	virtual ~holder_base() {}
};

namespace before
{
struct CDialogHolder : holder_base
{
	void AddDialogToRender(CUIWindow*) override; void RemoveDialogToRender(CUIWindow*) override; void OnFrame() override;
};
#include "before.inc"
}
namespace now
{
struct CDialogHolder : holder_base
{
	void AddNewDialogs();
	void AddDialogToRender(CUIWindow*) override; void RemoveDialogToRender(CUIWindow*) override; void OnFrame() override;
};
#include "now.inc"
}

// Every dialog shows what it saw at its last update: the frame. Some open or close another one, once
struct world
{
	std::unique_ptr<holder_base> holder;
	std::vector<std::unique_ptr<CUIWindow>> windows;
	std::string log, drawn;
	std::map<int, int> count;
	int frame = 0;

	world(holder_base* h, unsigned seed) : holder(h)
	{
		std::mt19937 g(seed);
		for (int i = 0; i < 24; ++i)
		{
			windows.emplace_back(new CUIWindow);
			CUIWindow& w = *windows.back();
			w.number = i;
			w.script = g() % 3 != 0;
			const int at = g() % 12, other = g() % 24, act = g() % 3;
			w.on_update = [this, at, other, act](CUIWindow& me)
			{
				++me.updates;
				++count[me.number];
				me.seen = frame;
				log += std::to_string(me.number) + " ";
				// Once: when the frame has come, not at each of the updates
				if (frame != at || me.number == other || done[me.number])
					return;
				done[me.number] = true;
				if (act == 0 && !windows[other]->shown)
					holder->AddDialogToRender(windows[other].get());
				if (act == 1 && windows[other]->shown)
					holder->RemoveDialogToRender(windows[other].get());
			};
			if (g() % 2)
				holder->AddDialogToRender(&w);
		}
		if (g() % 2)
			for (auto& w : windows)
				if (w->shown) { holder->top = w.get(); break; }
	}
	std::map<int, bool> done;

	void run(bool once)
	{
		count.clear();
		log += "| ";
		holder->m_script_dialogs = once ? holder_base::eScriptDialogsLater : holder_base::eScriptDialogsAlways;
		holder->OnFrame();
		if (once)
			holder->m_script_dialogs = holder_base::eScriptDialogsOnce;
		holder->OnFrame();
		std::vector<std::string> on_screen;
		for (const dlgItem& i : holder->m_dialogsToRender)
			if (i.enabled && i.wnd && i.wnd->shown)
				on_screen.push_back(std::to_string(i.wnd->number) + ":" + std::to_string(i.wnd->seen));
		std::sort(on_screen.begin(), on_screen.end());
		for (const std::string& s : on_screen)
			drawn += s + " ";
		drawn += "| ";
		++frame;
	}
};

// A dialog that sleeps is asked once instead of each update, and all the others are updated as ever
static void sleeping()
{
	std::vector<std::unique_ptr<CUIWindow>> windows;
	now::CDialogHolder holder;
	for (int i = 0; i < 6; ++i)
	{
		windows.emplace_back(new CUIWindow);
		windows[i]->script = i != 0;
		windows[i]->on_update = [](CUIWindow& me) { ++me.updates; };
		holder.AddDialogToRender(windows[i].get());
	}
	windows[2]->asleep = 3;
	windows[4]->asleep = 100;
	windows[5]->enabled = false;
	for (int f = 0; f < 10; ++f)
	{
		holder.m_script_dialogs = holder_base::eScriptDialogsLater;
		holder.OnFrame();
		holder.m_script_dialogs = holder_base::eScriptDialogsOnce;
		holder.OnFrame();
	}
	const int updates[] = {20, 10, 7, 10, 0, 0}, asked[] = {20, 10, 10, 10, 10, 0};
	for (int i = 0; i < 6; ++i)
		CHECK(windows[i]->updates == updates[i] && windows[i]->asked == asked[i]);
}

int main()
{
	sleeping();
	int script_updates[2] = {0, 0}, order_only = 0, stale[2] = {0, 0}, all = 0, twice = 0;
	for (unsigned seed = 0; seed < 4000; ++seed)
	{
		world old(new before::CDialogHolder, seed), off(new now::CDialogHolder, seed), on(new now::CDialogHolder, seed);
		for (int f = 0; f < 14; ++f)
		{
			const int top = on.holder->top ? on.holder->top->number : -1;
			old.run(false); off.run(false); on.run(true);
			// Nothing that is drawn shows an older frame
			// (only one that was opened by one that was opened in this very frame, before and now)
			for (world* w : {&old, &on})
				for (const dlgItem& i : w->holder->m_dialogsToRender)
					if (i.enabled && i.wnd && i.wnd->shown && i.wnd->IsEnabled())
						stale[w == &on] += i.wnd->seen != f, ++all;
			for (auto& c : old.count) if (old.windows[c.first]->script) script_updates[0] += c.second;
			for (auto& c : on.count) if (on.windows[c.first]->script)
			{
				script_updates[1] += c.second;
				// More than once: the top one stands in both lists; closed and opened again in the same frame
				twice += c.second > (c.first == top ? 2 : 1);
			}
		}
		CHECK(old.log == off.log && old.drawn == off.drawn);
		order_only += old.drawn != on.drawn;
	}
	std::printf("not updated in the frame that draws them: before %d, now %d, of %d; updated again after reopening: %d\n",
	            stale[0], stale[1], all, twice);
	CHECK(stale[1] <= stale[0] && twice * 1000 < all);
	std::printf("ok: updates of script dialogs %d -> %d; %d of 4000 runs in which dialogs open and close each other end on a different set\n",
	            script_updates[0], script_updates[1], order_only);
}
