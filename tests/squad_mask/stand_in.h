// The least of the engine that CAgentMemberManager and CAgentMemoryManager need. The functions themselves are cut out of
// the engine files by run.sh (member_part.h, member_inline_part.h, memory_part.h), once as they are and once as they were.
#pragma once
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <vector>
typedef unsigned long long u64; typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8; typedef int BOOL;
#define IC inline
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY failed: %s, line %d\n", #x, __LINE__); std::exit(1); } } while (0)
#ifdef OLD
#define VERIFY2(x, y) // a release build has no such check: this is what a player ran
#endif
#define NODEFAULT std::abort()
#define xr_delete(p) do { delete p; p = nullptr; } while (0)
template <typename T, typename A> T* xr_new(A a) { return new T(a); }
#define smart_cast dynamic_cast
template <typename T> using xr_vector = std::vector<T>;
int messages = 0;
void Msg(const char*, ...) { ++messages; }

// _flags as in xrCore/_flags.h, the part with the masks (cut out by run.sh)
#include "flags_part.h"
#ifdef OLD
typedef u64 squad_mask;
#else
#include "squad_mask.h"
#endif

namespace ALife { typedef u32 _OBJECT_ID; }
namespace MemorySpace { typedef squad_mask squad_mask_type; }
using namespace MemorySpace;
struct CEntity { virtual ~CEntity() = default; };
struct CAI_Stalker : CEntity
{
	u32 id = 0, m_group_place = 0;
	u32 ID() const { return id; }
	bool g_Alive() const { return true; }
	int g_Team() const { return 0; } int g_Squad() const { return 0; } int g_Group() const { return 0; }
};
struct CMemberOrder
{
	CAI_Stalker* stalker;
	explicit CMemberOrder(CAI_Stalker* s) : stalker(s) {}
	CAI_Stalker& object() const { return *stalker; }
};
struct CMemoryItem { u32 id; _flags<squad_mask_type> m_squad_mask, m_visible; };

struct CAgentManager;
struct CAgentMemberManager
{
	typedef xr_vector<CMemberOrder*> MEMBER_STORAGE;
	typedef MEMBER_STORAGE::iterator iterator;
	typedef MEMBER_STORAGE::const_iterator const_iterator;
	typedef MemorySpace::squad_mask_type squad_mask_type;
	CAgentManager* m_object;
	MEMBER_STORAGE m_members, m_combat_members;
	bool m_actuality = true;
	squad_mask_type m_combat_mask = 0;

	explicit CAgentMemberManager(CAgentManager* o) : m_object(o) {}
	~CAgentMemberManager() { for (CMemberOrder* m : m_members) delete m; }
	CAgentManager& object() const { return *m_object; }
	const MEMBER_STORAGE& members() const { return m_members; }
	MEMBER_STORAGE& members() { return m_members; }
	const squad_mask_type& combat_mask() const { return m_combat_mask; }
	void add(CEntity* member);
	void remove(CEntity* member);
	CMemberOrder& member(const CAI_Stalker* object);
	squad_mask_type mask(const CAI_Stalker* object) const;
	squad_mask_type mask(const ALife::_OBJECT_ID& id) const;
#ifdef OLD
	iterator member(squad_mask_type mask);
#else
	iterator member(const squad_mask_type& mask);
	u32 place(const CAI_Stalker* object) const;
#endif
	void register_in_combat(const CAI_Stalker* object);
	void unregister_in_combat(const CAI_Stalker* object);
	bool registered_in_combat(const CAI_Stalker* object) const;
	MEMBER_STORAGE& combat_members();
	squad_mask_type non_combat_members_mask() const;
};
struct CAgentMemoryManager
{
	typedef xr_vector<CMemoryItem> VISIBLES;
	typedef MemorySpace::squad_mask_type squad_mask_type;
	CAgentManager* m_object;
	VISIBLES seen, heard, hit_by;
	explicit CAgentMemoryManager(CAgentManager* o) : m_object(o) {}
	CAgentManager& object() const { return *m_object; }
	VISIBLES& visibles() { return seen; }
	VISIBLES& sounds() { return heard; }
	VISIBLES& hits() { return hit_by; }
	template <typename T> void reset_memory_masks(T& objects);
	void reset_memory_masks();
	template <typename T> void update_memory_masks(const squad_mask_type& mask, T& objects);
	void update_memory_mask(const squad_mask_type& mask, squad_mask_type& current);
	void update_memory_masks(const squad_mask_type& mask);
};
struct CAgentManager
{
	CAgentMemberManager members{ this };
	CAgentMemoryManager memories{ this };
	CAgentMemberManager& member() { return members; }
	CAgentMemoryManager& memory() { return memories; }
};
#include "member_inline_part.h"
#include "member_part.h"
#include "memory_part.h"
