#include "stdafx.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "Level.h"
#include "GameObject.h"
#include "net_update_split.h"

int g_Dump_Update_Read = 0;

void xrServer::Process_update(NET_Packet& P, ClientID sender)
{
	xrClientData* CL = ID_to_client(sender);
	R_ASSERT2(CL, "Process_update client not found");

#ifndef MASTER_GOLD
	if (g_Dump_Update_Read) Msg("---- UPDATE_Read --- ");
#endif // #ifndef MASTER_GOLD

	R_ASSERT(CL->flags.bLocal);
	// while has information
	while (!P.r_eof())
	{
		// find entity
		xr_object_id ID;
		u8 size;

		P.r_id(ID);
		P.r_u8(size);
		u32 _pos = P.r_tell();
		CSE_Abstract* E = ID_to_entity(ID);

		if (E)
		{
			//Msg				("sv_import: %d '%s'",E->ID,E->name_replace());
			E->net_Ready = TRUE;
			E->UPDATE_Read(P);

			if (g_Dump_Update_Read) Msg("* %s : %d - %d", E->name(), size, P.r_tell() - _pos);

			if ((P.r_tell() - _pos) != size)
			{
				string16 tmp;
				CLSID2TEXT(E->m_tClassID, tmp);
				Debug.fatal(DEBUG_INFO,
				            "Beer from the creator of '%s'; initiator: 0x%08x, r_tell() = %d, pos = %d, objectID = %d, size = %d",
				            tmp,
				            CL->ID.value(),
				            P.r_tell(),
				            _pos,
				            E->ID,
							size
				);
			}
		}
		else
			P.r_advance(size);
	}
#ifndef MASTER_GOLD
	if (g_Dump_Update_Read) Msg("-------------------- ");
#endif // #ifndef MASTER_GOLD
}

int g_mt_net_update = 0; // console variable: threads for Update_from_objects, 0 = packets, as before
int g_mt_net_update_crowd = 1; // console variable: with mt_net_update 0, threads all the same once net_update_split::crowd objects are online

// Every object writes its state and its own server entity reads it, as CObjectList::net_Export and
// Process_update do one after the other. An object only reads itself (a torch also its owner), an
// entity only writes itself, and nothing else runs on the game thread meanwhile. An entity that is not
// an ALife object may be a script class with UPDATE_Read in Lua, and an object may be a client class made in Lua whose
// net_Export asks the scripts: those are done by this thread at the end.
void xrServer::Update_from_objects(u32 threads)
{
	static net_update_split split; // game thread only
	const u32 count = Level().Objects.o_count();

	const auto update = [this](u32 index, NET_Packet& P, bool on_worker)
	{
		CObject* O = Level().Objects.o_get_by_iterator(index);
		if (!O->net_Relevant() || O->getDestroy())
			return true;

		CSE_Abstract* E = ID_to_entity(O->ID());
		if (!E)
			return true;
		if (on_worker)
		{
			if (!E->cast_alife_object())
				return false;
			// A client class made in Lua asks the scripts what to write
			CGameObject* const game_object = O->cast_game_object();
			if (!game_object || game_object->net_Export_scripted())
				return false;
		}
		// net_update_when_changed: nothing new for the record
		if (!O->net_ExportDue())
			return true;

		P.write_start();
		P.r_pos = 0;
		O->net_Export(P);
		E->net_Ready = TRUE;
		E->UPDATE_Read(P);
		if (P.r_tell() != P.w_tell())
		{
			string16 tmp;
			CLSID2TEXT(E->m_tClassID, tmp);
			Debug.fatal(DEBUG_INFO, "mt_net_update: '%s', object %d wrote %d bytes, its server entity read %d",
			            tmp, E->ID, P.w_tell(), P.r_tell());
		}
		return true;
	};

	csMessage.Enter();
	split.start(count);
	threads = net_update_split::threads(count, threads);
	const auto worker = [&update](u32)
	{
		PROF_EVENT("net_update", PROF_CAT(Network));
		NET_Packet P;
		split.work([&](u32 index) { return update(index, P, true); });
	};
	if (threads > 1)
		xr_parallel_for(u32(0), threads, worker);
	else
		worker(0);

	NET_Packet P;
	split.finish([&](u32 index) { return update(index, P, false); });
	csMessage.Leave();
}

// One object at once, whatever net_update_when_changed says: its record is needed as the object is now
void xrServer::Update_from_object(CObject* O, CSE_Abstract* E)
{
	NET_Packet P;
	P.write_start();
	P.r_pos = 0;
	O->net_Export(P);
	E->net_Ready = TRUE;
	E->UPDATE_Read(P);
}

void xrServer::Process_save(NET_Packet& P, ClientID sender)
{
	xrClientData* CL = ID_to_client(sender);
	R_ASSERT2(CL, "Process_save client not found");
	CL->net_Ready = TRUE;

	R_ASSERT(CL->flags.bLocal);
	// while has information
	while (!P.r_eof())
	{
		// find entity
		xr_object_id ID;
		u16 size;

		P.r_id(ID);
		P.r_u16(size);
		s32 _pos_start = P.r_tell();
		CSE_Abstract* E = ID_to_entity(ID);

		if (E)
		{
			E->net_Ready = TRUE;
			E->load(P);
		}
		else
			P.r_advance(size);
		s32 _pos_end = P.r_tell();
		s32 _size = size;
		if (_size != (_pos_end - _pos_start))
		{
			Msg("! load/save mismatch, object: '%s'", E ? E->name_replace() : "unknown");
			s32 _rollback = _pos_start + _size;
			P.r_seek(_rollback);
		}
	}
}
