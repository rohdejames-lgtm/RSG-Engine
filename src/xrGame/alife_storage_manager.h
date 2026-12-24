////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_storage_manager.h
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator storage manager
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "alife_simulator_base.h"

class NET_Packet;

class CALifeStorageManager : public virtual CALifeSimulatorBase
{
	friend class CALifeUpdatePredicate;
protected:
	typedef CALifeSimulatorBase inherited;

protected:
	string_path m_save_name;
	LPCSTR m_section;

private:
	void prepare_objects_for_save();
	void load(void* buffer, const u32& buffer_size, LPCSTR file_name);

public:
	IC CALifeStorageManager(xrServer* server, LPCSTR section);
	virtual ~CALifeStorageManager();
	bool load(LPCSTR save_name = 0);
	void save(LPCSTR save_name = 0, bool update_name = true, bool beside_the_game = false);
	void save(NET_Packet& net_packet);

	// With mt_save the save command only collects what is to be saved; packing and writing go on beside the game, and the
	// older save stays until the new one is complete. Everything that reads, lists, renames or deletes saves calls
	// finish_save() first. All of these are for the game's thread
	static void finish_save(); // waits for it, then does what is left: list of files, log, scripts, when_saved()
	static void poll_save(); // each frame: finish_save() if there is nothing to wait for
	static void when_saved(void (*report)(bool failed)); // called once, now if no save is on its way
	static bool last_save_failed(); // the last save that was asked for left no new file; waits for it
	static bool last_save_partly(); // it did, but a script did not finish its part. For when_saved(), does not wait
	static void save_asked(); // it counts as failed until it is there, also if it is refused
	static void before_crash_save(); // any thread

	static void show_save_text(LPCSTR text, LPCSTR save_name); // on the screen
};

#include "alife_storage_manager_inline.h"
