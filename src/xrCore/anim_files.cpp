#include "stdafx.h"
#pragma hdrstop
#include "anim_files.h"
#include <atomic>
#include <memory>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace anim_files
{
int in_memory = 1;

namespace
{
	using bytes = std::shared_ptr<const std::vector<char>>;

	const size_t max_read_ahead = 64 * 1024 * 1024; // GAMMA has 12 MB of them

	std::shared_mutex guard; // files
	std::unordered_map<std::string, bytes> files;
	std::atomic<bool> stopping{false};
	std::thread* reading = nullptr; // on the heap: an exit without stop() must not find a running thread in a destructor

	// Holds the bytes as long as it is read, whatever happens to the map
	class reader final : public IReader
	{
		const bytes m_bytes;

	public:
		explicit reader(const bytes& b) : IReader(const_cast<char*>(b->data()), s64(b->size())), m_bytes(b) {}
	};

	bytes find(const std::string& key)
	{
		std::shared_lock<std::shared_mutex> lock(guard);
		const auto it = files.find(key);
		return it == files.end() ? bytes() : it->second;
	}

	// Null when there is no such file. Two threads may read the same one, the first stays
	bytes read(const std::string& key)
	{
		IReader* F = FS.r_open(key.c_str());
		if (!F)
			return bytes();
		const char* data = static_cast<const char*>(F->pointer());
		const bytes b = std::make_shared<const std::vector<char>>(data, data + F->length());
		FS.r_close(F);

		std::unique_lock<std::shared_mutex> lock(guard);
		return files.emplace(key, b).first->second;
	}

	std::string key_of(LPCSTR full_path)
	{
		string_path low;
		xr_strcpy(low, full_path);
		xr_strlwr(low);
		return low;
	}

	void read_all()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		const u64 start = CPU::QPC();
		FS_FileSet found;
		FS.file_list(found, "$game_anims$", FS_ListFiles, "*.anm,*.ppe");
		string_path folder;
		FS.update_path(folder, "$game_anims$", "");

		size_t size = 0;
		u32 count = 0;
		for (const FS_File& f : found)
		{
			if (stopping.load(std::memory_order_relaxed) || !in_memory || size > max_read_ahead)
				break;
			string_path path;
			xr_strcpy(path, folder);
			xr_strcat(path, f.name.c_str());
			const std::string key = key_of(path);
			bytes b = find(key);
			if (!b)
				b = read(key);
			if (!b)
				continue;
			size += b->size();
			++count;
		}
		Msg("* camera movements and screen effects: %u of %u files in memory, %u KB, %.1f s beside the game", count,
		    u32(found.size()), u32(size / 1024), double(CPU::QPC() - start) / double(CPU::qpc_freq));
	}
}

IReader* open(LPCSTR full_path)
{
	if (!in_memory)
	{
		// Whoever switches back on after editing files gets the edited ones
		{
			std::unique_lock<std::shared_mutex> lock(guard);
			files.clear();
		}
		return FS.r_open(full_path);
	}
	const std::string key = key_of(full_path);
	bytes b = find(key);
	if (!b)
		b = read(key);
	return b ? xr_new<reader>(b) : nullptr;
}

void start_reading()
{
	if (reading || !in_memory)
		return;
	stopping.store(false, std::memory_order_relaxed);
	reading = new std::thread(read_all);
}

void stop()
{
	if (!reading)
		return;
	stopping.store(true, std::memory_order_relaxed);
	reading->join();
	delete reading;
	reading = nullptr;
}
}
