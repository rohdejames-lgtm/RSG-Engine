// Runs compiled grass vertex shaders with the vertex and blade data of DetailModel.cpp and
// DetailInstances.h and compares where the vertices land with the matrices computed here.
// Wind, benders and camera are left out: their constants are 0, the matrices identity.
// Lines on stdin: name|compiled shader|old or new
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using std::string;
using std::vector;

static vector<char> load(const string& path)
{
	vector<char> out;
	if (FILE* f = fopen(path.c_str(), "rb"))
	{
		char b[65536];
		for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0;)
			out.insert(out.end(), b, b + n);
		fclose(f);
	}
	return out;
}

const int Blades = 61, Verts = 4;
static const float model[Verts][5] = {{-.2f, 0, .1f, 0, 1}, {.2f, 0, -.1f, .75f, 1}, {.1f, .9f, 0, .5f, .25f}, {0, .5f, .3f, .125f, .5f}};
struct OldVertex { float x, y, z; short u, v, t, mid; };
struct NewVertex { float x, y, z, h, u, v; };
struct Instance { float hpb[3], scale, pos[3], hemi, exdata[4]; };

static ID3D11Device* device;
static ID3D11DeviceContext* context;

static ID3D11Buffer* buffer(const void* data, UINT size, UINT bind, UINT misc = 0, UINT stride = 0)
{
	D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, misc, stride};
	D3D11_SUBRESOURCE_DATA s = {data, 0, 0};
	ID3D11Buffer* b = nullptr;
	device->CreateBuffer(&d, data ? &s : nullptr, &b);
	return b;
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
	if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device, nullptr, &context)))
	{
		printf("no Direct3D 11 device\n");
		return 2;
	}

	// The same blades for both formats
	Instance instances[Blades];
	float rows[Blades][4][4], extra[Blades][4];
	for (int n = 0; n < Blades; ++n)
	{
		const float h = n * .37f, p = .3f * sinf(n * 1.3f), b = .25f * cosf(n * .7f), scale = .4f + n * .01f;
		const float ch = cosf(h), sh = sinf(h), cp = cosf(p), sp = sinf(p), cb = cosf(b), sb = sinf(b);
		const float cc = ch * cb, cs = ch * sb, sc = sh * cb, ss = sh * sb;
		const float i[3] = {cc - sp * ss, -cp * sb, sp * cs + sc}, j[3] = {sp * sc + cs, cp * cb, ss - sp * cc}, k[3] = {-cp * sh, sp, cp * ch}; // Fmatrix::setHPB
		const float pos[3] = {n * .5f - 15, 1 + .1f * n, 20 - n * .3f};
		instances[n] = {{h, p, b}, scale, {pos[0], pos[1], pos[2]}, .6f, {0, 1, 0, 1}};
		for (int r = 0; r < 3; ++r)
		{
			const float row[4] = {i[r] * scale, j[r] * scale, k[r] * scale, pos[r]};
			memcpy(rows[n][r], row, 16);
		}
		const float light[4] = {.4f, .4f, .4f, .6f}, e[4] = {0, 1, 0, 1};
		memcpy(rows[n][3], light, 16);
		memcpy(extra[n], e, 16);
	}
	vector<OldVertex> old_vb;
	vector<NewVertex> new_vb;
	vector<unsigned short> ib;
	for (int n = 0; n < Blades; ++n)
		for (int v = 0; v < Verts; ++v)
		{
			const float* m = model[v];
			old_vb.push_back({m[0], m[1], m[2], short(m[3] * 16384), short(m[4] * 16384), short(m[1] / .9f * 16384), short(n * 4)});
			ib.push_back((unsigned short)(n * Verts + v));
			if (!n)
				new_vb.push_back({m[0], m[1], m[2], m[1] / .9f, m[3], m[4]});
		}
	ID3D11Buffer* vb[2] = {buffer(new_vb.data(), new_vb.size() * sizeof(NewVertex), D3D11_BIND_VERTEX_BUFFER),
		buffer(old_vb.data(), old_vb.size() * sizeof(OldVertex), D3D11_BIND_VERTEX_BUFFER)};
	ID3D11Buffer* index = buffer(ib.data(), ib.size() * 2, D3D11_BIND_INDEX_BUFFER);
	ID3D11Buffer* sb = buffer(instances, sizeof(instances), D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Instance));
	D3D11_SHADER_RESOURCE_VIEW_DESC vd = {};
	vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	vd.Buffer.NumElements = Blades;
	ID3D11ShaderResourceView* view = nullptr;
	device->CreateShaderResourceView(sb, &vd, &view);

	// As dwDecl and dwDeclOld in DetailModel.cpp
	const D3D11_INPUT_ELEMENT_DESC decl[2][4] = {
		{{"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16},
			{"TEXCOORD", 1, DXGI_FORMAT_R16G16B16A16_SINT, 0, 16}, {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 16}},
		{{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R16G16B16A16_SINT, 0, 12},
			{"TEXCOORD", 1, DXGI_FORMAT_R16G16B16A16_SINT, 0, 12}, {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 12}}};

	int failures = 0, count = 0;
	for (string line; std::getline(std::cin, line);)
	{
		while (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t a = line.find('|'), b = line.rfind('|');
		if (a == string::npos || a == b)
			continue;
		const string name = line.substr(0, a);
		const bool old = line.substr(b + 1) == "old";
		const vector<char> code = load(line.substr(a + 1, b - a - 1));
		++count;
		const auto fail = [&](const char* what, HRESULT hr) { printf("%s: %s 0x%08lx\n", name.c_str(), what, (unsigned long)hr); ++failures; };

		ID3D11InputLayout* layout = nullptr;
		HRESULT hr = device->CreateInputLayout(decl[old], 4, code.data(), code.size(), &layout);
		if (FAILED(hr)) { fail("no input layout", hr); continue; }
		ID3D11VertexShader* vs = nullptr;
		device->CreateVertexShader(code.data(), code.size(), nullptr, &vs);
		D3D11_SO_DECLARATION_ENTRY so[2] = {{0, "SV_Position", 0, 0, 4, 0}, {0, "TEXCOORD", 0, 0, 2, 0}};
		const UINT stride = 24;
		ID3D11GeometryShader* gs = nullptr;
		hr = device->CreateGeometryShaderWithStreamOutput(code.data(), code.size(), so, 2, &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gs);
		if (FAILED(hr)) { fail("no stream output", hr); continue; }

		context->ClearState();
		ID3D11ShaderReflection* r = nullptr;
		D3DReflect(code.data(), code.size(), IID_ID3D11ShaderReflection, reinterpret_cast<void**>(&r));
		D3D11_SHADER_DESC sd;
		r->GetDesc(&sd);
		for (UINT n = 0; n < sd.ConstantBuffers; ++n)
		{
			auto* cb = r->GetConstantBufferByIndex(n);
			D3D11_SHADER_BUFFER_DESC cd;
			cb->GetDesc(&cd);
			if (cd.Type != D3D_CT_CBUFFER)
				continue;
			vector<char> data(cd.Size, 0);
			for (UINT i = 0; i < cd.Variables; ++i)
			{
				D3D11_SHADER_VARIABLE_DESC v;
				D3D11_SHADER_TYPE_DESC t;
				cb->GetVariableByIndex(i)->GetDesc(&v);
				cb->GetVariableByIndex(i)->GetType()->GetDesc(&t);
				float* f = reinterpret_cast<float*>(&data[v.StartOffset]);
				if (t.Class == D3D_SVC_MATRIX_ROWS && !t.Elements)
					for (UINT m = 0; m < t.Rows; ++m)
						f[m * 4 + m] = 1;
				else if (!strcmp(v.Name, "consts"))
					for (int m = 0; m < 4; ++m) f[m] = 1.f / 16384;
				else if (!strcmp(v.Name, "array"))
					memcpy(f, rows, v.Size < sizeof(rows) ? v.Size : sizeof(rows));
				else if (!strcmp(v.Name, "exdata"))
					memcpy(f, extra, v.Size < sizeof(extra) ? v.Size : sizeof(extra));
			}
			D3D11_SHADER_INPUT_BIND_DESC bind;
			r->GetResourceBindingDescByName(cd.Name, &bind);
			ID3D11Buffer* c = buffer(data.data(), (cd.Size + 15) & ~15u, D3D11_BIND_CONSTANT_BUFFER);
			context->VSSetConstantBuffers(bind.BindPoint, 1, &c);
		}
		ID3D11Buffer* out = buffer(nullptr, Blades * Verts * stride, D3D11_BIND_STREAM_OUTPUT);
		const UINT vb_stride = old ? sizeof(OldVertex) : sizeof(NewVertex), zero = 0;
		context->IASetVertexBuffers(0, 1, &vb[old], &vb_stride, &zero);
		context->IASetIndexBuffer(index, DXGI_FORMAT_R16_UINT, 0);
		context->IASetInputLayout(layout);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
		context->VSSetShader(vs, nullptr, 0);
		context->GSSetShader(gs, nullptr, 0);
		if (!old)
			context->VSSetShaderResources(0, 1, &view);
		context->SOSetTargets(1, &out, &zero);
		if (old)
			context->DrawIndexed(Blades * Verts, 0, 0);
		else
			context->DrawIndexedInstanced(Verts, Blades, 0, 0, 0);
		context->ClearState();

		D3D11_BUFFER_DESC rd = {Blades * Verts * stride, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ};
		ID3D11Buffer* staging = nullptr;
		device->CreateBuffer(&rd, nullptr, &staging);
		context->CopyResource(staging, out);
		D3D11_MAPPED_SUBRESOURCE map = {};
		hr = context->Map(staging, 0, D3D11_MAP_READ, 0, &map);
		if (FAILED(hr)) { fail("no result", hr); continue; }
		float worst = 0, worst_uv = 0;
		for (int n = 0; n < Blades; ++n)
			for (int v = 0; v < Verts; ++v)
			{
				const float* f = static_cast<const float*>(map.pData) + (n * Verts + v) * 6;
				const float* m = model[v];
				for (int c = 0; c < 3; ++c)
					worst = fmaxf(worst, fabsf(f[c] - (rows[n][c][0] * m[0] + rows[n][c][1] * m[1] + rows[n][c][2] * m[2] + rows[n][c][3])));
				worst_uv = fmaxf(worst_uv, fmaxf(fabsf(f[4] - m[3]), fabsf(f[5] - m[4])));
				if (!(f[3] == 1))
					worst = 1e9f;
			}
		context->Unmap(staging, 0);
		const bool good = worst < 1e-4f && worst_uv < 1e-4f;
		failures += !good;
		printf("%-90s %s, position off by %.7f, uv by %.7f%s\n", name.c_str(), old ? "old" : "new", worst, worst_uv, good ? "" : "  WRONG");
	}
	printf("%d shaders run, %d wrong\n", count, failures);
	return failures != 0;
}
