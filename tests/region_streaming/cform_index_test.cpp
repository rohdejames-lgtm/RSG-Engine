#include "../../src/xrEngine/rsg_cform_index.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <fstream>
using namespace rsg_cform_index;
static void u32(std::ostream& f, std::uint32_t n) { for(int i=0;i<4;++i) f.put(char(n>>(8*i))); }
static void u64(std::ofstream& f, std::uint64_t n) { u32(f,std::uint32_t(n)); u32(f,std::uint32_t(n>>32)); }
static void f32(std::ofstream& f,float x) { std::uint32_t n; std::memcpy(&n,&x,4); u32(f,n); }
int main(int argc,char** argv) {
    const std::string src="cform_fixture.tmp", idx="cform_index_fixture.tmp";
    { std::ofstream f(src,std::ios::binary); u32(f,4);u32(f,3);u32(f,1); for(float x:{0.f,0.f,0.f,1.f,0.f,1.f}) f32(f,x); for(float x:{0.f,0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f}) f32(f,x); u32(f,0);u32(f,1);u32(f,2);u32(f,0x12345678); }
    { std::ofstream f(idx,std::ios::binary); f.write("RSGCIX01",8);u32(f,4);u32(f,3);u32(f,1);u32(f,128);u32(f,1); f32(f,10);f32(f,2);f32(f,20);u64(f,88);u32(f,0);u32(f,1); for(float x:{0.f,0.f,0.f,1.f,0.f,1.f}) f32(f,x); }
    { Index mounted; assert(mounted.mount(idx,src)==Status::ok); const RectXZ r{10,20,11,21}; auto a=mounted.query(r,1,1); assert(a.status==Status::ok && a.candidates==1 && a.triangles.size()==1 && a.triangles[0].metadata==0x12345678 && a.triangles[0].face_id==0 && a.triangles[0].points[1].x==11 && a.triangles[0].points[0].y==2);
    assert(mounted.query(r,0,1).status==Status::candidate_limit);
    assert(mounted.query(r,1,0).status==Status::result_limit);
    assert(mounted.query({0,0,1,1},1,1).triangles.empty());
    { std::fstream f(src,std::ios::in|std::ios::out|std::ios::binary); f.seekp(72); u32(f,9); }
    assert(mounted.query(r,1,1).status==Status::invalid_format);
    }
    std::remove(src.c_str()); std::remove(idx.c_str());
    if(argc==3) { auto t=std::chrono::steady_clock::now(); Index real; if(real.mount(argv[1],argv[2])!=Status::ok) return 2; t=std::chrono::steady_clock::now(); auto x=real.query({3245,2908,3277,2940},100000,100000); std::cout<<"status="<<int(x.status)<<" candidates="<<x.candidates<<" results="<<x.triangles.size()<<" ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t).count()<<'\n'; t=std::chrono::steady_clock::now(); auto warm=real.query({3245,2908,3277,2940},100000,100000); std::cout<<"warm_ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t).count()<<'\n'; return x.status==Status::ok && warm.status==Status::ok?0:1; }
}
