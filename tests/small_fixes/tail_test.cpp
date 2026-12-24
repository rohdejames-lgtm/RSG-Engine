// fill_block and the cursor of a sound with a tail attached after its first file has ended. The old code called itself
// with the same values for ever.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
typedef unsigned u32; typedef unsigned char u8; typedef u8* LPBYTE; typedef u8 BYTE;
#define VERIFY(x)
#define R_ASSERT(x) do { if (!(x)) { std::printf("assert %s\n", #x); std::exit(1); } } while (0)
#define FATAL(x) std::exit(1)
template <typename T> T _min(T a, T b) { return a < b ? a : b; }
struct { void mem_fill(void* p, int v, u32 n) { std::memset(p, v, n); } } Memory;
struct shared_str : std::string { using std::string::string; };
struct CSoundRender_Source { char letter; u32 dwBytesTotal; };
struct { void i_destroy_source(CSoundRender_Source* s) { delete s; } CSoundRender_Source* i_create_source(const char* n) { return new CSoundRender_Source{ n[0], u32(std::atoi(n + 1)) }; } } render, *SoundRender = &render;
struct owner { void* handle; shared_str fn_attached[2]; u32 dwBytesTotal; };
struct owner_ptr { owner* p; owner* _get() const { return p; } owner* operator->() const { return p; } };
struct CSoundRender_TargetA { void source_changed() {} };
int calls = 0;
struct CSoundRender_Emitter
{
	enum { stPlaying, stPlayingLooped } m_current_state = stPlaying;
	owner_ptr owner_data; void* target = nullptr; u32 m_stream_cursor = 0, m_cur_handle_cursor = 0, m_sources_done = 0;
	void fill_data(u8* d, u32 offset, u32 size)
	{
		auto* s = (CSoundRender_Source*)owner_data->handle; R_ASSERT(offset + size <= s->dwBytesTotal);
		std::memset(d, s->letter, size);
	}
	u32 get_bytes_total() const { if (++calls > 1000) { std::printf("the same call for ever\n"); std::exit(3); } return owner_data->dwBytesTotal; }
	void set_cursor(u32 p); u32 get_cursor(bool absolute) const; void move_cursor(int offset); void fill_block(void* ptr, u32 size);
};
#include "tail_part.h"

int main(int argc, char** argv)
{
	const bool late = argc > 1;
	owner o{ new CSoundRender_Source{ 'a', 400 }, {}, 400 }; CSoundRender_Emitter e; e.owner_data.p = &o;
	auto attach = [&] { o.fn_attached[0] = "b700"; o.dwBytesTotal += 700; };
	if (!late) attach();
	std::string all;
	for (int block = 0; block < 6; ++block)
	{
		if (late && block == 2) attach(); // 400 bytes were filled, the cursor is at the end
		calls = 0; std::vector<char> data(200); e.fill_block(data.data(), 200); for (char c : data) all += c ? c : '.';
	}
	const std::string want = std::string(400, 'a') + std::string(700, 'b') + std::string(100, '.');
	if (all != want) { std::printf("wrong sound\n"); return 1; }
	delete (CSoundRender_Source*)o.handle;
	std::printf("%s tail: right\n", late ? "late" : "early");
}
