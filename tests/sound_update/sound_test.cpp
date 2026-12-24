#include "stdafx.h"
#include <vorbis/vorbisenc.h>
#include "soundrender_corea.h"
#include "soundrender_emitter.h"
#include "soundrender_front.h"
#include "soundrender_target.h"
#include "soundrender_targeta.h"
#include "soundrender_source.h"

struct CObject { int id; };
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

// ---- what the engine defines elsewhere
xr_token* snd_devices_token = nullptr;
xr_string snd_device_name;
namespace soundSmoothingParams
{
	float pitchVariationPower = 0, distanceBasedDelayPower = 1, distanceBasedDelayMinDistance = 30, power = 1, alpha = .1f;
	int steps = 1;
	float getAlpha() { return alpha; }
	float getTimeDeltaSmoothing() { return .3f; }
	float getSmoothedValue(float t, float c, float a) { return c + (t - c) * a; }
}
CSoundRender_Environment::CSoundRender_Environment() {}
CSoundRender_Environment::~CSoundRender_Environment() {}
void CSoundRender_Environment::set_identity() {}
void CSoundRender_Environment::lerp(CSoundRender_Environment&, CSoundRender_Environment&, float) {}
void SoundEnvironment_LIB::Load(LPCSTR) {}
void SoundEnvironment_LIB::Unload() {}
int SoundEnvironment_LIB::GetID(LPCSTR) { return 0; }
CSoundRender_Environment* SoundEnvironment_LIB::Get(int) { return nullptr; }
void CSoundRender_Core::i_create_all_sources() {}
void CSoundRender_CoreA::_initialize(int)
{
	m_is_supported = false;
	CSoundRender_Core::_initialize(1);
	for (int i = 0; i < psSoundTargets; ++i)
	{
		CSoundRender_Target* T = new CSoundRender_TargetA();
		CHECK(T->_initialize());
		s_targets.push_back(T);
	}
}
void CSoundRender_CoreA::_clear()
{
	for (auto* E : s_front) if (E->owner_data) E->stop(FALSE);
	stop_emitters();
	CSoundRender_Core::_clear();
	for (auto*& T : s_targets) { T->_destroy(); xr_delete(T); }
}

// ---- OpenAL: every source keeps a history of what it was told and given
struct Source
{
	std::deque<std::pair<ALuint, float>> queue; // buffer, seconds
	size_t processed = 0; bool playing = false; double left = 0; u64 at = 0;
	std::vector<std::string> history;
};
static std::mutex al_lock;
static std::map<ALuint, Source> sources;
static std::map<ALuint, std::pair<u64, float>> buffers; // hash, seconds
static ALuint next_id = 1;
static bool keep_history = true;
static int frame = 0;
static std::set<std::pair<std::thread::id, int>> al_threads;
static void note(Source& s, const char* f, ...)
{
	if (!keep_history) return;
	char b[200]; va_list v; va_start(v, f); int n = sprintf(b, "%d ", frame); vsnprintf(b + n, sizeof(b) - n, f, v); va_end(v);
	s.history.push_back(b);
}
static void advance(Source& s)
{
	double t = double(g_clock_us - s.at) / 1e6; s.at = g_clock_us;
	while (s.playing && t > 0)
	{
		if (s.processed == s.queue.size()) { s.playing = false; break; }
		if (s.left > t) { s.left -= t; break; }
		t -= s.left; ++s.processed;
		s.left = s.processed < s.queue.size() ? s.queue[s.processed].second : 0;
	}
}
#define AL_GUARD std::lock_guard<std::mutex> l(al_lock)
extern "C" {
void alGenBuffers(ALsizei n, ALuint* b) { AL_GUARD; while (n--) *b++ = next_id++; }
void alDeleteBuffers(ALsizei, const ALuint*) {}
void alGenSources(ALsizei n, ALuint* b) { AL_GUARD; while (n--) { sources[next_id]; *b++ = next_id++; } }
void alDeleteSources(ALsizei, const ALuint* s) {}
ALboolean alIsSource(ALuint) { return 1; }
ALenum alGetError() { return 0; }
const ALchar* alGetString(ALenum) { return ""; }
void alSourcef(ALuint s, ALenum p, ALfloat v) { AL_GUARD; note(sources[s], "f %x %.5g", p, v); }
void alSource3f(ALuint s, ALenum p, ALfloat a, ALfloat b, ALfloat c) { AL_GUARD; note(sources[s], "3f %x %.5g %.5g %.5g", p, a, b, c); }
void alSource3i(ALuint s, ALenum p, ALint a, ALint b, ALint c) { AL_GUARD; note(sources[s], "3i %x %d", p, a); }
void alSourcei(ALuint id, ALenum p, ALint v)
{
	AL_GUARD; Source& s = sources[id]; note(s, "i %x %d", p, v);
	if (p == AL_BUFFER) { s.queue.clear(); s.processed = 0; }
}
void alBufferData(ALuint b, ALenum f, const ALvoid* d, ALsizei n, ALsizei rate)
{
	u64 h = 1469598103934665603ull;
	for (int i = 0; i < n; ++i) h = (h ^ ((const u8*)d)[i]) * 1099511628211ull;
	AL_GUARD; buffers[b] = {h ^ f, float(n) / (f == AL_FORMAT_MONO16 ? 2 : 4) / rate};
}
void alSourceQueueBuffers(ALuint id, ALsizei n, const ALuint* b)
{
	AL_GUARD; Source& s = sources[id]; advance(s);
	for (; n--; ++b)
	{
		if (s.queue.size() == s.processed) s.left = buffers[*b].second;
		s.queue.push_back({*b, buffers[*b].second}); note(s, "queue %llx %.4f", (unsigned long long)buffers[*b].first, buffers[*b].second);
	}
}
void alSourceUnqueueBuffers(ALuint id, ALsizei, ALuint* b)
{
	AL_GUARD; Source& s = sources[id]; CHECK(s.processed); *b = s.queue.front().first; s.queue.pop_front(); --s.processed;
}
void alSourcePlay(ALuint id) { AL_GUARD; Source& s = sources[id]; note(s, "play"); advance(s); s.playing = true; s.processed = 0; if (!s.queue.empty()) s.left = s.queue[0].second; }
void alSourceStop(ALuint id) { AL_GUARD; Source& s = sources[id]; note(s, "stop"); s.playing = false; s.processed = s.queue.size(); }
void alGetSourcei(ALuint id, ALenum p, ALint* v)
{
	AL_GUARD; Source& s = sources[id]; advance(s);
	*v = p == AL_BUFFERS_PROCESSED ? ALint(s.processed) : s.playing ? AL_PLAYING : AL_STOPPED;
}
}

// ---- sound files, made with the encoder of the same library
static std::string encode(int channels, float seconds, unsigned seed)
{
	vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; ogg_stream_state os; ogg_page og; ogg_packet op;
	std::string file;
	auto page = [&] { file.append((char*)og.header, og.header_len); file.append((char*)og.body, og.body_len); };
	vorbis_info_init(&vi); CHECK(!vorbis_encode_init_vbr(&vi, channels, 44100, .2f));
	vorbis_comment_init(&vc);
	char tag[25] = {}; u32 ver = 3, type = 5 + seed; float mn = 1, mx = 60 + seed * 7 % 50, vol = 1, ai = 40;
	memcpy(tag, &ver, 4); memcpy(tag + 4, &mn, 4); memcpy(tag + 8, &mx, 4); memcpy(tag + 12, &vol, 4); memcpy(tag + 16, &type, 4); memcpy(tag + 20, &ai, 4);
	vc.user_comments = (char**)malloc(2 * sizeof(char*)); vc.comment_lengths = (int*)malloc(2 * sizeof(int));
	vc.user_comments[0] = (char*)malloc(25); memcpy(vc.user_comments[0], tag, 25); vc.user_comments[1] = nullptr; vc.comment_lengths[0] = 24; vc.comments = 1;
	vorbis_analysis_init(&vd, &vi); vorbis_block_init(&vd, &vb); ogg_stream_init(&os, seed);
	ogg_packet a, b, c; vorbis_analysis_headerout(&vd, &vc, &a, &b, &c);
	ogg_stream_packetin(&os, &a); ogg_stream_packetin(&os, &b); ogg_stream_packetin(&os, &c);
	while (ogg_stream_flush(&os, &og)) page();
	int total = int(seconds * 44100), done = 0; float noise = 0;
	bool end = false;
	while (!end)
	{
		int n = std::min(1024, total - done);
		if (n > 0)
		{
			float** buf = vorbis_analysis_buffer(&vd, n);
			for (int i = 0; i < n; ++i)
			{
				noise = noise * .9f + (rand_r(&seed) % 2001 - 1000) / 30000.f;
				for (int k = 0; k < channels; ++k) buf[k][i] = .4f * sinf((done + i) * (.02f + .01f * (seed % 5) + .004f * k)) + noise;
			}
		}
		vorbis_analysis_wrote(&vd, std::max(n, 0)); done += n;
		while (vorbis_analysis_blockout(&vd, &vb) == 1)
		{
			vorbis_analysis(&vb, nullptr); vorbis_bitrate_addblock(&vb);
			while (vorbis_bitrate_flushpacket(&vd, &op))
			{
				ogg_stream_packetin(&os, &op);
				while (ogg_stream_pageout(&os, &og)) { page(); if (ogg_page_eos(&og)) end = true; }
			}
		}
		if (n <= 0) { while (ogg_stream_flush(&os, &og)) page(); end = true; }
	}
	ogg_stream_clear(&os); vorbis_block_clear(&vb); vorbis_dsp_clear(&vd); vorbis_comment_clear(&vc); vorbis_info_clear(&vi);
	return file;
}

// ---- the game
static std::vector<std::string> heard; // what the game was told
static CSoundRender_CoreA* core;
static bool async_events;
static void on_event(ref_sound_data_ptr S, float range)
{
	if (!S || !S->feedback) return;
	char b[200];
	// Without the switch the handler runs in the frame before the one that hands the event to the NPCs
	sprintf(b, "%d event %s %.4f %.4f", frame + (async_events ? 0 : 1), S->handle->file_name(), range, S->feedback->get_params()->position.x);
	heard.push_back(b);
}
static const int Files_n = 14;
static std::string file_name(int i) { return "s" + std::to_string(i); }

struct Run { std::vector<std::vector<std::string>> played; std::vector<std::string> told; int by_game, by_others; double worst_us = 0, sum_us = 0; std::vector<double> us; };

enum Mode { sync_mode, async_exact, async_free };
static Run play(Mode mode, unsigned seed, int frames, int sounds, int decode_budget, int targets)
{
	{ std::lock_guard<std::mutex> l(al_lock); sources.clear(); buffers.clear(); next_id = 1; }
	heard.clear(); frame = 0; g_clock_us = 1000000;
	keep_history = mode != async_free; pool.slow = mode == async_free;
	psSoundTargets = targets; psSoundCacheSizeMB = 1; psSoundDecodeBudget = decode_budget;
	psSoundMTUpdate = mode != sync_mode; async_events = mode != sync_mode;
	FS.opened_by_game = FS.opened_by_others = 0;
	SoundRender = core = new CSoundRender_CoreA(); Sound = core;
	core->_initialize(1);
	core->set_handler(on_event);

	Run run;
	CObject objects[8];
	unsigned r = seed;
	auto rnd = [&](int n) { return int(rand_r(&r) % n); };
	{
		std::vector<ref_sound> s(sounds);
		std::vector<CObject*> owner(sounds, nullptr);
		// As the engine was before: a sound with a tail can be neither looped nor played again,
		// and a tail that comes when the last block is already read makes fill_block call itself without end
		std::vector<char> looped(sounds, 0), tailed(sounds, 0);
		for (int i = 0; i < sounds; ++i) s[i].create(file_name(rnd(Files_n - 2)).c_str(), rnd(4) ? st_Effect : st_Music, sg_SourceType);
		const int opened_at_start = FS.opened_by_game;
		Fvector cam; cam.set(0, 0, 0);
		for (frame = 1; frame <= frames; ++frame)
		{
			g_clock_us += 5000 + rnd(12000);
			Sound->update_results(false);
			Sound->update_results(true);
			for (int i = 0; i < sounds; ++i)
			{
				char b[100];
				if (mode != async_free)
				{
					sprintf(b, "%d snd %d fb %d time %u 2d %d", frame, i, !!s[i]._feedback(), s[i]._feedback() ? s[i]._feedback()->play_time() : 0, s[i]._feedback() ? s[i]._feedback()->is_2D() : 0);
					heard.push_back(b);
				}
				Fvector p; p.set(rnd(80) - 40.f, 1, rnd(80) - 40.f);
				int what = rnd(60);
				const bool loop = !rnd(6);
				if (tailed[i] && (what <= 2 || what == 5)) what = 3;
				if (tailed[i] && !s[i]._feedback())
				{
					s[i].destroy(); s[i].create(file_name(rnd(Files_n - 2)).c_str(), st_Effect, sg_SourceType);
					tailed[i] = 0;
				}
				switch (what)
				{
				case 0: case 1: owner[i] = &objects[rnd(8)]; if (!s[i]._feedback()) looped[i] = loop; s[i].play_at_pos(owner[i], p, loop ? sm_Looped : 0, rnd(4) ? 0 : .05f * rnd(8)); break;
				case 2: if (!s[i]._feedback()) looped[i] = 0; s[i].play(&objects[rnd(8)], rnd(2) ? sm_2D : 0); break;
				case 3: s[i].stop(); CHECK(!s[i]._feedback()); break;
				case 4: s[i].stop_deffered(); break;
				case 5: { float v = .7f, f = 1.1f; Fvector2 rg = {2, 50}; s[i].play_no_feedback(&objects[0], 0, 0, &p, &v, &f, &rg); break; }
				case 6: s[i].set_volume(.2f + .1f * rnd(8)); break;
				case 7: s[i].set_frequency(.8f + .1f * rnd(5)); break;
				case 8: s[i].set_range(1, 30.f + rnd(40)); if (s[i]._feedback()) CHECK(s[i].get_params()->min_distance == 1); break;
				case 9: if (!s[i]._feedback() && !tailed[i]) { looped[i] = 0; s[i].play_at_pos(nullptr, p); s[i].attach_tail(file_name(Files_n - 1 - rnd(2)).c_str()); tailed[i] = 1; } break;
				case 10: if (!rnd(4)) { s[i].destroy(); tailed[i] = 0; s[i].create(file_name(rnd(Files_n - 2)).c_str(), st_Effect, sg_SourceType); } break;
				case 11: if (s[i]._feedback() && !rnd(2)) s[i]._feedback()->switch_to_3D(); break;
				default:
					if (s[i]._feedback() && rnd(3) == 0)
					{
						s[i].set_position(p);
						if (s[i]._handle()->channels_num() == 1) CHECK(s[i].get_params()->position.x == p.x);
					}
				}
			}
			if (!rnd(50)) Sound->object_relcase(&objects[rnd(8)]);
			if (!rnd(150)) Sound->stop_emitters();
			if (!rnd(90)) { Sound->pause_emitters(true); g_clock_us += 30000; Sound->pause_emitters(false); }
			if (!rnd(200)) Sound->_restart();
			if (mode == async_free && !rnd(40)) { psSoundMTUpdate ^= 1; }
			cam.x += .1f;
			Fvector d; d.set(0, 0, 1); Fvector n; n.set(0, 1, 0);
			const auto t0 = std::chrono::steady_clock::now();
			Sound->update(cam, d, n);
			run.us.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
			if (mode == async_exact) core->finish();
			if (mode == async_free && !rnd(3)) std::this_thread::sleep_for(std::chrono::microseconds(rnd(900)));
			if (mode == async_free) { core->get_occlusion_to(cam, cam); core->listener_position(); }
		}
		run.by_game = FS.opened_by_game - opened_at_start; run.by_others = FS.opened_by_others;
		Sound->update_results(true); // frame is one past the last here
		run.told = heard;
		core->finish();
		// Everything ends once nothing is started any more
		for (auto& one : s) one.stop_deffered();
		for (int i = 0; i < 4000 && core->playing(); ++i)
		{
			g_clock_us += 20000; Sound->update_results(true); Sound->update(cam, cam, cam); core->finish(); Sound->update_results(true);
			if (i == 100) Sound->stop_emitters();
		}
		CHECK(!core->playing());
		for (auto& one : s) CHECK(!one._feedback());
	}
	for (auto& kv : sources) run.played.push_back(kv.second.history);
	core->_clear();
	delete core; core = nullptr; SoundRender = nullptr; Sound = nullptr;
	for (int i = 0; i < 1000 && FS.open; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
	CHECK(FS.open == 0);
	return run;
}

static void same(const std::vector<std::string>& a, const std::vector<std::string>& b, const char* what)
{
	for (size_t i = 0; i < std::max(a.size(), b.size()); ++i)
		if (i >= a.size() || i >= b.size() || a[i] != b[i])
		{
			fprintf(stderr, "%s differs at %zu: off \"%s\", on \"%s\"\n", what, i, i < a.size() ? a[i].c_str() : "-", i < b.size() ? b[i].c_str() : "-");
			for (size_t k = i > 6 ? i - 6 : 0; k < i; ++k) fprintf(stderr, "   before: %s\n", a[k].c_str());
			exit(1);
		}
}

int main(int argc, char** argv)
{
	t_game = true;
	for (int i = 0; i < Files_n; ++i)
		FS.files[file_name(i) + ".ogg"] = encode(i % 5 == 4 && i < Files_n - 2 ? 2 : 1, i % 3 ? .3f + .25f * i : 3.f + i * .4f, i + 1);

	const bool quick = argc > 1 && !strcmp(argv[1], "quick"); // ThreadSanitizer is slow
	if (argc > 1 && !quick)
	{
		for (int round = 0; round < 2; ++round)
			for (Mode m : {sync_mode, async_exact})
			{
				Run r = play(m, 5, 3000, 60, 0, 256);
				std::sort(r.us.begin(), r.us.end());
				double sum = 0; for (double u : r.us) sum += u;
				printf("switch %d: game thread per update: mean %.1f us, median %.1f, 95%% %.1f, 99%% %.1f, longest %.1f; files opened by the game thread %d, by others %d\n",
					m != sync_mode, sum / r.us.size(), r.us[r.us.size() / 2], r.us[r.us.size() * 95 / 100], r.us[r.us.size() * 99 / 100], r.us.back(), r.by_game, r.by_others);
			}
		return 0;
	}

	size_t calls = 0, told = 0; int by_game = 0, by_others = 0, game_before = 0;
	for (unsigned seed = 1; seed <= (quick ? 2 : 6); ++seed)
	{
		const int budget = seed % 3 == 0 ? 2 : 0, targets = seed % 2 ? 40 : 8;
		Run off = play(sync_mode, seed, 700, 24, budget, targets), on = play(async_exact, seed, 700, 24, budget, targets);
		CHECK(off.played.size() == on.played.size());
		same(off.told, on.told, "what the game was told");
		for (size_t i = 0; i < off.played.size(); ++i) { same(off.played[i], on.played[i], "an OpenAL source"); calls += on.played[i].size(); }
		told += on.told.size(); by_game += on.by_game; by_others += on.by_others; game_before += off.by_game;
	}
	CHECK(by_others > 0);
	printf("same with the switch off and on: %zu OpenAL calls with the decoded sound, %zu answers and events; files opened by the game thread %d before, %d now, %d by others\n", calls, told, game_before, by_game, by_others);
	int events = 0;
	for (unsigned seed = 10; seed < (quick ? 14 : 18); ++seed) events += int(play(async_free, seed, 700, 24, seed % 2 * 2, 24).told.size());
	CHECK(events > 0);
	printf("threads at random speed, switch thrown at random: all sounds ended, all files closed, %d events\n", events);
}
