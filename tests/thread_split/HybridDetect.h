#pragma once
// The structures of 3rd party/HybridDetect/HybridDetect.h without Windows
#include <cstdint>
#include <vector>
typedef uint64_t KAFFINITY;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef uint32_t DWORD;
struct GROUP_AFFINITY { KAFFINITY Mask; WORD Group; };
namespace HybridDetect
{
struct CORE_INFO { BYTE efficiencyClass = 0; std::vector<GROUP_AFFINITY> processors; };
struct CACHE_INFO { DWORD size = 0; std::vector<GROUP_AFFINITY> processors; };
struct PROCESSOR_INFO { std::vector<CORE_INFO> cores; std::vector<CACHE_INFO> l3Caches; };
}
