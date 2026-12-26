#pragma once
// Camera movements (.anm) and screen effects (.ppe) kept in memory (anims_in_memory).
// A script that starts a screen effect, and every weapon that moves the camera, used to open such a small file from the
// disk in the middle of the frame, each time anew. Windows normally does that in a fraction of a millisecond, but not
// always: one of these opens took 445 ms in a fight.

class IReader;

namespace anim_files
{
	extern XRCORE_API int in_memory; // anims_in_memory; 0: read from the disk every time, as before

	// Like FS.r_open for the full path of such a file, and closed like it. Any thread
	XRCORE_API IReader* open(LPCSTR full_path);

	// Reads all of them on a thread of its own; stop() ends that thread and waits for it
	XRCORE_API void start_reading();
	XRCORE_API void stop();
}
