#include "../../src/xrEngine/rsg_cform_index.h"
#include <cassert>
#include <cstdio>
#include <fstream>
using namespace rsg_cform_index;
void u32(std::ostream& f, std::uint32_t n) { for(int i=0;i<4;++i) f.put(char(n>>(8*i))); }
void u64(std::ostream& f, std::uint64_t n) { u32(f,std::uint32_t(n)); u32(f,std::uint32_t(n>>32)); }
void f32(std::ostream& f,float x) { std::uint32_t n; std::memcpy(&n,&x,4); u32(f,n); }
int main() {
  const char* source="spatial_cform_fixture.tmp"; const char* index="spatial_index_fixture.tmp";
  { std::ofstream f(source,std::ios::binary); u32(f,4);u32(f,3);u32(f,1); for(float v:{0.f,0.f,0.f,1.f,0.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f}) f32(f,v); u32(f,0);u32(f,1);u32(f,2);u32(f,0x12345678); }
  { std::ofstream f(index,std::ios::binary); f.write("RSGCIS01",8); for(auto v:{4u,3u,1u,32u,2u,1u,0u,0u})u32(f,v); for(float v:{10.f,2.f,20.f}) f32(f,v);u64(f,88);u64(f,2);u32(f,1);u64(f,0);u32(f,1);u64(f,1);u32(f,1);u32(f,0);u32(f,0);u32(f,0);for(float v:{0.f,0.f,1.f,1.f})f32(f,v); }
  { Index reader; assert(reader.mount_spatial(index,source)==Status::ok); auto hit=reader.query({10,20,11,21},1,1); assert(hit.status==Status::ok && hit.candidates==1 && hit.triangles.size()==1 && hit.triangles[0].metadata==0x12345678 && hit.triangles[0].points[0].y==2); assert(reader.query({10,20,11,21},0,1).status==Status::candidate_limit); assert(reader.query({10,20,11,21},1,0).status==Status::result_limit); assert(reader.query({110,120,111,121},1,1).triangles.empty()); }
  {
    Index reader;
    assert(!reader.set_world_translation({-40, -5, 30}));
    assert(reader.mount_spatial(index, source) == Status::ok);
    assert(reader.vertex_count() == 3 && reader.face_count() == 1);
    assert(reader.set_world_translation({-40, -5, 30}));
    assert(!reader.set_world_translation({100000, 0, 0}));
    const auto moved = reader.query({-40, 30, -39, 31}, 1, 1);
    assert(moved.status == Status::ok && moved.triangles.size() == 1);
    assert(moved.triangles[0].points[0].x == -40 && moved.triangles[0].points[0].y == -5);
    assert(reader.query({10, 20, 11, 21}, 1, 1).triangles.empty());
  }
  { std::fstream f(index,std::ios::binary|std::ios::in|std::ios::out); f.seekp(80); u32(f,0); }
  { Index reader; assert(reader.mount_spatial(index,source)==Status::ok); auto hit=reader.query({10,20,11,21},1,1); assert(hit.status==Status::ok && hit.candidates==1 && hit.triangles.size()==1); }
  { std::fstream f(index,std::ios::binary|std::ios::in|std::ios::out); f.seekp(72); u64(f,99); }
  { Index reader; assert(reader.mount_spatial(index,source)==Status::invalid_format); }
  std::remove(source);std::remove(index);
}
