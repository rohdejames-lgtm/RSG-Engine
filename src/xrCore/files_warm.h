#pragma once
// files_warm_list. A file that the game opens for the first time in the middle of play can hold the frame for a long
// time when the disk is slow or cold: a sound, a model, a shader. The names of such files are noted, and in the
// next session a thread of low priority opens them one by one before the game asks. Only loose files, only names that
// the main or the game thread opened while no level was loading, and only kinds that nobody writes while the game runs
// (files_warm_rules::wanted). The list is a text file in the folder of the saves.

namespace files_warm
{
	extern XRCORE_API int on; // files_warm_list; 0: nothing is noted, read ahead or written

	// CLocatorAPI: a loose file is opened. Any thread
	void note(LPCSTR full_name);

	// Reads the list and starts the thread. sound: makes a sound file ready if the name is one, and says so; it runs on
	// that thread. stop() ends the thread, waits for it and writes the list for the next session
	XRCORE_API void start(bool (*sound)(LPCSTR full_name));
	XRCORE_API void stop();
}
