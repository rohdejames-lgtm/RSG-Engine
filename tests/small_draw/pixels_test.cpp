// The rows of a mapped texture with and without a gap; the old loop beside it
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
typedef uint32_t u32; typedef uint8_t u8;
#define xr_vector std::vector
#define USE_DX11
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
struct D3D_MAPPED_TEXTURE2D { void* pData; u32 RowPitch, DepthPitch; };
#include "pixels.inc"
int main()
{
	const u32 w = 1366, h = 77; int differs = 0;
	for (u32 pitch : {w * 4, (w * 4 + 255) / 256 * 256})
	{
		const size_t bytes = size_t(pitch) * (h - 1) + w * 4; std::unique_ptr<u8[]> data(new u8[bytes]); // to the byte: the address sanitizer sees a read behind it
		for (size_t i = 0; i < bytes; ++i) data[i] = 0xEE; for (u32 y = 0; y < h; ++y) for (u32 x = 0; x < w; ++x) ((u32*)(data.get() + size_t(pitch) * y))[x] = y * w + x;
		const D3D_MAPPED_TEXTURE2D mapped = {data.get(), pitch, 0}; std::vector<u32> out; read_mapped_pixels(mapped, w, h, out, [](u32 p) { return p ^ 0xFF000000; });
		CHECK(out.size() == w * h); for (u32 i = 0; i < w * h; ++i) CHECK(out[i] == (i ^ 0xFF000000));
		for (u32 i = 0; i < w * h; ++i) if (((u32*)data.get())[i] != i) { ++differs; break; } // what the loop before read
	}
	CHECK(differs == 1); std::printf("mapped pixels: right with and without a gap between the rows, the old loop only without\n");
}
