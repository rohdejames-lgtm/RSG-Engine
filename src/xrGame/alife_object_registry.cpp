////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_object_registry.cpp
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife object registry
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_object_registry.h"
#include "ai_debug.h"
#include <xmmintrin.h>

namespace
{
	// Looks at objects a few places ahead of the walk over all of them, so that they are in the cache when it comes to
	// them. Most have not been touched since the last save, and fetching them takes longer than writing them
	template <typename Look>
	class scout
	{
		const object_id_table<CSE_ALifeDynamicObject>& m_objects;
		Look m_look;
		unsigned m_id = 0;

	public:
		scout(const object_id_table<CSE_ALifeDynamicObject>& objects, Look look, int ahead) : m_objects(objects), m_look(look)
		{
			while (ahead--)
				step();
		}

		void step()
		{
			if (const CSE_ALifeDynamicObject* const object = m_objects.next(m_id))
			{
				m_look(object);
				++m_id;
			}
		}
	};

	// No fault when the object is shorter
	void fetch_object(const CSE_ALifeDynamicObject* object)
	{
		for (int i = 0; i < 10; ++i)
			_mm_prefetch(reinterpret_cast<const char*>(object) + i * 64, _MM_HINT_T0);
	}

	void fetch_texts(const CSE_ALifeDynamicObject* object)
	{
		_mm_prefetch(object->name_replace(), _MM_HINT_T0);
		_mm_prefetch(*object->m_ini_string, _MM_HINT_T0);
		_mm_prefetch(reinterpret_cast<const char*>(object->client_data.data()), _MM_HINT_T0);
	}
}

CALifeObjectRegistry::CALifeObjectRegistry(LPCSTR section)
{
}

CALifeObjectRegistry::~CALifeObjectRegistry()
{
	OBJECT_REGISTRY::iterator const B = m_objects.begin();
	OBJECT_REGISTRY::iterator I = B;
	OBJECT_REGISTRY::iterator const E = m_objects.end();
	for (; I != E; ++I)
		(*I).second->on_unregister();

	for (I = B; I != E; ++I)
		xr_delete((*I).second);
}

void CALifeObjectRegistry::save(IWriter& memory_stream, CSE_ALifeDynamicObject* object, u32& object_count)
{
	++object_count;

	NET_Packet tNetPacket;
	// Spawn
	object->Spawn_Write(tNetPacket,TRUE);
	memory_stream.w_u16(u16(tNetPacket.B.count));
	memory_stream.w(tNetPacket.B.data, tNetPacket.B.count);

	// Update
	tNetPacket.w_begin(M_UPDATE);
	object->UPDATE_Write(tNetPacket);

	memory_stream.w_u16(u16(tNetPacket.B.count));
	memory_stream.w(tNetPacket.B.data, tNetPacket.B.count);

	ALife::OBJECT_VECTOR::const_iterator I = object->children.begin();
	ALife::OBJECT_VECTOR::const_iterator E = object->children.end();
	for (; I != E; ++I)
	{
		CSE_ALifeDynamicObject* child = this->object(*I, true);
		if (!child)
			continue;

		if (!child->can_save())
			continue;

		save(memory_stream, child, object_count);
	}
}

void CALifeObjectRegistry::save(IWriter& memory_stream)
{
	Msg("* Saving objects...");
	memory_stream.open_chunk(OBJECT_CHUNK_DATA);

	u32 position = memory_stream.tell();
	memory_stream.w_u32(u32(-1));

	u32 object_count = 0;
	scout objects(m_by_id, fetch_object, 8), texts(m_by_id, fetch_texts, 4);
	for (unsigned id = 0; CSE_ALifeDynamicObject* const object = m_by_id.next(id); ++id)
	{
		objects.step();
		texts.step();

		if (!object->can_save())
			continue;

		if (object->redundant())
			continue;

		if (object->ID_Parent != 0xffff)
			continue;

		save(memory_stream, object, object_count);
	}

	u32 last_position = memory_stream.tell();
	memory_stream.seek(position);
	memory_stream.w_u32(object_count);
	memory_stream.seek(last_position);

	memory_stream.close_chunk();

	Msg("* %d objects are successfully saved", object_count);
}

CSE_ALifeDynamicObject* CALifeObjectRegistry::get_object(IReader& file_stream)
{
	NET_Packet tNetPacket;
	u16 u_id;
	// Spawn
	tNetPacket.B.count = file_stream.r_u16();
	file_stream.r(tNetPacket.B.data, tNetPacket.B.count);
	tNetPacket.r_begin(u_id);
	R_ASSERT2(M_SPAWN==u_id, "Invalid packet ID (!= M_SPAWN)");

	string64 s_name;
	tNetPacket.r_stringZ(s_name);
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg					("Loading object %s [%d]b", s_name, tNetPacket.B.count);
	}
#endif
	// create entity
	CSE_Abstract* tpSE_Abstract = F_entity_Create(s_name);
	if (!tpSE_Abstract)
	{
		Msg("! Can't create entity '%s'", s_name);
		tNetPacket.B.count = file_stream.r_u16();
		file_stream.advance(tNetPacket.B.count);
		return nullptr;
	}
	CSE_ALifeDynamicObject* tpALifeDynamicObject = smart_cast<CSE_ALifeDynamicObject*>(tpSE_Abstract);
	R_ASSERT2(tpALifeDynamicObject, "Non-ALife object in the saved game!");
	tpALifeDynamicObject->Spawn_Read(tNetPacket);

	// Update
	tNetPacket.B.count = file_stream.r_u16();
	file_stream.r(tNetPacket.B.data, tNetPacket.B.count);
	tNetPacket.r_begin(u_id);
	R_ASSERT2(M_UPDATE==u_id, "Invalid packet ID (!= M_UPDATE)");
	tpALifeDynamicObject->UPDATE_Read(tNetPacket);

	return (tpALifeDynamicObject);
}

void CALifeObjectRegistry::load(IReader& file_stream)
{
	Msg("* Loading objects...");
	R_ASSERT2(file_stream.find_chunk(OBJECT_CHUNK_DATA), "Can't find chunk OBJECT_CHUNK_DATA!");

	m_objects.clear();
	m_by_id.clear();

	u32 count = file_stream.r_u32();
	for (u32 I = 0; I < count; ++I)
	{
		CSE_ALifeDynamicObject* tpSE_Abstract = get_object(file_stream);
		if (!tpSE_Abstract)
			continue;

		add(tpSE_Abstract);
	}

	Msg("* %d objects are successfully loaded", m_objects.size());
}
