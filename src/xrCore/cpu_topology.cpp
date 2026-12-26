#include "stdafx.h"
#pragma hdrstop

#include "cpu_topology.h"
#include "thread_plan.h"
#include "thread_placement.h"
#include <concrt.h>
#include <intrin.h>
#include <cstring>
#include <map>

namespace
{
HybridDetect::PROCESSOR_INFO& TopologySnapshot()
{
	static HybridDetect::PROCESSOR_INFO snapshot;
	return snapshot;
}
}

void CPU::DetectTopology(_processor_info& processor)
{
	auto& snapshot = TopologySnapshot();
	HybridDetect::GetProcessorTopology(snapshot);

	const bool isIntel = std::strncmp(processor.v_name, "GenuineIntel", 12) == 0;
	bool intelHybrid = false;
	if (isIntel)
	{
		int registers[4]{};
		__cpuid(registers, 0);
		if (registers[0] >= 7)
		{
			__cpuidex(registers, 7, 0);
			intelHybrid = (static_cast<unsigned>(registers[3]) & (1u << 15)) != 0;
		}
	}
	processor.topology = Detail::SummarizeTopology(snapshot, isIntel, intelHybrid);
}

void CPU::LogTopology(const _processor_info& processor)
{
	const auto& snapshot = TopologySnapshot();
	const auto& topology = processor.topology;
	if (topology.cores_available)
	{
		Msg("* CPU topology (Windows-visible): %u cores / %u logical processors, %u processor groups",
			topology.n_cores, topology.n_threads, topology.n_groups);
		std::map<BYTE, std::pair<unsigned, unsigned>> classes;
		for (const auto& core : snapshot.cores)
		{
			auto& counts = classes[core.efficiencyClass];
			++counts.first;
			for (const auto& processors : core.processors)
				counts.second += Detail::CountProcessors(processors.Mask);
		}
		for (const auto& entry : classes)
			Msg("* CPU efficiency class %u: %u cores / %u logical processors",
				static_cast<unsigned>(entry.first), entry.second.first, entry.second.second);
	}
	else
	{
		if (snapshot.coreError == ERROR_SUCCESS)
			Msg("* CPU topology: no physical cores reported by Windows");
		else
			Msg("* CPU topology: unavailable (Windows error %lu)", snapshot.coreError);
	}

	if (std::strncmp(processor.v_name, "GenuineIntel", 12) == 0)
	{
		Msg("* CPU Intel hybrid capability: %s", topology.intel_hybrid ? "yes" : "no");
		if (topology.intel_core_classes_available)
			Msg("* CPU Intel P/E estimate (Windows efficiency classes): P %u cores / %u threads, E %u cores / %u threads",
				topology.n_p_cores, topology.n_p_threads, topology.n_e_cores, topology.n_e_threads);
		else
			Msg("* CPU Intel P/E classification: unknown (distinct hybrid core classes unavailable)");
	}

	if (topology.cpu_sets_available)
		Msg("* CPU sets (Windows-visible): %u", static_cast<unsigned>(snapshot.cpuSets.size()));
	else
	{
		if (snapshot.cpuSetError == ERROR_SUCCESS)
			Msg("* CPU sets: none reported by Windows");
		else
			Msg("* CPU sets: unavailable (Windows error %lu)", snapshot.cpuSetError);
	}

	if (!topology.l3_available)
	{
		if (snapshot.cacheError == ERROR_SUCCESS)
			Msg("* CPU L3 topology: no shared L3 caches reported by Windows");
		else
			Msg("* CPU L3 topology: unavailable (Windows error %lu)", snapshot.cacheError);
		return;
	}
	Msg("* CPU L3 topology: %u shared caches, %s sizes (%u..%u KiB)", topology.n_l3_caches,
		topology.asymmetric_l3 ? "asymmetric" : "uniform", topology.min_l3_bytes / 1024,
		topology.max_l3_bytes / 1024);
	for (size_t index = 0; index < snapshot.l3Caches.size(); ++index)
	{
		const auto& cache = snapshot.l3Caches[index];
		for (const auto& processors : cache.processors)
			Msg("* CPU L3[%u]: %u KiB shared, group %u mask 0x%016llX (%u logical processors)%s",
				static_cast<unsigned>(index), static_cast<unsigned>(cache.size / 1024), static_cast<unsigned>(processors.Group),
				static_cast<unsigned long long>(processors.Mask), Detail::CountProcessors(processors.Mask),
				topology.asymmetric_l3 && cache.size == topology.max_l3_bytes ? " [larger-cache group]" : "");
	}
	if (std::strncmp(processor.v_name, "AuthenticAMD", 12) == 0 && topology.asymmetric_l3)
		Msg("* CPU AMD asymmetric L3 detected; cache sizes alone do not confirm 3D V-Cache");
}

unsigned CPU::GetProcessThreadCount()
{
	// A process mask cannot describe an application spanning several groups.
	if (GetActiveProcessorGroupCount() != 1)
		return 0;
	DWORD_PTR processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask))
		return 0;
	return Detail::CountProcessors(processMask & systemMask);
}

// Threads a parallel phase may use, the caller among them: the processors the process may run on, not more than
// -max-threads, not more than "most". 1 on a single processor
static unsigned s_thread_limit = 0; // of -max-threads; 0 - none

unsigned CPU::ParallelThreads(unsigned most)
{
	static const unsigned available = GetProcessThreadCount();
	unsigned count = available ? available : 1;
	if (s_thread_limit && s_thread_limit < count)
		count = s_thread_limit;
	return count < most ? count : (most ? most : 1);
}

// The pool behind xr_task_group and xr_parallel_for. Without -max-threads it uses every
// logical processor the process is allowed to run on
void CPU::LimitWorkers(const char* params)
{
	const unsigned available = GetProcessThreadCount();
	const char* option = params ? std::strstr(params, "-max-threads") : nullptr;
	unsigned limit = 0;
	if (!option || sscanf_s(option, "-max-threads %u", &limit) != 1 || limit < 1 || (available && limit >= available))
	{
		pool_threads = available ? available : (ID.n_threads ? ID.n_threads : 1);
		Msg("* CPU workers: all %u allowed logical processors", available);
		return;
	}
	// The main thread is not part of the pool
	const unsigned workers = limit > 1 ? limit - 1 : 1;
	pool_threads = limit;
	try
	{
		concurrency::Scheduler::SetDefaultSchedulerPolicy(concurrency::SchedulerPolicy(2,
			concurrency::MinConcurrency, 1u, concurrency::MaxConcurrency, workers));
		s_thread_limit = limit;
		Msg("* CPU workers: %u and the main thread, set by -max-threads", workers);
	}
	catch (const concurrency::default_scheduler_exists&)
	{
		Msg("! CPU workers: -max-threads ignored, the worker pool already runs");
		pool_threads = available ? available : (ID.n_threads ? ID.n_threads : 1);
	}
}

void CPU::ApplyAffinity(_processor_info& processor, bool disabled)
{
	if (disabled)
	{
		return;
	}
    Msg("* CPU affinity: automatic selection enabled by -cpu_affinity");

	// CPU Sets express a soft preference; use a process mask to exclude the
	// unwanted cores from existing and future threads. Do not truncate a
	// multi-group configuration to one group's mask.
	const WORD activeGroups = GetActiveProcessorGroupCount();
	if (activeGroups != 1)
	{
		Msg("* CPU affinity: unchanged (automatic hard affinity requires one processor group; Windows reports %u)",
			static_cast<unsigned>(activeGroups));
		return;
	}
	DWORD_PTR processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask))
	{
		Msg("* CPU affinity: unchanged (cannot query process mask, Windows error %lu)", GetLastError());
		return;
	}
	const KAFFINITY allowedMask = processMask & systemMask;
	if (allowedMask == 0)
	{
		Msg("* CPU affinity: unchanged (no usable process mask reported by Windows)");
		return;
	}
	processor.affinity_mask = allowedMask;
	const auto plan = Detail::SelectAffinity(TopologySnapshot(), processor, 0, allowedMask);
	if (!plan.HasPreference())
	{
		const char* reason = "no core exclusions needed";
		switch (plan.selection)
		{
		case Detail::AffinitySelection::TopologyUnavailable:
			reason = "processor topology unavailable or does not cover the allowed mask";
			break;
		case Detail::AffinitySelection::MultipleGroups:
			reason = "multiple processor groups are not supported for automatic hard affinity";
			break;
		case Detail::AffinitySelection::IntelClassesUnknown:
			reason = "Intel P/E classes unknown";
			break;
		case Detail::AffinitySelection::CacheTopologyIncomplete:
			reason = "X3D cache topology unavailable or incomplete";
			break;
		case Detail::AffinitySelection::NoAllowedPreferredProcessors:
			reason = "existing process restrictions permit no preferred cores";
			break;
		default:
			break;
		}
		Msg("* CPU affinity: unchanged (%s), mask 0x%016llX (%u logical processors)", reason,
			static_cast<unsigned long long>(allowedMask), Detail::CountProcessors(allowedMask));
		return;
	}

	const char* policy = plan.selection == Detail::AffinitySelection::IntelPerformance ?
		"Intel P-cores (Windows efficiency classes)" : "AMD X3D larger-L3 cores";
	const DWORD error = Detail::ApplyAffinityPlan(plan, allowedMask,
		[](KAFFINITY mask) { return SetProcessAffinityMask(GetCurrentProcess(), mask); });
	if (error != ERROR_SUCCESS)
	{
		Msg("* CPU affinity: unchanged (cannot apply %s, Windows error %lu)", policy, error);
		return;
	}
	processor.affinity_mask = plan.mask;
	Msg("* CPU affinity: %s%s, mask 0x%016llX -> 0x%016llX (%u of %u logical processors)",
		policy, plan.mask == allowedMask ? " already selected" : " selected",
		static_cast<unsigned long long>(allowedMask), static_cast<unsigned long long>(plan.mask),
		Detail::CountProcessors(plan.mask), Detail::CountProcessors(allowedMask));
}

CPU::ThreadPair CPU::PlanThreads(int mode)
{
	ThreadPair pair = {};
	DWORD_PTR processMask = 0, systemMask = 0;
	if (GetActiveProcessorGroupCount() != 1 || !GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask))
		return pair;
	const auto plan = Detail::PlanThreadPair(TopologySnapshot(), processMask & systemMask, mode);
	pair.main = plan.main;
	pair.game = plan.game;
	pair.domains = plan.domains;
	pair.separate = plan.separate;
	return pair;
}

static bool CpuSets(xr_vector<SYSTEM_CPU_SET_INFORMATION>& sets)
{
	ULONG size = 0;
	GetSystemCpuSetInformation(nullptr, 0, &size, GetCurrentProcess(), 0);
	if (!size)
		return false;
	xr_vector<u8> buffer(size);
	if (!GetSystemCpuSetInformation((PSYSTEM_CPU_SET_INFORMATION)buffer.data(), size, &size, GetCurrentProcess(), 0))
		return false;
	for (ULONG at = 0; at < size;)
	{
		const auto* info = (const SYSTEM_CPU_SET_INFORMATION*)(buffer.data() + at);
		if (!info->Size)
			return false;
		if (info->Type == CpuSetInformation)
		{
			sets.emplace_back();
			CopyMemory(&sets.back(), info, _min(size_t(info->Size), sizeof(SYSTEM_CPU_SET_INFORMATION)));
		}
		at += info->Size;
	}
	return !sets.empty();
}

bool CPU::PlanBestCores(int mode, ThreadPair& pair, u64& others)
{
	pair = {};
	others = 0;
	DWORD_PTR processMask = 0, systemMask = 0;
	xr_vector<SYSTEM_CPU_SET_INFORMATION> sets;
	if (mode <= 0 || GetActiveProcessorGroupCount() != 1 ||
		!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) || !CpuSets(sets))
		return false;

	struct core
	{
		int number, cache, rank;
		u64 mask;
	};
	xr_vector<core> cores;
	u64 all = 0;
	for (const auto& set : sets)
	{
		const auto& cpu = set.CpuSet;
		const u64 bit = cpu.LogicalProcessorIndex < 64 ? u64(1) << cpu.LogicalProcessorIndex : 0;
		if (cpu.Group != 0 || !(bit & processMask))
			continue;
		all |= bit;
		auto it = std::find_if(cores.begin(), cores.end(), [&](const core& c) { return c.number == cpu.CoreIndex; });
		if (it == cores.end())
			cores.push_back({cpu.CoreIndex, cpu.LastLevelCacheIndex, cpu.EfficiencyClass * 256 + cpu.SchedulingClass, bit});
		else
			it->mask |= bit;
	}
	if (cores.size() < 6)
		return false;
	std::stable_sort(cores.begin(), cores.end(), [](const core& a, const core& b) { return a.rank > b.rank; });
	if (cores.front().rank == cores.back().rank)
		return false;

	if (mode == 1)
	{
		// The second one from the same L3 cache: these two threads share the most data
		const auto second = std::find_if(cores.begin() + 1, cores.end(), [&](const core& c) { return c.cache == cores[0].cache; });
		if (second == cores.end())
			return false;
		pair.main = cores[0].mask;
		pair.game = second->mask;
		others = all & ~(pair.main | pair.game);
	}
	else if (mode == 3)
	{
		for (const core& c : cores)
			if (c.cache == cores[0].cache)
				others |= c.mask;
		if (others == all)
			return false;
	}
	else
		others = all & ~(cores[0].mask | cores[1].mask | cores[2].mask | cores[3].mask);
	return true;
}

void CPU::PlaceOthers(u64 mask)
{
	xr_vector<SYSTEM_CPU_SET_INFORMATION> sets;
	xr_vector<ULONG> ids;
	if (mask && !CpuSets(sets))
		return;
	for (const auto& set : sets)
		if (set.CpuSet.Group == 0 && set.CpuSet.LogicalProcessorIndex < 64 && (mask >> set.CpuSet.LogicalProcessorIndex & 1))
			ids.push_back(set.CpuSet.Id);
	if (SetProcessDefaultCpuSets(GetCurrentProcess(), ids.empty() ? nullptr : ids.data(), ULONG(ids.size())))
		Msg("* cores: all other threads prefer processors 0x%016llX (0: any)", mask);
	else
		Msg("! cores: Windows error %lu", GetLastError());
}

void CPU::PlaceThread(u64 mask, const char* who)
{
	// Wine has only a SetThreadSelectedCpuSets that does nothing and no Get, so Get decides. Both need Windows 10
	typedef BOOL (WINAPI* set_t)(HANDLE, const ULONG*, ULONG);
	typedef BOOL (WINAPI* get_t)(HANDLE, PULONG, ULONG, PULONG);
	static const HMODULE kernel = GetModuleHandleA("kernel32.dll");
	static const set_t set = (set_t)GetProcAddress(kernel, "SetThreadSelectedCpuSets");
	static const get_t get = (get_t)GetProcAddress(kernel, "GetThreadSelectedCpuSets");
	const HANDLE thread = GetCurrentThread();

	if (set && get)
	{
		ULONG ids[64], count = 0;
		for (const auto& cpu : TopologySnapshot().cpuSets)
			if (cpu.group == 0 && cpu.logicalProcessorIndex < 64 && (mask >> cpu.logicalProcessorIndex & 1) && count < 64)
				ids[count++] = cpu.id;
		if ((count || !mask) && set(thread, count ? ids : nullptr, count))
		{
			Msg("* mt_ccd: %s thread prefers processors 0x%016llX (CPU sets)", who, mask);
			return;
		}
	}

	DWORD_PTR processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) || !processMask)
		return;
	const DWORD_PTR wanted = mask & processMask ? DWORD_PTR(mask & processMask) : processMask;
	if (SetThreadAffinityMask(thread, wanted))
		Msg("* mt_ccd: %s thread kept on processors 0x%016llX (affinity)", who, u64(wanted));
	else
		Msg("! mt_ccd: %s thread cannot be placed, Windows error %lu", who, GetLastError());
}

int CPU::CurrentCache()
{
	struct table
	{
		signed char cache[64];
		table() { Detail::CacheOfProcessors(TopologySnapshot(), cache); }
	};
	static const table t;
	PROCESSOR_NUMBER n;
	GetCurrentProcessorNumberEx(&n);
	return n.Group == 0 && n.Number < 64 ? t.cache[n.Number] : -1;
}
