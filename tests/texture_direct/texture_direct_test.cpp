// Resident RAM, private bytes and video memory of 20 skies of 24 MB, made in one of three ways, each in its own process:
//   staging  as textures wait for their first draw (r4_textures_direct 0)
//   drawn    the same after the first draw: copied to video memory, the staging one released
//   direct   made in video memory by a worker (r4_skies_when_needed, r4_textures_direct)
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

static double ms()
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct ram { double resident, committed; };
static ram ram_mb()
{
	PROCESS_MEMORY_COUNTERS_EX m = {};
	GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof(m));
	return {m.WorkingSetSize / 1048576.0, m.PrivateUsage / 1048576.0};
}

static ID3D11Device* device;
static ID3D11DeviceContext* context;
static IDXGIAdapter3* adapter;
const UINT side = 1024, skies = 20; // a sky of 24 MB

static double video_mb()
{
	DXGI_QUERY_VIDEO_MEMORY_INFO i = {};
	adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &i);
	return i.CurrentUsage / 1048576.0;
}

static ID3D11Texture2D* make(D3D11_USAGE usage, const void* data)
{
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = d.Height = side;
	d.MipLevels = 1;
	d.ArraySize = 6;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
	d.Usage = usage;
	if (usage == D3D11_USAGE_STAGING) d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	else d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA s[6] = {};
	for (auto& f : s) { f.pSysMem = data; f.SysMemPitch = side * 4; }
	ID3D11Texture2D* t = nullptr;
	if (FAILED(device->CreateTexture2D(&d, data ? s : nullptr, &t))) { printf("FAILED to create\n"); exit(1); }
	return t;
}

static void finish_gpu()
{
	D3D11_QUERY_DESC q = {D3D11_QUERY_EVENT, 0};
	ID3D11Query* e;
	device->CreateQuery(&q, &e);
	context->End(e);
	while (context->GetData(e, nullptr, 0, 0) == S_FALSE) Sleep(1);
	e->Release();
	Sleep(1000);
}

int main(int argc, char** argv)
{
	const char* mode = argc > 1 ? argv[1] : "direct";
	const bool direct = !strcmp(mode, "direct"), draw = strcmp(mode, "staging") != 0;
	if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
	{
		printf("no graphics card: nothing to test\n");
		return 0;
	}
	IDXGIDevice* dxgi;
	IDXGIAdapter* a;
	device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
	dxgi->GetAdapter(&a);
	if (FAILED(a->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&adapter))) { printf("no IDXGIAdapter3\n"); return 0; }
	double t = ms();
	for (int i = 0; i < 1000; i++) video_mb();
	if (direct)
		printf("asking for the budget: %.4f ms\n", (ms() - t) / 1000);

	std::vector<unsigned> face(side * side, 0x80402010);
	for (size_t i = 0; i < face.size(); i++) face[i] += unsigned(i * 2654435761u);

	finish_gpu();
	const ram before = ram_mb();
	const double video = video_mb();

	std::vector<ID3D11Texture2D*> made;
	double worker = 0;
	std::thread([&]
	{
		const double b = ms();
		for (UINT i = 0; i < skies; i++)
			made.push_back(make(direct ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, face.data()));
		worker = (ms() - b) / skies;
	}).join();

	double first = 0;
	for (int frame = 0; draw && frame < 100; frame++)
	{
		t = ms();
		for (ID3D11Texture2D*& x : made)
		{
			if (!frame && !direct)
			{
				ID3D11Texture2D* copy = make(D3D11_USAGE_DEFAULT, nullptr);
				context->CopyResource(copy, x);
				x->Release();
				x = copy;
			}
			ID3D11ShaderResourceView* v;
			device->CreateShaderResourceView(x, nullptr, &v);
			context->PSSetShaderResources(0, 1, &v);
			v->Release();
		}
		context->Flush();
		if (!frame)
			first = (ms() - t) / skies;
		Sleep(2);
	}
	finish_gpu();
	const ram after = ram_mb();
	printf("%-8s RAM resident %+5.0f MB, private bytes %+5.0f MB, video %+5.0f MB; worker %.1f ms each, first use on the render thread %.2f ms each\n",
		mode, after.resident - before.resident, after.committed - before.committed, video_mb() - video, worker, first);
	if (direct && after.resident - before.resident > skies * 24 / 2)
	{
		printf("FAILED: direct textures stay in RAM as well\n");
		return 1;
	}
	return 0;
}
