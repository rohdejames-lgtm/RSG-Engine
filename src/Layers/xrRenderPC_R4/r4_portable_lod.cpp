#include "stdafx.h"
#include "blender_deffer_flat.h"
#include "r4_junction_material.h"
#include <atomic>
#include <cmath>
#include <new>
#include <string_view>

#pragma warning(push)
#pragma warning(disable:4995)
#include <bcrypt.h>
#include <xmmintrin.h>
#include <wrl/client.h>
#include "../xrRenderDX10/dx10BufferUtils.h"
#include "../../xrEngine/rsg_portable_lod.h"
#include "../../xrEngine/rsg_terrain_residency.h"
#pragma warning(pop)
#pragma comment(lib, "bcrypt.lib")

namespace rsg_r4::junction_material
{
D3DVERTEXELEMENT9 junction_vertex_declaration[] = {
	{0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
	{0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0},
	{0, 16, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TANGENT, 0},
	{0, 20, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_BINORMAL, 0},
	{0, 24, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
	{0, 28, D3DDECLTYPE_SHORT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
	D3DDECL_END()
};

namespace portable = rsg_r4::portable;

LPCSTR create_junction_material(CBlender_deffer_flat& blender, ref_shader& material, u32 slot, string_path& dds)
{
	for (LPCSTR texture : junction_textures[slot])
	{
		if (!FS.exist(dds, "$game_textures$", texture, ".dds"))
			continue;
		material.create(&blender, "rsg_junction_surface", texture);
		if (material._get() && material->E[SE_R2_NORMAL_LQ]._get())
			return texture;
		material.destroy();
	}
	return nullptr;
}

LPCSTR portable_status_name(portable::Status status)
{
	switch (status)
	{
	case portable::Status::ok: return "ok";
	case portable::Status::not_open: return "not_open";
	case portable::Status::io_error: return "io_error";
	case portable::Status::invalid_format: return "invalid_format";
	case portable::Status::cell_limit: return "cell_limit";
	case portable::Status::missing_cell: return "missing_cell";
	}
	return "unknown";
}

bool fixture_shader_contains(LPCSTR shader_file, LPCSTR expected)
{
	const auto close = [](IReader* source) { FS.r_close(source); };
	std::unique_ptr<IReader, decltype(close)> source(FS.r_open(shader_file), close);
	if (!source)
		return false;
	// Compare the approved source expression independently of layout whitespace.
	const std::string_view text(static_cast<const char*>(source->pointer()), source->elapsed());
	std::string tokens;
	for (char ch : text)
		if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
			tokens.push_back(ch);
	return tokens.find(expected) != std::string::npos;
}

bool has_wrapped_base_sampler(const SPass& pass)
{
	if (!pass.ps._get() || !pass.ps->bus_base || !pass.state._get())
		return false;
	const auto slot = pass.ps->bus_base_s;
	if (slot >= D3D_COMMONSHADER_SAMPLER_SLOT_COUNT)
		return false;
	D3D_SAMPLER_DESC samplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
	bool used[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
	pass.state->state_code.UpdateDesc(samplers, used, CTexture::rstPixel);
	return used[slot] && samplers[slot].AddressU == D3D_TEXTURE_ADDRESS_WRAP &&
		samplers[slot].AddressV == D3D_TEXTURE_ADDRESS_WRAP;
}

LPCSTR prepare_junction_fixture_material(CRender& renderer, JunctionFixtureMaterial& fixture)
{
	strconcat(sizeof(fixture.decoder_name), fixture.decoder_name, renderer.getShaderPath(), "common_functions.h");
	constexpr LPCSTR decode_1024 = "float2unpack_tc_base(float2tc,floatdu,floatdv){return(tc.xy+float2(du,dv))*(32.0/32768.0);";
	if (!FS.exist(fixture.decoder, "$game_shaders$", fixture.decoder_name) || !fixture_shader_contains(fixture.decoder, decode_1024))
	{
		fixture.detail = fixture.decoder_name;
		return "shader_uv_contract";
	}
	CBlender_deffer_flat blender;
	fixture.texture = create_junction_material(blender, fixture.material, 0, fixture.dds);
	if (!fixture.texture)
	{
		fixture.detail = "junction terrain slot 0";
		return "fixture_material";
	}
	const auto& passes = fixture.material->E[SE_R2_NORMAL_LQ]->passes;
	if (passes.size() != 1 || !passes[0]._get() || !has_wrapped_base_sampler(*passes[0]._get()))
	{
		fixture.detail = fixture.dds;
		return "fixture_sampler";
	}
	const auto& vs = passes[0]->vs;
	fixture.vs_name = vs._get() ? vs->cName.c_str() : nullptr;
	string_path vertex_shader_name;
	if (fixture.vs_name)
		strconcat(sizeof(vertex_shader_name), vertex_shader_name, renderer.getShaderPath(), fixture.vs_name);
	if (!fixture.vs_name || !FS.exist(fixture.vertex_shader, "$game_shaders$", vertex_shader_name, ".vs") ||
		!fixture_shader_contains(fixture.vertex_shader, "unpack_tc_base(I.tc,I.T.w,I.B.w)"))
	{
		fixture.detail = fixture.vs_name ? fixture.vs_name : "missing";
		return "fixture_vertex_shader";
	}
	return nullptr;
}
}

using namespace rsg_r4::junction_material;
using rsg_r4::JunctionVertex;
namespace portable = rsg_r4::portable;

namespace
{
namespace lod = rsg_streaming::portable_lod;
namespace residency = rsg_streaming::terrain_residency;

constexpr portable::CellId ohio_lod_cells[] = {{-2, 0}, {-2, 1}, {-1, 0}, {-1, 1}};
constexpr residency::Distances ohio_lod_distances{12, 20, 96};
constexpr u32 ohio_lod_delay_frames = 8;
constexpr ULONGLONG ohio_lod_io_timeout_ms = 2000;
constexpr LPCSTR ohio_lod_files[] = {"level", "level.geom", "level.geomx", "level.wmt", "level.wml"};

bool regular_loose_file(const std::filesystem::path& path, WIN32_FILE_ATTRIBUTE_DATA& data)
{
	return GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) &&
		!(data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

bool real_directory(const std::filesystem::path& path)
{
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
		!(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

template <size_t Size>
bool pinned_ohio_package(const std::filesystem::path& path, std::string_view expected)
{
	std::array<unsigned char, Size> bytes{};
	std::ifstream file(path, std::ios::binary);
	if (!file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) || file.peek() != std::char_traits<char>::eof())
		return false;

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
		return false;
	std::array<unsigned char, 32> digest{};
	const auto status = BCryptHash(algorithm, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()),
		digest.data(), static_cast<ULONG>(digest.size()));
	BCryptCloseAlgorithmProvider(algorithm, 0);
	if (status < 0)
		return false;

	constexpr char hex[] = "0123456789ABCDEF";
	for (size_t index = 0; index < digest.size(); ++index)
		if (expected[index * 2] != hex[digest[index] >> 4] || expected[index * 2 + 1] != hex[digest[index] & 15])
			return false;
	return true;
}

LPCSTR check_ohio_lod_ownership(std::filesystem::path& wmt, std::filesystem::path& wml)
{
	if (!FS.path_exist("$fs_root$"))
		return "wrong_profile";
	string_path profile, expected_profile, levels, expected_levels, level, expected_level;
	FS.update_path(profile, "$app_data_root$", "");
	FS.update_path(expected_profile, "$fs_root$", "appdata-ohio-lod\\");
	FS.update_path(levels, "$game_levels$", "");
	FS.update_path(expected_levels, "$fs_root$", "gamedata\\levels\\");
	FS.update_path(level, "$level$", "level");
	FS.update_path(expected_level, "$game_levels$", "wm14_st_clairsville\\level");
	if (_stricmp(profile, expected_profile) || _stricmp(levels, expected_levels) || _stricmp(level, expected_level))
		return "wrong_profile";

	const std::filesystem::path appdata = std::filesystem::path(profile).parent_path();
	const std::filesystem::path level_dir = std::filesystem::path(level).parent_path();
	if (!real_directory(appdata) || !real_directory(level_dir.parent_path().parent_path()) ||
		!real_directory(level_dir.parent_path()) || !real_directory(level_dir))
		return "profile_directory";

	if (FS.exist("$level$", "level.geom2") || FS.exist("$level$", "level.geomx2"))
		return "unexpected_geometry_split";

	const auto marker = appdata / "ohio-west-lod.ownership";
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!regular_loose_file(marker, data))
		return "ownership_marker_missing";
	std::string expected = "WAYMARK_OHIO_WEST_LOD_1\n";
	for (LPCSTR name : ohio_lod_files)
	{
		string_path path;
		const auto* entry = FS.exist(path, "$level$", name);
		if (!entry || entry->vfs != u32(-1) || !regular_loose_file(path, data))
			return "missing_loose_profile_file";

		const u64 bytes = (u64(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
		const u64 utc_filetime = (u64(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
		expected += name;
		expected += "|" + std::to_string(bytes) + "|" + std::to_string(utc_filetime) + "\n";
	}
	std::array<char, 512> contents{};
	std::ifstream file(marker, std::ios::binary);
	if (!file.read(contents.data(), expected.size()) || file.peek() != std::char_traits<char>::eof() ||
		std::string_view(contents.data(), expected.size()) != expected)
		return "ownership_marker_mismatch";

	wmt = level_dir / "level.wmt";
	wml = level_dir / "level.wml";
	if (!pinned_ohio_package<14112>(wmt, "455AEB35942C3624EFF990FF4FF2D7E2FA14E313D413A98B8788B6A27AC4C14E") ||
		!pinned_ohio_package<6432>(wml, "C7EBA735C58E89CD0C305EBC87D6F77E10508A4E2899F1F88175BB08C5E19F3D"))
		return "unexpected_package_bytes";
	return nullptr;
}

template <typename... Args>
void ohio_lod_log(LPCSTR format, Args... args) noexcept
{
	try
	{
		Msg(format, args...);
	}
	catch (...)
	{
		OutputDebugStringA("[RSG-R4-LOD] event=log_failed\n");
	}
}

struct OhioLodMesh
{
	Microsoft::WRL::ComPtr<ID3DVertexBuffer> buffer;
	u32 bytes = 0;
	u32 faces = 0;
	bool failed = false;
};

LPCSTR ohio_lod_tier(residency::Draw draw)
{
	switch (draw)
	{
	case residency::Draw::full: return "full";
	case residency::Draw::proxy: return "coarse";
	case residency::Draw::hidden: return "hidden";
	}
	return "unknown";
}

bool upload_ohio_lod_vertices(const rsg_r4::JunctionTriangle* triangles, u32 faces, OhioLodMesh& mesh)
{
	static_assert(sizeof(rsg_r4::JunctionTriangle) == 3 * sizeof(JunctionVertex));
	const u32 bytes = faces * static_cast<u32>(sizeof(*triangles));
	D3D11_BUFFER_DESC descriptor{};
	descriptor.ByteWidth = bytes;
	descriptor.Usage = D3D11_USAGE_IMMUTABLE;
	descriptor.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	D3D11_SUBRESOURCE_DATA initial{};
	initial.pSysMem = triangles;
	Microsoft::WRL::ComPtr<ID3DVertexBuffer> buffer;
	const HRESULT result = HW.pDevice->CreateBuffer(&descriptor, &initial, buffer.GetAddressOf());
	if (FAILED(result) || !buffer)
	{
		ohio_lod_log("! [RSG-R4-LOD] event=create_buffer_failed bytes=%u hresult=%08x", bytes, static_cast<u32>(result));
		return false;
	}
	mesh.buffer = std::move(buffer);
	mesh.bytes = bytes;
	mesh.faces = faces;
	return true;
}

template <typename Source>
bool upload_ohio_lod_mesh(const Source& source, OhioLodMesh& mesh)
{
	constexpr size_t faces = std::tuple_size_v<decltype(source.triangles)>;
	rsg_r4::PortableJunctionMesh<faces> packed;
	return rsg_r4::pack_portable_cell(source, packed) &&
		upload_ohio_lod_vertices(packed.triangles.data(), static_cast<u32>(faces), mesh);
}

struct OhioLodRequest
{
	size_t slot = 0;
	residency::Draw tier = residency::Draw::hidden;
	u32 generation = 0;
	u32 residence = 0;

	bool operator==(const OhioLodRequest& other) const noexcept
	{
		return slot == other.slot && tier == other.tier && generation == other.generation && residence == other.residence;
	}
};

struct OhioLodResult
{
	OhioLodRequest request;
	LPCSTR status = "exception";
	u32 faces = 0;
	u32 thread = 0;
	std::uint64_t bytes_read = 0;
	ULONGLONG elapsed_ms = 0;
	std::array<rsg_r4::JunctionTriangle, portable::triangle_count> triangles{};
};

bool ohio_lod_expected_coverage(const portable::PackageIndex& index) noexcept
{
	return index.cell_count == 8 && index.origin_x == -2250 && index.origin_z == -106 &&
		index.first.x == -2 && index.first.z == 0 && index.last.x == 1 && index.last.z == 1;
}

// The detached worker must not hold a CRT file stream across a stalled
// filesystem call. Keep the validated wire readers and swap only the file I/O
// policy for the isolated async mode.
struct OhioLodFilePath
{
	const wchar_t* name;
	const std::atomic<bool>* stopping;
};

class OhioLodFile
{
public:
	OhioLodFile() = default;
	~OhioLodFile() { close(); }
	OhioLodFile(const OhioLodFile&) = delete;
	OhioLodFile& operator=(const OhioLodFile&) = delete;

	void open(OhioLodFilePath path, std::ios::openmode) noexcept
	{
		stopping_ = path.stopping;
		if (stopping_->load())
			return;
		file_ = CreateFileW(path.name, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (!is_open())
			return;
		BY_HANDLE_FILE_INFORMATION info{};
		good_ = !stopping_->load() && GetFileType(file_) == FILE_TYPE_DISK &&
			!stopping_->load() && GetFileInformationByHandle(file_, &info) &&
			!(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
		if (!good_)
			close();
	}

	bool is_open() const noexcept { return file_ != INVALID_HANDLE_VALUE; }
	explicit operator bool() const noexcept { return good_ && is_open() && !stopping_->load(); }
	void clear() noexcept { good_ = true; }

	void close() noexcept
	{
		if (is_open())
			CloseHandle(file_);
		file_ = INVALID_HANDLE_VALUE;
		good_ = false;
	}

	void seekg(std::streamoff offset, std::ios::seekdir from = std::ios::beg) noexcept
	{
		LARGE_INTEGER distance{};
		distance.QuadPart = offset;
		good_ = static_cast<bool>(*this) &&
			SetFilePointerEx(file_, distance, &position_, from == std::ios::end ? FILE_END : FILE_BEGIN);
	}

	std::streamoff tellg() const noexcept { return *this ? position_.QuadPart : -1; }

	void read(char* bytes, std::streamsize size) noexcept
	{
		count_ = 0;
		good_ = static_cast<bool>(*this) && size >= 0 && size <= MAXDWORD &&
			ReadFile(file_, bytes, static_cast<DWORD>(size), &count_, nullptr) && count_ == size;
	}

	std::streamsize gcount() const noexcept { return count_; }

private:
	HANDLE file_ = INVALID_HANDLE_VALUE;
	const std::atomic<bool>* stopping_ = nullptr;
	LARGE_INTEGER position_{};
	DWORD count_ = 0;
	bool good_ = false;
};

using OhioLodReader = lod::BasicPagedReader<OhioLodFile>;
static_assert(std::atomic<u32>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);

// One kernel handle for the entire process. A retiring worker keeps this slot
// until the OS reports thread exit, even when another level already loaded.
// The process closes the last handle if no subsequent start reaps it.
SRWLOCK ohio_lod_reader_slot_lock = SRWLOCK_INIT;
HANDLE ohio_lod_reader_thread = nullptr;

class OhioLodWorker
{
public:
	struct Startup
	{
		std::optional<portable::PackageIndex> index;
		LPCSTR failure = nullptr;
		ULONGLONG finished = 0;
	};
	struct Exchange
	{
		std::optional<OhioLodResult> result;
		std::optional<OhioLodRequest> running;
		ULONGLONG started = 0;
		bool queued = false;
		LPCSTR failure = nullptr;
	};
	struct Detach
	{
		void operator()(OhioLodWorker* worker) const noexcept
		{
			worker->stopping_.store(true);
			if (worker->wake_)
				SetEvent(worker->wake_);
			worker->release();
		}
	};
	using Owner = std::unique_ptr<OhioLodWorker, Detach>;

	static Owner create(const std::filesystem::path& wmt, const std::filesystem::path& wml) noexcept
	{
		const auto& fine_path = wmt.native();
		const auto& coarse_path = wml.native();
		if (fine_path.size() >= MAX_PATH || coarse_path.size() >= MAX_PATH)
			return {};
		static_assert(alignof(OhioLodWorker) <= MEMORY_ALLOCATION_ALIGNMENT);
		auto* storage = HeapAlloc(GetProcessHeap(), 0, sizeof(OhioLodWorker));
		if (!storage)
			return {};
		Owner worker(new (storage) OhioLodWorker);
		std::copy(fine_path.begin(), fine_path.end(), worker->wmt_.begin());
		std::copy(coarse_path.begin(), coarse_path.end(), worker->wml_.begin());
		return worker;
	}

	LPCSTR start() noexcept
	{
		// The worker can execute after renderer teardown. Reject a configuration
		// whose renderer code could be unmapped as a DLL before the worker exits.
		HMODULE module = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
			GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&entry), &module) ||
			module != GetModuleHandleW(nullptr))
			return "worker_module_lifetime";
		if (!(wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr)))
			return "worker_event";
		if (!TryAcquireSRWLockExclusive(&ohio_lod_reader_slot_lock))
			return "worker_slot_busy";
		if (ohio_lod_reader_thread)
		{
			if (WaitForSingleObject(ohio_lod_reader_thread, 0) != WAIT_OBJECT_0)
			{
				ReleaseSRWLockExclusive(&ohio_lod_reader_slot_lock);
				return "worker_slot_busy";
			}
			CloseHandle(ohio_lod_reader_thread);
		}
		refs_.fetch_add(1);
		ohio_lod_reader_thread = CreateThread(nullptr, 0, &entry, this, 0, nullptr);
		const bool started = ohio_lod_reader_thread != nullptr;
		ReleaseSRWLockExclusive(&ohio_lod_reader_slot_lock);
		if (!started)
			release();
		return started ? nullptr : "worker_start";
	}

	std::optional<Startup> poll_startup() noexcept
	{
		if (!TryAcquireSRWLockExclusive(&lock_))
			return {};
		const auto status = startup_;
		ReleaseSRWLockExclusive(&lock_);
		return status;
	}

	void exchange(std::optional<OhioLodRequest> desired, Exchange& output) noexcept
	{
		if (!TryAcquireSRWLockExclusive(&lock_))
			return;
		if (ready_ && ready_->request.generation != generation_.load())
			ready_.reset();
		if (ready_)
		{
			output.result = std::move(ready_);
			ready_.reset();
		}
		else if (running_)
		{
			output.running = running_;
			output.started = started_;
		}
		else if (!stopping_.load())
		{
			output.queued = desired && (!pending_ || !(*pending_ == *desired));
			pending_ = desired; // An unstarted request can be reprioritized or withdrawn.
			if (pending_)
				SetEvent(wake_);
		}
		else
			output.failure = startup_.failure;
		ReleaseSRWLockExclusive(&lock_);
	}

	void invalidate(u32 generation) noexcept
	{
		generation_.store(generation);
		SetEvent(wake_);
	}

private:
	OhioLodWorker() noexcept = default;
	OhioLodWorker(const OhioLodWorker&) = delete;
	OhioLodWorker& operator=(const OhioLodWorker&) = delete;
	~OhioLodWorker()
	{
		if (wake_)
			CloseHandle(wake_);
	}

	void release() noexcept
	{
		if (refs_.fetch_sub(1) == 1)
		{
			this->~OhioLodWorker();
			HeapFree(GetProcessHeap(), 0, this);
		}
	}

	static DWORD WINAPI entry(void* data) noexcept
	{
		auto& worker = *static_cast<OhioLodWorker*>(data);
		_mm_setcsr(worker.fp_control_);
		if (!worker.stopping_.load())
			worker.run();
		worker.release();
		return 0;
	}

	static void read_page(OhioLodReader& reader, OhioLodRequest request, OhioLodResult& result) noexcept
	{
		const auto start = GetTickCount64();
		const auto bytes_before = reader.terrain_reads().bytes + reader.proxy_reads().bytes;
		result.request = request;
		result.thread = GetCurrentThreadId();
		try
		{
			const auto id = ohio_lod_cells[request.slot];
			const auto pack = [&](const auto& source)
			{
				constexpr size_t faces = std::tuple_size_v<decltype(source.triangles)>;
				rsg_r4::PortableJunctionMesh<faces> mesh;
				if (!rsg_r4::pack_portable_cell(source, mesh))
				{
					result.status = "pack_failed";
					return;
				}
				std::copy(mesh.triangles.begin(), mesh.triangles.end(), result.triangles.begin());
				result.faces = static_cast<u32>(faces);
			};
			if (request.tier == residency::Draw::full)
			{
				portable::Cell source;
				const auto status = reader.read_cell(id, source);
				result.status = portable_status_name(status);
				if (status == portable::Status::ok)
					pack(source);
			}
			else
			{
				lod::Proxy source;
				const auto status = reader.read_proxy(id, source);
				result.status = portable_status_name(status);
				if (status == portable::Status::ok)
					pack(source);
			}
		}
		catch (...)
		{
			result.faces = 0;
			result.status = "exception";
		}
		result.bytes_read = reader.terrain_reads().bytes + reader.proxy_reads().bytes - bytes_before;
		result.elapsed_ms = GetTickCount64() - start;
	}

	void run() noexcept
	{
		OhioLodReader reader;
		Startup initial;
		const auto status = reader.open(OhioLodFilePath{wmt_.data(), &stopping_},
			OhioLodFilePath{wml_.data(), &stopping_});
		if (status != portable::Status::ok)
			initial.failure = portable_status_name(status);
		else if (!ohio_lod_expected_coverage(reader.index()->coverage()))
			initial.failure = "package_layout";
		else
			initial.index = reader.index()->coverage();
		initial.finished = GetTickCount64();

		AcquireSRWLockExclusive(&lock_);
		startup_ = initial;
		if (initial.failure)
			stopping_.store(true);
		ReleaseSRWLockExclusive(&lock_);
		while (!stopping_.load())
		{
			AcquireSRWLockExclusive(&lock_);
			const auto request = pending_;
			pending_.reset();
			const bool requested = request && request->generation == generation_.load();
			if (requested)
			{
				running_ = request;
				started_ = GetTickCount64();
			}
			ReleaseSRWLockExclusive(&lock_);
			if (!requested)
			{
				// Only this worker waits. Stop signals the event even if a
				// request or an invalidation was racing with the idle wait.
				if (WaitForSingleObject(wake_, INFINITE) != WAIT_OBJECT_0)
				{
					AcquireSRWLockExclusive(&lock_);
					startup_.failure = "worker_wait_failed";
					stopping_.store(true);
					ReleaseSRWLockExclusive(&lock_);
				}
				continue;
			}

			OhioLodResult result;
			const bool read = !stopping_.load() && request->generation == generation_.load();
			if (read)
				read_page(reader, *request, result);
			AcquireSRWLockExclusive(&lock_);
			running_.reset();
			if (read && !stopping_.load() && request->generation == generation_.load())
				ready_ = std::move(result);
			ReleaseSRWLockExclusive(&lock_);
		}
	}

	std::array<wchar_t, MAX_PATH> wmt_{}, wml_{};
	const unsigned fp_control_ = _mm_getcsr();
	HANDLE wake_ = nullptr;
	SRWLOCK lock_ = SRWLOCK_INIT;
	Startup startup_;
	std::optional<OhioLodRequest> pending_, running_;
	std::optional<OhioLodResult> ready_;
	ULONGLONG started_ = 0;
	std::atomic<u32> refs_{1};
	std::atomic<u32> generation_{1};
	std::atomic<bool> stopping_{false};
};

struct OhioLodCell
{
	OhioLodMesh full, coarse;
	bool wanted_full = false;
	residency::Draw submitted = residency::Draw::hidden;
	residency::Draw delayed_tier = residency::Draw::hidden;
	u32 delay_start = 0;
};

void retire_ohio_lod_mesh(OhioLodMesh& mesh, portable::CellId id, residency::Draw tier, LPCSTR reason) noexcept
{
	if (!mesh.buffer)
		return;
	const u32 faces = mesh.faces;
	const u32 bytes = mesh.bytes;
	mesh = {};
	ohio_lod_log("[RSG-R4-LOD] event=retire frame=%u cell=(%d,%d) tier=%s faces=%u bytes=%u reason=%s",
		Device.dwFrame, id.x, id.z, ohio_lod_tier(tier), faces, bytes, reason);
}

bool defer_ohio_lod_request(bool enabled, OhioLodCell& cell, portable::CellId id, residency::Draw target)
{
	const auto fallback = target == residency::Draw::full ? residency::Draw::proxy : residency::Draw::full;
	if (!enabled || id.x != -1 || id.z != 0 || cell.submitted != fallback)
		return false;
	if (cell.delayed_tier != target)
	{
		cell.delayed_tier = target;
		cell.delay_start = Device.dwFrame;
		const auto& mesh = fallback == residency::Draw::full ? cell.full : cell.coarse;
		ohio_lod_log("[RSG-R4-LOD] event=delay frame=%u cell=(%d,%d) requested=%s fallback=%s faces=%u frames=%u",
			Device.dwFrame, id.x, id.z, ohio_lod_tier(target), ohio_lod_tier(fallback), mesh.faces, ohio_lod_delay_frames);
	}
	return Device.dwFrame - cell.delay_start < ohio_lod_delay_frames;
}

constexpr size_t ohio_lod_cell_count = std::size(ohio_lod_cells);
using OhioLodCells = std::array<OhioLodCell, ohio_lod_cell_count>;
using OhioLodSelection = std::array<residency::Draw, ohio_lod_cell_count>;

struct OhioAsyncLod
{
	OhioLodWorker::Owner worker;
	std::optional<portable::PackageIndex> index;
	std::optional<u32> last_frame;
	std::array<u32, ohio_lod_cell_count> residences{};
	std::array<bool, ohio_lod_cell_count> retained{};
	OhioLodSelection pending{}, fallback_logged{};
	const ULONGLONG launched = GetTickCount64();
	u32 generation = 1;
	float last_x = 0.f, last_z = 0.f;
	bool start_failed = false;
	bool reader_failed = false;

	OhioAsyncLod(std::filesystem::path wmt, std::filesystem::path wml)
		: worker(OhioLodWorker::create(wmt, wml)) {}

	const portable::PackageIndex* coverage() noexcept
	{
		if (start_failed)
			return nullptr;
		if (!index)
		{
			const auto status = worker->poll_startup();
			const auto end = status && status->index ? status->finished : GetTickCount64();
			const LPCSTR failure = status ? status->failure : nullptr;
			if (failure || end - launched >= ohio_lod_io_timeout_ms)
			{
				start_failed = true;
				worker.reset();
				ohio_lod_log("! [RSG-R4-LOD] event=async_start_reject reason=%s", failure ? failure : "startup_timeout");
				return nullptr;
			}
			if (!status)
				return nullptr;
			index = status->index;
			if (index)
				ohio_lod_log("[RSG-R4-LOD] event=async_ready cells=%zu", ohio_lod_cell_count);
		}
		return index ? &*index : nullptr;
	}

	void reset() noexcept
	{
		++generation;
		if (worker)
			worker->invalidate(generation);
		last_frame.reset();
		residences = {};
		retained = {};
		pending = {};
		fallback_logged = {};
	}
};

OhioLodMesh& ohio_lod_requested_mesh(OhioLodCell& cell, residency::Draw tier)
{
	return tier == residency::Draw::full ? cell.full : cell.coarse;
}

double ohio_lod_cell_distance_squared(double x, double z, double minimum_x, double minimum_z)
{
	const auto dx = residency::detail::distance_to_interval(x, minimum_x, minimum_x + portable::cell_side);
	const auto dz = residency::detail::distance_to_interval(z, minimum_z, minimum_z + portable::cell_side);
	return dx * dx + dz * dz;
}

void select_ohio_async_tiles(OhioAsyncLod& async, OhioLodCells& cells, const Fvector& camera,
	CFrustum& view, bool use_delay, OhioLodSelection& selected)
{
	const auto frame = Device.dwFrame;
	const auto& index = *async.index;
	const bool new_frame = async.last_frame != frame;
	const bool valid_camera = portable::detail::finite_coordinate(camera.x) && portable::detail::finite_coordinate(camera.z);
	double forecast_x = camera.x, forecast_z = camera.z;
	if (new_frame && valid_camera && async.last_frame && frame - *async.last_frame == 1 &&
		portable::detail::finite_coordinate(async.last_x) && portable::detail::finite_coordinate(async.last_z))
	{
		const double dx = double(camera.x) - async.last_x, dz = double(camera.z) - async.last_z;
		const auto step = std::sqrt(dx * dx + dz * dz);
		if (step > 0 && step <= 32.0)
		{
			const double lookahead = (std::min)(4.0, 16.0 / step);
			forecast_x += dx * lookahead;
			forecast_z += dz * lookahead;
		}
	}
	std::array<bool, ohio_lod_cell_count> visible{};
	std::array<std::optional<OhioLodRequest>, ohio_lod_cell_count> wanted{};
	std::optional<OhioLodRequest> best;
	async.pending = {};
	int best_rank = 3;
	double best_distance = 0;
	constexpr double range_squared = double(ohio_lod_distances.far_visible) * ohio_lod_distances.far_visible;
	for (size_t i = 0; i < cells.size(); ++i)
	{
		auto& cell = cells[i];
		const auto id = ohio_lod_cells[i];
		const double x = static_cast<double>(portable::detail::cell_origin(index.origin_x, id.x));
		const double z = static_cast<double>(portable::detail::cell_origin(index.origin_z, id.z));
		const auto distance = valid_camera ? ohio_lod_cell_distance_squared(camera.x, camera.z, x, z) : range_squared + 1;
		if (distance > range_squared)
		{
			if (async.retained[i])
			{
				++async.residences[i];
				retire_ohio_lod_mesh(cell.full, id, residency::Draw::full, "outside_range");
				retire_ohio_lod_mesh(cell.coarse, id, residency::Draw::proxy, "outside_range");
				cell = {};
				async.retained[i] = false;
			}
			continue;
		}
		async.retained[i] = true;
		Fvector centre;
		centre.set(float(x + 8), 160.5f, float(z + 8));
		visible[i] = !!view.testSphere_dirty(centre, 12.f);
		const auto decision = residency::plan(index, id, camera.x, camera.z, visible[i], ohio_lod_distances,
			{cell.wanted_full, cell.full.buffer != nullptr, false, cell.coarse.buffer != nullptr});
		if (!decision)
			continue;
		cell.wanted_full = decision->full_requested;
		const auto forecast_distance = ohio_lod_cell_distance_squared(forecast_x, forecast_z, x, z);
		const bool uncovered = !cell.full.buffer && !cell.coarse.buffer;
		const bool coarse_first = uncovered && !cell.coarse.failed;
		const bool need_full = cell.wanted_full && !cell.full.failed;
		const auto tier = need_full && !coarse_first ? residency::Draw::full : residency::Draw::proxy;
		auto& target = ohio_lod_requested_mesh(cell, tier);
		const bool predicted = !visible[i] && forecast_distance < distance;
		if (async.reader_failed || (!visible[i] && !predicted) || target.buffer || target.failed)
			continue;
		async.pending[i] = tier;
		if (cell.delayed_tier != tier)
			cell.delayed_tier = residency::Draw::hidden;
		if (defer_ohio_lod_request(use_delay, cell, id, tier))
			continue;
		wanted[i] = OhioLodRequest{i, tier, async.generation, async.residences[i]};
		const int rank = visible[i] ? (uncovered && tier == residency::Draw::proxy ? 0 : 1) : 2;
		if (rank < best_rank || (rank == best_rank && forecast_distance < best_distance))
		{
			best = wanted[i];
			best_rank = rank;
			best_distance = forecast_distance;
		}
	}
	if (new_frame)
	{
		async.last_frame = frame;
		async.last_x = camera.x;
		async.last_z = camera.z;
		OhioLodWorker::Exchange exchange;
		if (!async.reader_failed)
			async.worker->exchange(best, exchange);
		if (exchange.failure)
		{
			async.reader_failed = true;
			async.worker.reset();
			async.pending = {};
			ohio_lod_log("! [RSG-R4-LOD] event=async_worker_failed reason=%s", exchange.failure);
		}
		if (exchange.queued)
		{
			const auto id = ohio_lod_cells[best->slot];
			ohio_lod_log("[RSG-R4-LOD] event=async_request frame=%u cell=(%d,%d) tier=%s generation=%u residence=%u rank=%d",
				frame, id.x, id.z, ohio_lod_tier(best->tier), best->generation, best->residence, best_rank);
		}
		const auto still_wanted = [&](const OhioLodRequest& request)
		{
			return wanted[request.slot] && *wanted[request.slot] == request;
		};
		if (exchange.running && GetTickCount64() - exchange.started >= ohio_lod_io_timeout_ms)
		{
			const auto request = *exchange.running;
			const auto id = ohio_lod_cells[request.slot];
			async.reader_failed = true;
			async.worker.reset();
			async.pending = {};
			ohio_lod_log("! [RSG-R4-LOD] event=async_timeout frame=%u cell=(%d,%d) tier=%s",
				frame, id.x, id.z, ohio_lod_tier(request.tier));
		}
		if (exchange.result)
		{
			const auto& page = *exchange.result;
			const auto id = ohio_lod_cells[page.request.slot];
			if (still_wanted(page.request))
			{
				async.pending[page.request.slot] = residency::Draw::hidden;
				auto& mesh = ohio_lod_requested_mesh(cells[page.request.slot], page.request.tier);
				const auto expected_faces = page.request.tier == residency::Draw::full ? portable::triangle_count : lod::triangle_count;
				bool uploaded = false;
				LPCSTR status = page.elapsed_ms >= ohio_lod_io_timeout_ms ? "timeout" : page.status;
				try
				{
					uploaded = page.elapsed_ms < ohio_lod_io_timeout_ms && page.faces == static_cast<u32>(expected_faces) &&
						upload_ohio_lod_vertices(page.triangles.data(), page.faces, mesh);
				}
				catch (...)
				{
					mesh = {};
					status = "upload_exception";
				}
				mesh.failed = !uploaded;
				ohio_lod_log("[RSG-R4-LOD] event=%s frame=%u cell=(%d,%d) tier=%s faces=%u bytes=%u read=%s read_bytes=%llu read_pack_ms=%llu reader_thread=%u upload_thread=%u",
					uploaded ? "async_upload" : "async_upload_failed", frame, id.x, id.z, ohio_lod_tier(page.request.tier), mesh.faces,
					mesh.bytes, status,
					static_cast<unsigned long long>(page.bytes_read), static_cast<unsigned long long>(page.elapsed_ms),
					page.thread, static_cast<u32>(GetCurrentThreadId()));
			}
			else
				ohio_lod_log("[RSG-R4-LOD] event=async_discard frame=%u cell=(%d,%d) tier=%s generation=%u residence=%u",
					frame, id.x, id.z, ohio_lod_tier(page.request.tier), page.request.generation, page.request.residence);
		}
	}
	for (size_t i = 0; i < cells.size(); ++i)
	{
		if (!visible[i] || async.pending[i] == residency::Draw::hidden)
			async.fallback_logged[i] = residency::Draw::hidden;
		if (!visible[i])
			continue;
		const auto& cell = cells[i];
		const auto decision = residency::plan(index, ohio_lod_cells[i], camera.x, camera.z, true, ohio_lod_distances,
			{cell.wanted_full, cell.full.buffer != nullptr, false, cell.coarse.buffer != nullptr});
		if (decision)
			selected[i] = decision->draw;
	}
}
}

struct CRender::PortableLod
{
	lod::PagedReader reader;
	std::optional<OhioAsyncLod> async;
	ref_shader material;
	SDeclaration declaration;
	OhioLodCells cells;
	std::optional<u32> last_request_frame;
	bool delay = false;
};

void CRender::load_portable_lod() noexcept
try
{
	const auto reject = [](LPCSTR reason)
	{
		ohio_lod_log("! [RSG-R4-LOD] event=reject reason=%s", reason);
	};
	const auto name = g_pGameLevel->name();
	if (!name.c_str() || _stricmp(name.c_str(), "wm14_st_clairsville"))
		return reject("wrong_level");
	const bool async = Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod_async);
	if (async && Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod))
		return reject("conflicting_lod_modes");

	std::filesystem::path wmt, wml;
	if (auto reason = check_ohio_lod_ownership(wmt, wml))
		return reject(reason);

	auto candidate = std::make_unique<PortableLod>();
	if (!async)
	{
		const auto status = candidate->reader.open(wmt, wml);
		if (status != portable::Status::ok)
			return reject(portable_status_name(status));
		if (!ohio_lod_expected_coverage(candidate->reader.index()->coverage()))
			return reject("package_layout");
	}

	JunctionFixtureMaterial fixture;
	if (LPCSTR reason = prepare_junction_fixture_material(*this, fixture))
		return reject(reason);
	candidate->material = fixture.material;
	const auto& vertex_shader = candidate->material->E[SE_R2_NORMAL_LQ]->passes[0]->vs;
	if (!vertex_shader->signature._get() || !vertex_shader->signature->signature)
		return reject("fixture_input_signature");

	// One private declaration serves both tiers. Stage its only layout before
	// recording so draws do not allocate in the backend input-layout cache.
	auto& declaration = candidate->declaration;
	declaration.dcl_code.assign(std::begin(junction_vertex_declaration), std::end(junction_vertex_declaration));
	dx10BufferUtils::ConvertVertexDeclaration(declaration.dcl_code, declaration.dx10_dcl_code);
	auto* signature = vertex_shader->signature->signature;
	auto& layout = declaration.vs_to_layout[signature];
	const HRESULT result = HW.pDevice->CreateInputLayout(declaration.dx10_dcl_code.data(),
		static_cast<UINT>(declaration.dx10_dcl_code.size() - 1), signature->GetBufferPointer(),
		signature->GetBufferSize(), &layout);
	if (FAILED(result) || !layout)
		return reject("fixture_input_layout");

	if (async)
	{
		candidate->async.emplace(std::move(wmt), std::move(wml));
		if (!candidate->async->worker)
			return reject("worker_storage_or_path");
		if (const auto reason = candidate->async->worker->start())
			return reject(reason);
	}
	candidate->delay = Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod_delay);
	m_portable_lod = candidate.release();
	if (async)
		ohio_lod_log("[RSG-R4-LOD] event=async_armed level=%s profile=appdata-ohio-lod cells=%zu distances=12,20,96 texture=%s delay=%u collision=unchanged",
			name.c_str(), ohio_lod_cell_count, fixture.texture, m_portable_lod->delay ? ohio_lod_delay_frames : 0);
	else
		ohio_lod_log("[RSG-R4-LOD] event=armed level=%s profile=appdata-ohio-lod cells=%zu distances=12,20,96 texture=%s delay=%u collision=unchanged",
			name.c_str(), ohio_lod_cell_count, fixture.texture, m_portable_lod->delay ? ohio_lod_delay_frames : 0);
}
catch (...)
{
	ohio_lod_log("! [RSG-R4-LOD] event=reject reason=load_exception");
}

LPCSTR CRender::wm14_wall_intact_preflight()
{
    if (b_loaded || m_portable_lod)
        return "renderer_already_loaded";
    std::filesystem::path wmt, wml;
    return check_ohio_lod_ownership(wmt, wml);
}

bool CRender::wm14_wall_intact_reader_retired()
{
    if (m_portable_lod || !TryAcquireSRWLockExclusive(&ohio_lod_reader_slot_lock))
        return false;
    const bool retired = !ohio_lod_reader_thread ||
        WaitForSingleObject(ohio_lod_reader_thread, ohio_lod_io_timeout_ms) == WAIT_OBJECT_0;
    if (retired && ohio_lod_reader_thread)
    {
        CloseHandle(ohio_lod_reader_thread);
        ohio_lod_reader_thread = nullptr;
    }
    ReleaseSRWLockExclusive(&ohio_lod_reader_slot_lock);
    return retired;
}

void CRender::release_portable_lod(LPCSTR reason, bool close_reader) noexcept
{
	if (!m_portable_lod)
		return;
	auto& state = *m_portable_lod;
	const bool async = state.async.has_value();
	if (async)
	{
		if (close_reader)
			state.async->worker.reset();
		else
			state.async->reset();
	}
	for (size_t i = 0; i < state.cells.size(); ++i)
	{
		auto& cell = state.cells[i];
		retire_ohio_lod_mesh(cell.full, ohio_lod_cells[i], residency::Draw::full, reason);
		retire_ohio_lod_mesh(cell.coarse, ohio_lod_cells[i], residency::Draw::proxy, reason);
		cell = {};
	}
	state.last_request_frame.reset();
	if (close_reader)
	{
		delete m_portable_lod;
		m_portable_lod = nullptr;
	}
	ohio_lod_log("[RSG-R4-LOD] event=release frame=%u reason=%s reader=%s", Device.dwFrame, reason, close_reader ? (async ? "detached" : "closed") : "retained");
}

void CRender::render_portable_lod_tiles(CBackend& immediate) noexcept
try
{
	if (!m_portable_lod)
		return;
	auto& state = *m_portable_lod;
	const auto* coverage = state.async ? state.async->coverage() : &state.reader.index()->coverage();
	if (!coverage)
		return;
	const auto& index = *coverage;
	const auto& camera = Device.vCameraPosition;
	CFrustum view;
	view.CreateFromMatrix(Device.mFullTransform, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);
	OhioLodSelection selected{};
	if (state.async)
		select_ohio_async_tiles(*state.async, state.cells, camera, view, state.delay, selected);
	else
	{
		for (size_t i = 0; i < state.cells.size(); ++i)
		{
			auto& cell = state.cells[i];
			const auto id = ohio_lod_cells[i];
			const auto x = portable::detail::cell_origin(index.origin_x, id.x);
			const auto z = portable::detail::cell_origin(index.origin_z, id.z);
			Fvector centre;
			// The pinned packages bound every west sample to Y=[159,162].
			centre.set(float(x + 8), 160.5f, float(z + 8));
			const bool in_view = !!view.testSphere_dirty(centre, 12.f);
			const auto plan = [&]
			{
				return residency::plan(index, id, camera.x, camera.z, in_view, ohio_lod_distances,
					{cell.wanted_full, cell.full.buffer != nullptr, false, cell.coarse.buffer != nullptr});
			};
			auto decision = plan();
			if (!decision || (!decision->keep_proxy && decision->draw == residency::Draw::hidden))
			{
				retire_ohio_lod_mesh(cell.full, id, residency::Draw::full, "outside_view_or_range");
				retire_ohio_lod_mesh(cell.coarse, id, residency::Draw::proxy, "outside_view_or_range");
				cell = {};
				continue;
			}

			cell.wanted_full = decision->full_requested;
			// An initial full upload can fail before any fallback is resident.
			const bool request_full = cell.wanted_full && !cell.full.failed;
			const auto requested = request_full ? residency::Draw::full : residency::Draw::proxy;
			auto& target = request_full ? cell.full : cell.coarse;
			if (cell.delayed_tier != requested)
				cell.delayed_tier = residency::Draw::hidden;
			if (!target.buffer && !target.failed && !defer_ohio_lod_request(state.delay, cell, id, requested) &&
				state.last_request_frame != Device.dwFrame)
			{
				state.last_request_frame = Device.dwFrame;
				portable::Status status = portable::Status::not_open;
				bool uploaded = false;
				LPCSTR read_result = "exception";
				try
				{
					if (request_full)
					{
						portable::Cell source;
						status = state.reader.read_cell(id, source);
						uploaded = status == portable::Status::ok && upload_ohio_lod_mesh(source, target);
					}
					else
					{
						lod::Proxy source;
						status = state.reader.read_proxy(id, source);
						uploaded = status == portable::Status::ok && upload_ohio_lod_mesh(source, target);
					}
					read_result = portable_status_name(status);
				}
				catch (...)
				{
					// A failed incoming tier must leave the resident tier available.
					target = {};
				}
				target.failed = !uploaded;
				ohio_lod_log("[RSG-R4-LOD] event=%s frame=%u cell=(%d,%d) tier=%s faces=%u bytes=%u read=%s",
					uploaded ? "upload" : "upload_failed", Device.dwFrame, id.x, id.z, ohio_lod_tier(requested),
					target.faces, target.bytes, read_result);
				decision = plan();
			}
			selected[i] = decision->draw;
		}
	}

	if (std::all_of(selected.begin(), selected.end(), [](auto tier) { return tier == residency::Draw::hidden; }))
		return;

	auto& commands = scene_static_cmd_lists[0]; // MainScenePass has joined and drained this context.
	CBackend::Recording recording;
	try
	{
		commands.context_id = RenderContext::SceneStaticFirst;
		commands.stat = {};
		const auto& transforms = immediate.xforms;
		commands.set_xform_view(transforms.m_v);
		commands.set_xform_project(transforms.m_p);
		commands.set_xform_view_prev(transforms.m_v_prev);
		commands.set_xform_project_prev(transforms.m_p_prev);
		Target->bind_scene_targets(commands);
		rmNormal(commands); // Bind the scene-sized viewport on this deferred context.
		commands.set_Format(&state.declaration);
		for (size_t i = 0; i < state.cells.size(); ++i)
		{
			const auto tier = selected[i];
			if (tier == residency::Draw::hidden)
				continue;
			const auto id = ohio_lod_cells[i];
			const auto& cell = state.cells[i];
			const auto& mesh = tier == residency::Draw::full ? cell.full : cell.coarse;
			const auto x = portable::detail::cell_origin(index.origin_x, id.x);
			const auto z = portable::detail::cell_origin(index.origin_z, id.z);
			Fmatrix translation;
			translation.translate(float(x), 0.f, float(z)); // Typed readers require integer origin_y == 0.
			commands.set_xform_world(translation);
			commands.set_xform_world_prev(translation);
			commands.set_Vertices(mesh.buffer.Get(), sizeof(JunctionVertex));
			commands.set_Element(state.material->E[SE_R2_NORMAL_LQ]);
			commands.set_CullMode(CULL_NONE);
			commands.apply_lmaterial();
			commands.Render(D3DPT_TRIANGLELIST, 0, mesh.faces);
		}
		commands.take_recording(recording); // FinishCommandList(FALSE), then invalidate the recording backend.
	}
	catch (...)
	{
		_RELEASE(recording.list);
		if (commands.context_id == RenderContext::SceneStaticFirst)
			commands.discard();
		ohio_lod_log("! [RSG-R4-LOD] event=record_failed frame=%u reason=exception", Device.dwFrame);
		return;
	}
	if (!recording.list)
	{
		ohio_lod_log("! [RSG-R4-LOD] event=record_failed frame=%u reason=no_command_list", Device.dwFrame);
		return;
	}

	// Preserve all immediate D3D bindings and its backend mirror, including current and previous world matrices.
	HW.get_context(CHW::IMM_CTX_ID)->ExecuteCommandList(recording.list, TRUE);
	_RELEASE(recording.list);
	immediate.stat.merge(recording.stat);

	for (size_t i = 0; i < state.cells.size(); ++i)
	{
		const auto tier = selected[i];
		if (tier == residency::Draw::hidden)
			continue;
		auto& cell = state.cells[i];
		const auto id = ohio_lod_cells[i];
		const auto& mesh = tier == residency::Draw::full ? cell.full : cell.coarse;
		if (cell.submitted != tier)
		{
			ohio_lod_log("[RSG-R4-LOD] event=submit frame=%u cell=(%d,%d) tier=%s faces=%u bytes=%u previous=%s origin=(%d,0,%d)",
				Device.dwFrame, id.x, id.z, ohio_lod_tier(tier), mesh.faces, mesh.bytes, ohio_lod_tier(cell.submitted),
				static_cast<int>(portable::detail::cell_origin(index.origin_x, id.x)),
				static_cast<int>(portable::detail::cell_origin(index.origin_z, id.z)));
			cell.submitted = tier;
		}
		if (cell.delayed_tier != residency::Draw::hidden && cell.delayed_tier != tier &&
			Device.dwFrame - cell.delay_start < ohio_lod_delay_frames)
			ohio_lod_log("[RSG-R4-LOD] event=fallback frame=%u cell=(%d,%d) tier=%s faces=%u bytes=%u pending=%s",
				Device.dwFrame, id.x, id.z, ohio_lod_tier(tier), mesh.faces, mesh.bytes, ohio_lod_tier(cell.delayed_tier));
		if (state.async)
		{
			const auto pending = state.async->pending[i];
			if (pending != residency::Draw::hidden && pending != tier && state.async->fallback_logged[i] != pending)
			{
				state.async->fallback_logged[i] = pending;
				ohio_lod_log("[RSG-R4-LOD] event=async_fallback frame=%u cell=(%d,%d) tier=%s faces=%u pending=%s",
					Device.dwFrame, id.x, id.z, ohio_lod_tier(tier), mesh.faces, ohio_lod_tier(pending));
			}
		}
		if (tier == residency::Draw::full && cell.wanted_full)
			retire_ohio_lod_mesh(cell.coarse, id, residency::Draw::proxy, "replacement_submitted");
		if (tier == residency::Draw::proxy && !cell.wanted_full)
			retire_ohio_lod_mesh(cell.full, id, residency::Draw::full, "replacement_submitted");
	}
}
catch (...)
{
	ohio_lod_log("! [RSG-R4-LOD] event=render_failed frame=%u reason=exception", Device.dwFrame);
}
