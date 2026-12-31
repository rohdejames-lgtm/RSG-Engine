#pragma once

#include "r4_junction_vertices.h"

class CBlender_deffer_flat;

namespace rsg_r4::junction_material
{
extern D3DVERTEXELEMENT9 junction_vertex_declaration[];

inline constexpr LPCSTR junction_textures[4][2] = {
	{"detail\\detail_grnd_grass", "detail\\detail_grnd_earth"},
	{"crete\\crete_beton_4", "detail\\detail_grnd_earth"},
	{"grnd\\grnd_asphalt2", "detail\\detail_grnd_grass"},
	{"detail\\detail_grnd_earth", "detail\\detail_grnd_grass"}
};

struct JunctionFixtureMaterial
{
	ref_shader material;
	string_path dds, decoder, decoder_name, vertex_shader;
	LPCSTR texture = nullptr;
	LPCSTR vs_name = nullptr;
	LPCSTR detail = nullptr;
};

LPCSTR create_junction_material(CBlender_deffer_flat& blender, ref_shader& material, u32 slot, string_path& dds);
LPCSTR prepare_junction_fixture_material(CRender& renderer, JunctionFixtureMaterial& fixture);
LPCSTR portable_status_name(portable::Status status);
}
