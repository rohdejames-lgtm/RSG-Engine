// What the pose functions of IRenderable.cpp, the end of CalculateBonesThread and the capture of moving things need
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define ENGINE_API
#define PROF_EVENT(...)
#define PROF_CAT(...)
#define TRUE 1
#define FALSE 0
#define xr_vector std::vector
#define RENDER 4
#define R_R1 1
typedef uint32_t u32; typedef int BOOL; typedef std::atomic<u32> xr_atomic_u32;
struct { u32 dwTimeGlobal = 1; } Device;
static std::atomic<uint64_t> waited{0}; // microseconds that threads stood before a renderable_lock
struct xrCriticalSection
{
	std::recursive_mutex m;
	void Enter() { if (m.try_lock()) return; auto t = std::chrono::steady_clock::now(); m.lock(); waited += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count(); }
	void Leave() { m.unlock(); } BOOL TryEnter() { return m.try_lock(); }
};
struct xrCriticalSectionGuard { xrCriticalSection* c; xrCriticalSectionGuard(xrCriticalSection* s) : c(s) { c->Enter(); } ~xrCriticalSectionGuard() { c->Leave(); } };
struct xrCriticalSectionTryGuard { xrCriticalSection* c; bool owned; xrCriticalSectionTryGuard(xrCriticalSection* s) : c(s), owned(s->TryEnter()) {} bool owns_lock() const { return owned; } ~xrCriticalSectionTryGuard() { if (owned) c->Leave(); } };
struct IDSGraphManager; struct IUpdateTracksCallback {};
static int work = 0; // spins per pose
struct IKinematicsAnimated { IUpdateTracksCallback* callback = nullptr; int track_time = 0, tracks = 0; std::thread::id by; IUpdateTracksCallback* GetUpdateTracksCalback() { return callback; } void UpdateTracks(); };
struct IKinematics : IKinematicsAnimated
{
	bool moves = true; int UCalc_Time = 0, pose = 0, computed = 0, asked = 0; // plain numbers: the thread sanitizer sees a missing lock
	IKinematicsAnimated* dcast_PKinematicsAnimated() { return moves ? this : nullptr; }
	void CalculateBones(BOOL);
};
struct IRenderVisual { IKinematics* k; IKinematics* dcast_PKinematics() { return k; } };
struct IRenderable
{
	xrCriticalSection renderable_lock; struct { IRenderVisual* visual; } renderable; IRenderVisual* next = nullptr; int id = 0;
	void renderable_Render(IDSGraphManager* DM);
	void renderable_Render_safed(IDSGraphManager* DM);
#ifndef OLD
	xr_atomic_u32 pose_time{0}; void calculate_pose(bool); void renderable_Pose(bool); bool renderable_TryPose(bool); bool renderable_Posed() const;
#endif
	IRenderable* dcast_Renderable() { return this; }
};
struct ISpatialShared { IRenderable* r; IRenderable* operator->() const { return r; } };
struct SpatialSnapshot { ISpatialShared ptr; IRenderable* pRenderable; IKinematics* pKin; };
struct IDSGraphManager { std::vector<std::pair<int, int>> drawn; };
inline void IRenderable::renderable_Render(IDSGraphManager* DM) { DM->drawn.push_back({id, renderable.visual ? renderable.visual->k ? renderable.visual->k->pose : -1 : -2}); }
inline void IKinematicsAnimated::UpdateTracks() { if (track_time == int(Device.dwTimeGlobal)) return; if (callback) { ++tracks; return; } track_time = Device.dwTimeGlobal; ++tracks; by = std::this_thread::get_id(); }
inline void IKinematics::CalculateBones(BOOL) { ++asked; if (moves) UpdateTracks(); if (UCalc_Time == int(Device.dwTimeGlobal)) return; UCalc_Time = Device.dwTimeGlobal; for (volatile int i = 0; i < work; i = i + 1) {} pose = id_of(this) * 1000 + UCalc_Time; ++computed; }
template <class Body> static void xr_parallel_for(size_t a, size_t b, Body body) { std::atomic<size_t> n{a}; std::vector<std::thread> t; for (int i = 0; i < 3; ++i) t.emplace_back([&] { for (size_t x; (x = n++) < b;) body(x); }); for (size_t x; (x = n++) < b;) body(x); for (auto& x : t) x.join(); }
