#include "stdafx.h"
#pragma hdrstop

#include "SkinOnce.h"
#include "dxRenderDeviceRender.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <d3dcompiler.h>

extern int ps_r2_lamp_skin_once;
extern float ps_r2_lamp_skin_once_pays;

namespace
{
constexpr u32 PlaceBytes = sizeof(Fvector4);
constexpr u32 MaxVertices = 4 * 1024 * 1024; // 64 MB of places, bodies beyond it are drawn the old way
constexpr u32 FirstVertices = 1024 * 1024; // grows when a frame asked for more
constexpr u32 MaxJobs = 4096;
constexpr u32 MaxRows = 256 * 1024; // 4 MB of bones
constexpr u32 MaxTests = 4; // new shaders in one pass
constexpr u32 TestVertices = 16384;
constexpr u32 JobVertices = 1024; // what a body in the buffer costs besides its vertices, in vertices

// SVS::once_state
enum State : u32 { Unknown, Testing, Passed, Failed };

struct Job
{
	skin_once::Request request;
	u32 offset; // first vertex in the buffer of places
};

struct ShaderTest
{
	skin_once::Request request;
	std::atomic<bool> ready{ false }; // filled in by a recorder
	bool ran = false; // render thread
};

// Written by the render thread while no recorder runs (begin, release), read by all
ID3DVertexBuffer* places = nullptr;
u32 capacity = 0; // vertices
Job* jobs = nullptr;
bool* done = nullptr; // render thread: the job is in the buffer
u32* order = nullptr; // render thread: the jobs of a list
Fvector4* rows = nullptr;
ref_vs plain; // draws from the places
ref_declaration plain_format;
R_constant* plain_wvp = nullptr;
ID3DGeometryShader* plain_capture = nullptr; // for the test
bool plain_failed = false;
u32 stamps = 0;
u32 frame = u32(-1);
std::atomic<u32> now{ 0 };
std::atomic<bool> is_open{ false };

// Recorders
std::atomic<u32> job_count{ 0 };
std::atomic<u32> row_count{ 0 };
std::atomic<u32> vertex_count{ 0 };
std::atomic<u32> test_count{ 0 };
ShaderTest tests[MaxTests];

// The geometry shader object that writes the place a vertex shader gives out into a buffer, and draws nothing
ID3DGeometryShader* capture_of(const void* code, u32 size, ID3DShaderReflection* reflection)
{
	D3D11_SHADER_DESC desc;
	if (FAILED(reflection->GetDesc(&desc)))
		return nullptr;
	for (u32 i = 0; i < desc.OutputParameters; ++i)
	{
		D3D11_SIGNATURE_PARAMETER_DESC out;
		if (FAILED(reflection->GetOutputParameterDesc(i, &out)) || out.SystemValueType != D3D_NAME_POSITION)
			continue;
		if (out.Mask != 15 || out.Stream != 0 || !out.SemanticName)
			return nullptr;
		const D3D11_SO_DECLARATION_ENTRY entry = { 0, out.SemanticName, out.SemanticIndex, 0, 4, 0 };
		const UINT stride = PlaceBytes;
		ID3DGeometryShader* capture = nullptr;
		if (FAILED(HW.pDevice->CreateGeometryShaderWithStreamOutput(code, size, &entry, 1, &stride, 1,
			D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &capture)))
			return nullptr;
		return capture;
	}
	return nullptr;
}

bool make_plain()
{
	static const char source[] =
		"uniform float4x4 m_WVP;\n"
		"float4 main(float4 P : POSITION) : SV_Position { return mul(m_WVP, P); }\n";
	ID3DBlob* code = nullptr;
	ID3DBlob* errors = nullptr;
	// Matrices are packed as in the shaders of the game
	const HRESULT compiled = D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, "main", "vs_4_0",
		D3DCOMPILE_PACK_MATRIX_ROW_MAJOR | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
	_RELEASE(errors);
	if (FAILED(compiled) || !code)
	{
		_RELEASE(code);
		return false;
	}
	const void* const bytes = code->GetBufferPointer();
	const u32 size = u32(code->GetBufferSize());

	SVS* const vs = xr_new<SVS>();
	plain._set(vs);
	ID3DShaderReflection* reflection = nullptr;
	ID3DBlob* signature = nullptr;
	bool ok = SUCCEEDED(HW.pDevice->CreateVertexShader(bytes, size, nullptr, &vs->vs)) &&
		SUCCEEDED(D3DReflect(bytes, size, IID_PPV_ARGS(&reflection))) && reflection &&
		SUCCEEDED(D3DGetInputSignatureBlob(bytes, size, &signature)) && signature;
	if (ok)
	{
		vs->signature = DEV->_CreateInputSignature(signature);
		vs->constants.parse(reflection, RC_dest_vertex);
		for (const ref_constant& constant : vs->constants.table)
			if (!xr_strcmp(constant->name, "m_WVP"))
				plain_wvp = constant._get();
		plain_capture = capture_of(bytes, size, reflection);
		D3DVERTEXELEMENT9 elements[] =
		{
			{ 0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
			D3DDECL_END()
		};
		plain_format._set(DEV->_CreateDecl(elements));
		ok = plain_wvp && plain_capture && plain_format._get();
	}
	_RELEASE(signature);
	_RELEASE(reflection);
	_RELEASE(code);
	return ok;
}

void drop_plain()
{
	plain_format._set(nullptr);
	plain._set(nullptr);
	plain_wvp = nullptr;
	_RELEASE(plain_capture);
}

// The work of the render thread on the immediate context. It goes through RCache, which knows the constants of the
// shaders; what RCache remembers of the context is thrown away before and after
struct Pass
{
	ID3D11DeviceContext* const context = HW.get_context(CHW::IMM_CTX_ID);
	bool begun = false;
	Fmatrix world, view, project;
	CBackend::_stats stat;
	// What the context has, so that a job sets only what differs from the job before
	ID3DGeometryShader* capture = nullptr;
	ID3DVertexBuffer* buffer = nullptr;
	u32 buffer_end = 0; // bytes: where the next draw writes if no target is set again

	void geometry(ID3DGeometryShader* shader)
	{
		if (capture == shader)
			return;
		capture = shader;
		context->GSSetShader(shader, nullptr, 0);
	}

	void target(ID3DVertexBuffer* to, u32 offset)
	{
		const UINT at = offset;
		context->SOSetTargets(1, &to, &at);
		buffer = to;
		buffer_end = offset;
	}

	void no_target()
	{
		context->SOSetTargets(0, nullptr, nullptr);
		buffer = nullptr;
	}

	void begin()
	{
		if (begun)
			return;
		begun = true;
		RCache.Invalidate();
		stat = RCache.stat;
		world = RCache.xforms.m_w;
		view = RCache.xforms.m_v;
		project = RCache.xforms.m_p;
		RCache.set_xform_world(Fidentity);
		RCache.set_xform_view(Fidentity);
		RCache.set_xform_project(Fidentity);
		context->HSSetShader(nullptr, nullptr, 0);
		context->DSSetShader(nullptr, nullptr, 0);
	}

	// Runs the shader of the game over vertices of the mesh and keeps the places in target, from the byte offset on
	void skin(const skin_once::Request& request, ID3DVertexBuffer* to, u32 offset, u32 count)
	{
		RCache.set_VS(request.vs);
		RCache.set_Constants(request.constants);
		RCache.set_ca_rows(RCache.skinned_constants().bones, request.rows, request.row_count, request.rest_unused);
		RCache.set_Format(request.format);
		RCache.set_Vertices(request.vertices, request.stride);
		geometry(request.vs->once_capture);
		// A draw writes behind the draw before it: a new target only for another place
		if (buffer != to || buffer_end != offset)
			target(to, offset);
		RCache.Render(D3DPT_POINTLIST, 0, count);
		buffer_end += count * PlaceBytes;
	}

	void end()
	{
		if (!begun)
			return;
		no_target();
		geometry(nullptr);
		RCache.set_Constants((R_constant_table*)nullptr);
		RCache.set_xform_world(world);
		RCache.set_xform_view(view);
		RCache.set_xform_project(project);
		RCache.stat = stat;
		RCache.Invalidate();
	}
};

ID3DVertexBuffer* make_buffer(u32 bytes, bool staging, const void* filled)
{
	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = bytes;
	desc.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
	desc.BindFlags = staging ? 0 : D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_STREAM_OUTPUT;
	desc.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
	D3D11_SUBRESOURCE_DATA data = {};
	data.pSysMem = filled;
	ID3DVertexBuffer* buffer = nullptr;
	if (FAILED(HW.pDevice->CreateBuffer(&desc, filled ? &data : nullptr, &buffer)))
		return nullptr;
	return buffer;
}

bool finite(const Fvector4& v)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}

// The test of a vertex shader of the game, with a mesh and the bones of a body that is drawn now. For two sets of
// matrices its own places must be the same as those made from what it gives out with identity. A shader that adds
// to its place or limits it after the matrix fails. worst: the largest difference, in parts of the allowed one
bool test(Pass& pass, const skin_once::Request& request, float& worst)
{
	const u32 count = _min(request.count, TestVertices);
	const u32 bytes = count * PlaceBytes;
	// Not a number everywhere: what the shaders do not write is found
	xr_vector<u32> empty(count * 4 * 4, u32(-1));
	ID3DVertexBuffer* kept = make_buffer(bytes, false, empty.data());
	ID3DVertexBuffer* drawn = make_buffer(bytes * 4, false, empty.data());
	ID3DVertexBuffer* copy = make_buffer(bytes * 5, true, nullptr);
	bool ok = kept && drawn && copy;
	if (ok)
	{
		Fmatrix world[2], view[2], project[2];
		world[0].rotateY(0.7f);
		world[0].translate_over(0.4f, -0.3f, 0.2f);
		view[0].setHPB(-0.5f, 0.2f, 0.1f);
		view[0].translate_over(0.1f, -0.8f, 0.9f);
		project[0].build_projection(deg2rad(60.f), 1.3f, 0.2f, 80.f);
		world[1].scale(1.3f, 0.8f, 1.1f);
		world[1].translate_over(-0.5f, 0.2f, 0.3f);
		view[1].setHPB(1.1f, -0.4f, 0.3f);
		view[1].translate_over(-0.6f, 0.5f, -0.2f);
		project[1].build_projection_ortho(3.f, 2.f, -1.f, 4.f);
		float largest[2] = {};

		pass.begin();
		pass.skin(request, kept, 0, count);
		for (u32 set = 0; set < 2; ++set)
		{
			RCache.set_xform_world(world[set]);
			RCache.set_xform_view(view[set]);
			RCache.set_xform_project(project[set]);
			const Fmatrix all = RCache.xforms.m_wvp;
			for (u32 i = 0; i < 4; ++i)
				for (u32 j = 0; j < 4; ++j)
					largest[set] = _max(largest[set], _abs(all.m[i][j]));
			// The shader of the game
			pass.skin(request, drawn, set * 2 * bytes, count);
			// The same from the kept places
			pass.target(drawn, (set * 2 + 1) * bytes);
			RCache.set_VS(plain._get());
			RCache.set_Constants(&plain->constants);
			RCache.set_c(plain_wvp, all);
			RCache.set_Format(plain_format._get());
			RCache.set_Vertices(kept, PlaceBytes);
			pass.geometry(plain_capture);
			RCache.Render(D3DPT_POINTLIST, 0, count);
			pass.buffer_end += bytes;
		}
		RCache.set_xform_world(Fidentity);
		RCache.set_xform_view(Fidentity);
		RCache.set_xform_project(Fidentity);
		pass.no_target();
		RCache.set_Vertices(nullptr, 0);

		const D3D11_BOX all = { 0, 0, 0, bytes, 1, 1 };
		pass.context->CopySubresourceRegion(copy, 0, 0, 0, 0, kept, 0, &all);
		pass.context->CopySubresourceRegion(copy, 0, bytes, 0, 0, drawn, 0, nullptr);
		D3D11_MAPPED_SUBRESOURCE mapped;
		ok = SUCCEEDED(pass.context->Map(copy, 0, D3D11_MAP_READ, 0, &mapped));
		if (ok)
		{
			const Fvector4* const from = (const Fvector4*)mapped.pData;
			for (u32 set = 0; set < 2 && ok; ++set)
			{
				const Fvector4* const game = from + count * (1 + set * 2);
				const Fvector4* const mine = game + count;
				for (u32 i = 0; i < count; ++i)
				{
					const Fvector4& a = from[i];
					if (!finite(a) || !finite(game[i]) || !finite(mine[i]))
					{
						ok = false;
						break;
					}
					const float allowed = 3e-6f * (1.f + (_abs(a.x) + _abs(a.y) + _abs(a.z) + _abs(a.w)) * largest[set]);
					const float off = _max(_max(_abs(game[i].x - mine[i].x), _abs(game[i].y - mine[i].y)),
						_max(_abs(game[i].z - mine[i].z), _abs(game[i].w - mine[i].w)));
					worst = _max(worst, off / allowed);
				}
			}
			pass.context->Unmap(copy, 0);
			ok = ok && worst <= 1.f;
		}
	}
	_RELEASE(kept);
	_RELEASE(drawn);
	_RELEASE(copy);
	return ok;
}

void run_tests(Pass& pass)
{
	const u32 count = _min(test_count.load(std::memory_order_acquire), MaxTests);
	for (u32 i = 0; i < count; ++i)
	{
		ShaderTest& entry = tests[i];
		if (entry.ran || !entry.ready.load(std::memory_order_acquire))
			continue;
		entry.ran = true;
		float worst = 0.f;
		const bool ok = plain_capture && test(pass, entry.request, worst);
		entry.request.vs->once_state.store(ok ? Passed : Failed, std::memory_order_release);
		Msg("* r2_lamp_skin_once: vertex shader %s %s the test (%.2f of the allowed difference)",
			entry.request.vs->cName.c_str(), ok ? "passed" : "failed", worst);
	}
}
}

ID3DGeometryShader* skin_once::make_capture(const void* code, u32 size, ID3DShaderReflection* reflection,
                                            const R_constant_table& constants)
{
	// Only what begin() of a pass sets to identity, and the bones. Anything else may differ from lamp to lamp
	static const char* const matrices[] = { "m_W", "m_invW", "m_V", "m_P", "m_WV", "m_VP", "m_WVP" };
	bool bones = false;
	const char* other = nullptr;
	for (const ref_constant& constant : constants.table)
	{
		// The shaders of the game declare much that they never read
		if (!constant->used)
			continue;
		const char* const name = constant->name.c_str();
		if (!name)
			return nullptr;
		if (!xr_strcmp(name, "sbones_array"))
		{
			bones = true;
			continue;
		}
		bool known = false;
		for (const char* const matrix : matrices)
			known = known || !xr_strcmp(name, matrix);
		if (!known || constant->type != RC_float)
			other = name;
	}
	if (bones && other)
	{
		Msg("* r2_lamp_skin_once: a shadow shader for bodies reads %s and keeps the old way", other);
		return nullptr;
	}
	return bones ? capture_of(code, size, reflection) : nullptr;
}

skin_once::Mode skin_once::mode(SVS* vs)
{
	if (!vs->once_capture || !is_open.load(std::memory_order_relaxed))
		return Off;
	switch (vs->once_state.load(std::memory_order_acquire))
	{
	// Also when the buffer is full: the bodies go on counting what the lamps ask of them
	case Passed: return Draw;
	case Unknown: return Test;
	default: return Off;
	}
}

u32 skin_once::stamp()
{
	return now.load(std::memory_order_relaxed);
}

SVS* skin_once::shader()
{
	return plain._get();
}

bool skin_once::pays(u32 asked, u32 count)
{
	// The lamps skin asked vertices the old way. From the buffer they still take them through a small shader, about
	// a quarter of that work, and count vertices are skinned and written for the buffer
	const float times = ps_r2_lamp_skin_once_pays;
	return times <= 0.f || float(asked) >= times * float(count) + float(JobVertices);
}

u32 skin_once::add(const Request& request, u32& offset)
{
	if (request.vs->once_state.load(std::memory_order_acquire) != Passed || !request.count)
		return NoJob;
	const u32 first_row = row_count.fetch_add(request.row_count, std::memory_order_relaxed);
	const u32 first = vertex_count.fetch_add(request.count, std::memory_order_relaxed);
	const u32 id = first_row + request.row_count <= MaxRows && first + request.count <= capacity
		? job_count.fetch_add(1, std::memory_order_relaxed) : MaxJobs;
	// No room: the old way; begin() makes the buffer larger if that helps
	if (id >= MaxJobs)
		return NoJob;
	Job& job = jobs[id];
	job.request = request;
	job.request.rows = rows + first_row;
	CopyMemory(rows + first_row, request.rows, request.row_count * sizeof(Fvector4));
	job.offset = offset = first;
	return id;
}

u32 skin_once::add_test(const Request& request)
{
	u32 unknown = Unknown;
	if (!request.count || !request.vs->once_state.compare_exchange_strong(unknown, Testing, std::memory_order_acq_rel))
		return NoJob;
	const u32 id = test_count.fetch_add(1, std::memory_order_acq_rel);
	const u32 first_row = id < MaxTests ? row_count.fetch_add(request.row_count, std::memory_order_relaxed) : MaxRows;
	if (id >= MaxTests || first_row + request.row_count > MaxRows)
	{
		// Another frame
		request.vs->once_state.store(Unknown, std::memory_order_release);
		return NoJob;
	}
	ShaderTest& entry = tests[id];
	entry.request = request;
	entry.request.rows = rows + first_row;
	CopyMemory(rows + first_row, request.rows, request.row_count * sizeof(Fvector4));
	entry.ready.store(true, std::memory_order_release);
	return id;
}

void skin_once::draw(CBackend& cmd_list, u32 job, u32 offset, ID3DIndexBuffer* indices, u32 vertices, u32 first_index,
                     u32 triangles)
{
	// Nothing is sent where the draw before was of this kind too
	cmd_list.set_VS(plain._get());
	cmd_list.set_Constants(&plain->constants);
	cmd_list.set_PS(nullptr);
	cmd_list.set_c(plain_wvp, cmd_list.xforms.m_wvp);
	cmd_list.set_Format(plain_format._get());
	cmd_list.set_Vertices(places, PlaceBytes);
	cmd_list.set_Indices(indices);
	cmd_list.Render(D3DPT_TRIANGLELIST, offset, 0, vertices, first_index, triangles);
	// For the render thread: skin this body before the list is played
	if (cmd_list.once_bodies.empty() || cmd_list.once_bodies.back() != job)
		cmd_list.once_bodies.push_back(job);
}

void skin_once::begin()
{
	if (!ps_r2_lamp_skin_once)
	{
		if (jobs || places || plain._get())
			release();
		return;
	}
	// Another pass of the same frame: what is in the buffer stays good
	if (frame == Device.dwFrame)
		return;
	frame = Device.dwFrame;
	is_open.store(false, std::memory_order_relaxed);

	const u32 wanted = vertex_count.load(std::memory_order_relaxed); // by the frame before
	job_count.store(0, std::memory_order_relaxed);
	row_count.store(0, std::memory_order_relaxed);
	vertex_count.store(0, std::memory_order_relaxed);
	test_count.store(0, std::memory_order_relaxed);
	for (ShaderTest& entry : tests)
	{
		entry.ready.store(false, std::memory_order_relaxed);
		entry.ran = false;
	}
	if (!++stamps)
		++stamps;
	now.store(stamps, std::memory_order_relaxed);

	if (plain_failed)
		return;
	if (!plain._get() && !make_plain())
	{
		drop_plain();
		plain_failed = true;
		Msg("! r2_lamp_skin_once: no shader, bodies are drawn the old way");
		return;
	}
	if (!jobs)
	{
		jobs = xr_alloc<Job>(MaxJobs);
		done = xr_alloc<bool>(MaxJobs);
		order = xr_alloc<u32>(MaxJobs);
		rows = xr_alloc<Fvector4>(MaxRows);
	}
	ZeroMemory(done, MaxJobs * sizeof(bool));

	u32 size = capacity;
	if (!places)
		size = FirstVertices;
	else if (wanted > capacity && capacity < MaxVertices)
		size = _min(MaxVertices, _max(capacity * 2, wanted + wanted / 2));
	if (size != capacity)
	{
		_RELEASE(places);
		capacity = 0;
		places = make_buffer(size * PlaceBytes, false, nullptr);
		if (!places)
			return;
		capacity = size;
	}
	is_open.store(true, std::memory_order_release);
}

void skin_once::prepare(const xr_vector<u32>& bodies)
{
	if (!is_open.load(std::memory_order_relaxed))
		return;
	Pass pass;
	if (test_count.load(std::memory_order_acquire))
		run_tests(pass);
	u32 count = 0;
	for (const u32 id : bodies)
	{
		if (id >= MaxJobs || done[id])
			continue;
		done[id] = true;
		order[count++] = id;
	}
	// By shader, then as they lie in the buffer: bodies one behind the other are written without a new target
	std::sort(order, order + count, [](u32 a, u32 b)
	{
		const Job& x = jobs[a];
		const Job& y = jobs[b];
		return x.request.vs != y.request.vs ? std::less<SVS*>()(x.request.vs, y.request.vs) : x.offset < y.offset;
	});
	for (u32 i = 0; i < count; ++i)
	{
		const Job& job = jobs[order[i]];
		pass.begin();
		pass.skin(job.request, places, job.offset * PlaceBytes, job.request.count);
	}
	pass.end();
}

void skin_once::end()
{
	// A test that no list came after is asked for again in another frame
	const u32 count = _min(test_count.load(std::memory_order_acquire), MaxTests);
	for (u32 i = 0; i < count; ++i)
	{
		ShaderTest& entry = tests[i];
		if (!entry.ran && entry.ready.load(std::memory_order_acquire))
			entry.request.vs->once_state.store(Unknown, std::memory_order_release);
		entry.ready.store(false, std::memory_order_relaxed);
		entry.ran = false;
	}
	test_count.store(0, std::memory_order_relaxed);
}

void skin_once::release()
{
	is_open.store(false, std::memory_order_relaxed);
	_RELEASE(places);
	capacity = 0;
	drop_plain();
	plain_failed = false;
	xr_free(jobs);
	xr_free(done);
	xr_free(order);
	xr_free(rows);
	frame = u32(-1);
	vertex_count.store(0, std::memory_order_relaxed);
	test_count.store(0, std::memory_order_relaxed);
}
