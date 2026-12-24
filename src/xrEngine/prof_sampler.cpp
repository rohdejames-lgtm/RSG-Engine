#include "stdafx.h"
#include "prof_sampler.h"
#include "prof_unwind.h"
#include <tlhelp32.h>
#include <mmsystem.h>
#include <vector>
#include <algorithm>
#include <iterator>
#include <string>
#include <process.h>

// No deadlock: between SuspendThread and ResumeThread (function capture) there are only GetThreadContext, which is
// a system call, and plain reads and one memcpy into memory that exists since the start. No allocation, no lock, no
// log, no exception handler. RtlLookupFunctionEntry can take the lock for dynamic function tables, and the module
// calls take the loader lock, so the stack is copied and walked after the thread runs again.
// Only one thread is suspended at a time, and never the sampler itself.

namespace prof_sampler
{
int rate = 0;
int all_threads = 0;
bool dump_wanted = false;
bool busy = false;
volatile unsigned long game_thread = 0;
lua_hooks lua = {};

namespace
{
enum : u32
{
	max_depth = 48,
	max_samples = 256 * 1024, // 400 bytes each; the oldest are overwritten: about 2 minutes of 2 threads at 1000 Hz
	max_frames = 64 * 1024,
	max_threads = 256,
	max_stack = 256 * 1024,
	others_per_tick = 4,
};

enum : u16
{
	f_main = 1,
	f_game = 2,
	f_wait = 4, // the innermost address is in a system call that waits
	f_lua = 8, // passed a frame of the Lua VM, interpreted or compiled
	f_compiled = 16, // passed compiled Lua code
	f_cut = 32, // the walk ended early
};

// Written to the file as it is
struct sample
{
	u64 time;
	u32 thread;
	u16 count;
	u16 flags;
	u64 pc[max_depth];
};
static_assert(sizeof(sample) == 16 + 8 * max_depth, "prof_report.py reads this layout");

struct frame_mark
{
	u64 time;
	u32 frame;
};

struct target
{
	DWORD id;
	HANDLE handle;
	const NT_TIB* tib;
	u64 cpu_start; // 100 ns
	u32 seen;
};

sample* samples = nullptr;
u64 samples_taken = 0;
frame_mark* frames = nullptr;
u64 frames_taken = 0;
u8* stack_buffer = nullptr;

target targets[max_threads];
u32 targets_count = 0;
u32 targets_scan = 0;
u32 targets_next = 0;

HANDLE thread = nullptr;
volatile LONG stop_wanted = 0;
int running_rate = 0;
DWORD main_thread = 0;
u64 start_time = 0;
u64 suspended_time = 0;
u64 suspended_max = 0;
u32 suspend_failed = 0;

typedef LONG (WINAPI* query_thread_t)(HANDLE, int, void*, ULONG, ULONG*);
query_thread_t query_thread = nullptr;
typedef HRESULT (WINAPI* thread_description_t)(HANDLE, PWSTR*);

const char* const wait_names[] =
{
	"NtWaitForSingleObject", "NtWaitForMultipleObjects", "NtWaitForAlertByThreadId", "NtWaitForKeyedEvent",
	"NtSignalAndWaitForSingleObject", "NtDelayExecution", "NtYieldExecution", "NtRemoveIoCompletion",
	"NtRemoveIoCompletionEx", "NtWaitForWorkViaWorkerFactory",
	"NtUserMsgWaitForMultipleObjectsEx", "NtUserGetMessage", "NtUserWaitMessage",
};
u64 wait_calls[std::size(wait_names)];

u64 now()
{
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return u64(t.QuadPart);
}

u64 cpu_time(HANDLE h)
{
	FILETIME created, ended, kernel, user;
	if (!GetThreadTimes(h, &created, &ended, &kernel, &user))
		return 0;
	return ((u64(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) + ((u64(user.dwHighDateTime) << 32) | user.dwLowDateTime);
}

target* find_target(DWORD id)
{
	for (u32 i = 0; i < targets_count; ++i)
	{
		target& t = targets[i];
		if (t.id != id)
			continue;
		// While the handle is open the id is not given to another thread
		if (WaitForSingleObject(t.handle, 0) == WAIT_TIMEOUT)
			return &t;
		CloseHandle(t.handle);
		t = targets[--targets_count];
		break;
	}
	if (targets_count == max_threads || id == GetCurrentThreadId())
		return nullptr;

	target t = {id};
	t.handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, id);
	if (!t.handle)
		return nullptr;
	struct
	{
		LONG status;
		void* teb;
		void* client[2];
		ULONG_PTR affinity;
		LONG priority, base_priority;
	} info = {};
	if (query_thread(t.handle, 0, &info, sizeof(info), nullptr) < 0 || !info.teb)
	{
		CloseHandle(t.handle);
		return nullptr;
	}
	t.tib = (const NT_TIB*)info.teb;
	t.cpu_start = cpu_time(t.handle);
	targets[targets_count] = t;
	return &targets[targets_count++];
}

void close_targets()
{
	for (u32 i = 0; i < targets_count; ++i)
		CloseHandle(targets[i].handle);
	targets_count = 0;
}

// Finds new threads and drops the ended ones
void scan_threads()
{
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
	if (snap == INVALID_HANDLE_VALUE)
		return;
	++targets_scan;
	THREADENTRY32 e;
	e.dwSize = sizeof(e);
	const DWORD process = GetCurrentProcessId();
	for (BOOL ok = Thread32First(snap, &e); ok; ok = Thread32Next(snap, &e))
	{
		if (e.th32OwnerProcessID != process)
			continue;
		if (target* t = find_target(e.th32ThreadID))
			t->seen = targets_scan;
	}
	CloseHandle(snap);
	for (u32 i = 0; i < targets_count;)
	{
		if (targets[i].seen == targets_scan || targets[i].id == main_thread)
		{
			++i;
			continue;
		}
		CloseHandle(targets[i].handle);
		targets[i] = targets[--targets_count];
	}
}

// The thread is suspended in here and nowhere else, see the rules at the top.
// The stack limits are read from the thread's own block, which exists as long as the thread does
__declspec(noinline) bool capture(const target& t, CONTEXT& context, prof_unwind::stack_copy& stack)
{
	if (SuspendThread(t.handle) == DWORD(-1))
		return false;
	// SuspendThread only asks for it; the thread stands still when GetThreadContext has returned
	bool ok = GetThreadContext(t.handle, &context) != FALSE;
	if (ok)
	{
		const u64 low = context.Rsp, top = u64(t.tib->StackBase);
		ok = low >= u64(t.tib->StackLimit) && low < top;
		if (ok)
		{
			stack.low = low;
			stack.size = top - low < max_stack ? top - low : max_stack;
			stack.copy = stack_buffer + (low & 15);
			memcpy(stack.copy, (const void*)low, size_t(stack.size));
		}
	}
	ResumeThread(t.handle);
	return ok;
}

bool is_code(u64 address)
{
	DWORD64 base;
	return address > 0x10000 && RtlLookupFunctionEntry(address, &base, nullptr) != nullptr;
}

void walk(CONTEXT& c, const prof_unwind::stack_copy& stack, u64 vm, sample& s)
{
	prof_unwind::rewrite(stack);
	DWORD64* const saved[] = {&c.Rsp, &c.Rbx, &c.Rbp, &c.Rsi, &c.Rdi, &c.R12, &c.R13, &c.R14, &c.R15};
	for (DWORD64* r : saved)
		*r = stack.moved(*r);

	// Addresses that lead nowhere end the walk, a damaged frame must not end the game
	__try
	{
		while (c.Rip && s.count < max_depth)
		{
			s.pc[s.count++] = c.Rip;
			const u64 rsp = c.Rsp;
			DWORD64 base = 0;
			PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
			void* module = nullptr;
			const bool in_vm = f && vm && base + f->BeginAddress == vm;
			if (in_vm || (!f && !RtlPcToFileHeader((void*)c.Rip, &module)))
			{
				prof_unwind::registers r = {c.Rip, c.Rsp, c.Rbx, c.Rbp, c.Rsi, c.Rdi};
				if (!prof_unwind::leave_lua(stack, c.Rsp + (in_vm ? 0 : prof_unwind::trace_save), r, is_code))
				{
					s.flags |= f_cut;
					break;
				}
				s.flags |= in_vm ? f_lua : f_lua | f_compiled;
				c.Rip = r.rip;
				c.Rsp = r.rsp;
				c.Rbx = r.rbx;
				c.Rbp = r.rbp;
				c.Rsi = r.rsi;
				c.Rdi = r.rdi;
			}
			else if (f)
			{
				void* data;
				DWORD64 establisher;
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &establisher, nullptr);
			}
			else if (s.count == 1)
			{
				// A function without unwind data uses no stack
				c.Rip = *(const u64*)c.Rsp;
				c.Rsp += 8;
			}
			else
			{
				s.flags |= f_cut;
				break;
			}
			// The outermost function leaves the stack at its top
			if (c.Rsp <= rsp || !stack.copied(c.Rsp))
			{
				if (c.Rip && c.Rsp != u64(stack.copy) + stack.size)
					s.flags |= f_cut;
				break;
			}
		}
		if (s.count == max_depth)
			s.flags |= f_cut;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s.flags |= f_cut;
	}
}

void take(const target& t, u16 role)
{
	static CONTEXT context; // too large and too aligned for every call, and there is one sampler
	context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
	prof_unwind::stack_copy stack;
	const u64 before = now();
	const bool ok = capture(t, context, stack);
	const u64 spent = now() - before;
	if (!ok)
	{
		++suspend_failed;
		return;
	}
	suspended_time += spent;
	suspended_max = _max(suspended_max, spent);

	// The job may have ended just before the thread stood still
	if ((role & f_game) && game_thread != t.id)
		role &= ~f_game;

	sample& s = samples[samples_taken % max_samples];
	s.time = before;
	s.thread = t.id;
	s.count = 0;
	s.flags = role;
	for (u64 call : wait_calls)
		if (call && context.Rip - call < 32)
			s.flags |= f_wait;
	walk(context, stack, u64(lua.vm), s);
	++samples_taken;

	if ((s.flags & f_lua) && (s.flags & (f_main | f_game)) && lua.tick)
		lua.tick();
}

unsigned __stdcall sampler_thread(void*)
{
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
	timeBeginPeriod(1);
	// 2 = CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, Windows 10 1803
	HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 2, TIMER_ALL_ACCESS);
	if (!timer)
		timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);

	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	const double period = double(frequency.QuadPart) / running_rate;
	double next = double(now());
	u32 random = 0x9E3779B9u;
	u32 tick = 0;
	while (!stop_wanted)
	{
		// Uneven steps, so that work that repeats at the same rate is not always hit or always missed
		random ^= random << 13;
		random ^= random >> 17;
		random ^= random << 5;
		next += period * (0.75 + 0.5 * (random / 4294967296.0));
		const double left = next - double(now());
		if (left > 0)
		{
			LARGE_INTEGER due;
			due.QuadPart = -LONGLONG(left * 10000000.0 / double(frequency.QuadPart));
			if (timer && due.QuadPart && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
				WaitForSingleObject(timer, 100);
			else
				Sleep(due.QuadPart < -10000 ? 1 : 0);
		}
		else if (left < -8 * period)
			next = double(now()); // too slow for this rate, do not catch up in a burst

		if (target* t = find_target(main_thread))
			take(*t, f_main | (game_thread == main_thread ? f_game : 0));
		const DWORD game = game_thread;
		if (game && game != main_thread)
			if (target* t = find_target(game))
				take(*t, f_game);

		if (all_threads)
		{
			if (tick % _max(1, running_rate / 4) == 0)
				scan_threads();
			for (u32 i = 0; i < others_per_tick && targets_count; ++i)
			{
				const target t = targets[targets_next++ % targets_count];
				if (t.id != main_thread && t.id != game)
					take(t, 0);
			}
		}
		++tick;
	}
	if (timer)
		CloseHandle(timer);
	timeEndPeriod(1);
	return 0;
}

void free_buffers()
{
	VirtualFree(samples, 0, MEM_RELEASE);
	VirtualFree(frames, 0, MEM_RELEASE);
	VirtualFree(stack_buffer, 0, MEM_RELEASE);
	samples = nullptr;
	frames = nullptr;
	stack_buffer = nullptr;
	close_targets();
}

void start()
{
	close_targets();
	const DWORD flags = MEM_RESERVE | MEM_COMMIT;
	if (!samples)
	{
		samples = (sample*)VirtualAlloc(nullptr, sizeof(sample) * max_samples, flags, PAGE_READWRITE);
		frames = (frame_mark*)VirtualAlloc(nullptr, sizeof(frame_mark) * max_frames, flags, PAGE_READWRITE);
		stack_buffer = (u8*)VirtualAlloc(nullptr, max_stack + 4096, flags, PAGE_READWRITE);
	}
	HMODULE ntdll = GetModuleHandleA("ntdll.dll"), win32u = GetModuleHandleA("win32u.dll");
	query_thread = (query_thread_t)GetProcAddress(ntdll, "NtQueryInformationThread");
	for (u32 i = 0; i < std::size(wait_names); ++i)
	{
		FARPROC call = GetProcAddress(ntdll, wait_names[i]);
		if (!call && win32u)
			call = GetProcAddress(win32u, wait_names[i]);
		wait_calls[i] = u64(call);
	}
	samples_taken = frames_taken = 0;
	suspended_time = suspended_max = 0;
	suspend_failed = 0;
	targets_next = 0;
	stop_wanted = 0;
	main_thread = GetCurrentThreadId();
	start_time = now();
	running_rate = rate;
	if (lua.reset)
		lua.reset();
	if (samples && frames && stack_buffer && query_thread)
		thread = (HANDLE)_beginthreadex(nullptr, 0, sampler_thread, nullptr, 0, nullptr);
	if (!thread)
	{
		Msg("! prof_sample: cannot start");
		free_buffers();
		rate = running_rate = 0;
		busy = false;
		return;
	}
	busy = true;
	Msg("* prof_sample: %d samples per second", rate);
}

void stop()
{
	stop_wanted = 1;
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
	thread = nullptr;
	running_rate = 0;
	if (lua.frame)
		lua.frame(false);
}

struct module_info
{
	u64 base, size;
	std::string path, name;
	std::vector<std::pair<u32, const char*>> exports;
};

void read_exports(module_info& m)
{
	const u8* const image = (const u8*)m.base;
	const IMAGE_NT_HEADERS64* nt = (const IMAGE_NT_HEADERS64*)(image + ((const IMAGE_DOS_HEADER*)image)->e_lfanew);
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
	if (!dir.Size)
		return;
	const IMAGE_EXPORT_DIRECTORY* e = (const IMAGE_EXPORT_DIRECTORY*)(image + dir.VirtualAddress);
	const u32* names = (const u32*)(image + e->AddressOfNames);
	const u16* ordinals = (const u16*)(image + e->AddressOfNameOrdinals);
	const u32* functions = (const u32*)(image + e->AddressOfFunctions);
	for (u32 i = 0; i < e->NumberOfNames; ++i)
		m.exports.emplace_back(functions[ordinals[i]], (const char*)(image + names[i]));
	std::sort(m.exports.begin(), m.exports.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
}

// Modules other than the game's: the name when the function is exported, else where the function starts
void write_symbol(FILE* f, u64 pc, module_info& m)
{
	const u32 offset = u32(pc - m.base);
	DWORD64 base;
	const RUNTIME_FUNCTION* entry = RtlLookupFunctionEntry(pc, &base, nullptr);
	auto next = std::upper_bound(m.exports.begin(), m.exports.end(), offset, [](u32 v, const auto& e) { return v < e.first; });
	const auto* found = next == m.exports.begin() ? nullptr : &*(next - 1);
	if (found && (entry ? found->first >= entry->BeginAddress : offset - found->first < 64))
		fprintf(f, "symbol %llx %s!%s\n", pc, m.name.c_str(), found->second);
	else
		fprintf(f, "symbol %llx %s+0x%x\n", pc, m.name.c_str(), entry ? u32(entry->BeginAddress) : offset);
}

void write_file()
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	string64 name;
	xr_sprintf(name, sizeof(name), "prof_%04u%02u%02u_%02u%02u%02u.prof", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	string_path path;
	FS.update_path(path, "$logs$", name);
	FILE* f = fopen(path, "wb");
	if (!f)
	{
		Msg("! prof_sample_dump: cannot write %s", path);
		return;
	}

	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	const u64 end = now();
	const u64 count = _min(samples_taken, u64(max_samples));
	fprintf(f, "xray-prof 1\nfrequency %llu\nstart %llu\nend %llu\n", u64(frequency.QuadPart), start_time, end);
	fprintf(f, "samples %llu\noverwritten %llu\nfailed %u\n", count, samples_taken - count, suspend_failed);
	fprintf(f, "suspended_us %.2f %.2f\n", samples_taken ? suspended_time * 1000000.0 / double(frequency.QuadPart) / samples_taken : 0.0,
		suspended_max * 1000000.0 / double(frequency.QuadPart));

	std::vector<module_info> modules;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
	if (snap != INVALID_HANDLE_VALUE)
	{
		MODULEENTRY32W e;
		e.dwSize = sizeof(e);
		for (BOOL ok = Module32FirstW(snap, &e); ok; ok = Module32NextW(snap, &e))
		{
			char utf8[MAX_PATH * 3];
			module_info m;
			m.base = u64(e.modBaseAddr);
			m.size = e.modBaseSize;
			WideCharToMultiByte(CP_UTF8, 0, e.szExePath, -1, utf8, sizeof(utf8), nullptr, nullptr);
			m.path = utf8;
			WideCharToMultiByte(CP_UTF8, 0, e.szModule, -1, utf8, sizeof(utf8), nullptr, nullptr);
			m.name = utf8;
			modules.push_back(m);
		}
		CloseHandle(snap);
	}
	const u64 exe = u64(GetModuleHandleA(nullptr));
	for (const module_info& m : modules)
		fprintf(f, "module %llx %llx %d %s\n", m.base, m.size, m.base == exe ? 1 : 0, m.path.c_str());

	const thread_description_t description = (thread_description_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
	for (u32 i = 0; i < targets_count; ++i)
	{
		const target& th = targets[i];
		char utf8[256] = "";
		PWSTR wide = nullptr;
		if (description && SUCCEEDED(description(th.handle, &wide)) && wide)
		{
			WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), nullptr, nullptr);
			LocalFree(wide);
		}
		fprintf(f, "thread %u %.1f %s\n", u32(th.id), (cpu_time(th.handle) - th.cpu_start) / 10000.0,
			th.id == main_thread ? "main" : utf8);
	}

	const u64 marks = _min(frames_taken, u64(max_frames));
	for (u64 i = frames_taken - marks; i < frames_taken; ++i)
		fprintf(f, "frame %llu %u\n", frames[i % max_frames].time, frames[i % max_frames].frame);

	std::vector<u64> addresses;
	for (u64 i = 0; i < count; ++i)
		addresses.insert(addresses.end(), samples[i].pc, samples[i].pc + samples[i].count);
	std::sort(addresses.begin(), addresses.end());
	addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
	for (module_info& m : modules)
	{
		auto it = std::lower_bound(addresses.begin(), addresses.end(), m.base);
		HMODULE keep = nullptr; // it may be unloaded meanwhile
		if (m.base == exe || it == addresses.end() || *it >= m.base + m.size ||
			!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)m.base, &keep))
			continue;
		read_exports(m);
		for (; it != addresses.end() && *it < m.base + m.size; ++it)
			write_symbol(f, *it, m);
		FreeLibrary(keep);
	}

	if (lua.write)
		lua.write(f);

	fprintf(f, "data\n");
	for (u64 i = samples_taken - count; i < samples_taken; ++i)
	{
		const sample& s = samples[i % max_samples];
		fwrite(&s, 16 + 8 * s.count, 1, f);
	}
	const bool ok = !ferror(f);
	if (fclose(f) || !ok)
		Msg("! prof_sample_dump: %s is not complete", path);
	else
		Msg("* prof_sample_dump: %llu samples in %s", count, path);
}
}

void shutdown()
{
	rate = 0;
	if (thread)
		stop();
}

void frame_begin()
{
	const bool dump = dump_wanted;
	dump_wanted = false;
	if (thread && (dump || rate != running_rate))
		stop();
	if (dump)
	{
		if (samples_taken)
			write_file();
		else
			Msg("! prof_sample_dump: no samples, set prof_sample first");
		samples_taken = 0;
		if (!rate)
		{
			free_buffers();
			busy = false;
			return;
		}
	}
	if (rate && !thread)
	{
		start();
		if (!thread)
			return;
	}
	if (!thread)
		return;
	frame_mark& mark = frames[frames_taken++ % max_frames];
	mark.time = now();
	mark.frame = Device.dwFrame;
	if (lua.frame)
		lua.frame(true);
}
}
