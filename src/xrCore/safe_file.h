#pragma once

// Puts a new version of a file in the place of the old one only when it is complete. The old file was emptied first and
// then written: a full disk, a crash or the end of the process in between left neither the old nor the new one.
// The access to the files is a parameter (the engine's is in LocatorAPI.cpp), so that the test can let every step fail.
namespace safe_file
{
	struct part
	{
		const void* data;
		unsigned size;
	};

	enum result
	{
		replaced,       // written beside the old file, then moved over it
		overwritten,    // written into the old file, as it was always done: no file beside it or no move was possible
		kept_old,       // not written, the old file is as it was
		complete_beside,// not written, the old file is as it was and the complete new file lies beside it
		complete_beside_damaged, // the same, but the old file is damaged
		failed          // not written and the old file is damaged
	};

	inline bool is_written(result r) { return r == replaced || r == overwritten; }

	// A virus scanner or a program that copies files away holds a new file for a moment
	template <typename Files>
	bool move(Files& files, const char* from, const char* to)
	{
		for (int tries = 1; !files.move_over(from, to); ++tries)
		{
			if (tries == 3)
				return false;
			files.pause();
		}
		return true;
	}

	// false: could not be opened; written says whether all of it arrived
	template <typename Files>
	bool write_parts(Files& files, const char* name, const part* parts, unsigned count, bool& written)
	{
		written = false;
		typename Files::handle file = files.open(name);
		if (!file)
			return false;
		written = true;
		for (unsigned i = 0; i < count && written; ++i)
			written = !parts[i].size || files.write(file, parts[i].data, parts[i].size);
		// Onto the disk itself. Windows writes the move of the file down before the content: after a power cut the new
		// name could stand over a file of zeros, with the old one gone
		if (written && !files.flush(file))
			written = false;
		if (!files.close(file)) // the last of it is written here
			written = false;
		return true;
	}

	// beside: the name for the file beside it, empty if there is none
	template <typename Files>
	result write(Files& files, const char* name, const char* beside, const part* parts, unsigned count)
	{
		long long size = 0;
		for (unsigned i = 0; i < count; ++i)
			size += parts[i].size;

		bool written, complete = false;
		if (beside[0] && write_parts(files, beside, parts, count, written))
		{
			if (!written) // a full disk: the old file would only be lost as well
			{
				files.remove(beside);
				return kept_old;
			}
			complete = files.size(beside) == size;
			if (complete && move(files, beside, name))
				return replaced;
		}

		if (!write_parts(files, name, parts, count, written))
		{
			if (complete)
				return complete_beside;
			if (beside[0])
				files.remove(beside);
			return kept_old;
		}
		if (written && files.size(name) == size)
		{
			if (beside[0])
				files.remove(beside);
			return overwritten;
		}
		if (complete && files.move_over(beside, name)) // it could be opened just now, so it is not held any more
			return replaced;
		return complete ? complete_beside_damaged : failed;
	}
}
