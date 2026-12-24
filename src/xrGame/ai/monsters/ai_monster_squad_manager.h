#pragma once

class CMonsterSquad;
class CEntity;

class CMonsterSquadManager
{
	//------------------------------------------------------------------------
	// Monster classification: Team -> Level -> Squad
	// Note: Its names differ from global ones, which are: Team -> Squad -> Group
	//		 but nesting hierarchy logically means the same
	//		 Team->Level->Squad used only for private members and functions
	//------------------------------------------------------------------------

	DEFINE_VECTOR(CMonsterSquad*, MONSTER_SQUAD_VEC, MONSTER_SQUAD_VEC_IT);
	DEFINE_VECTOR(MONSTER_SQUAD_VEC, MONSTER_LEVEL_VEC, MONSTER_LEVEL_VEC_IT);
	DEFINE_VECTOR(MONSTER_LEVEL_VEC, MONSTER_TEAM_VEC, MONSTER_TEAM_VEC_IT);

	MONSTER_TEAM_VEC team;

	// Object the squads were last cleaned of; 0 after any goal or command was written
	CObject* m_relcase_last = nullptr;

public:
	CMonsterSquadManager();
	~CMonsterSquadManager();

	void register_member(u8 team_id, u8 squad_id, u8 group_id, CEntity* e);
	void remove_member(u8 team_id, u8 squad_id, u8 group_id, CEntity* e);

	CMonsterSquad* get_squad(u8 team_id, u8 squad_id, u8 group_id);
	CMonsterSquad* get_squad(const CEntity* entity);

	void update(CEntity* entity);

	void remove_links(CObject* O);
	void links_changed() { m_relcase_last = nullptr; }
};


IC CMonsterSquadManager& monster_squad();
extern CMonsterSquadManager* g_monster_squad;

#include "ai_monster_squad_manager_inline.h"
