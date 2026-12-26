#pragma once

class CDSGraphManager;

// r2_mt_particle_vertices (DX11): workers fill the sprite vertices of the visible effects into their own
// ranges of a plain buffer while the render thread draws the opaque scene. CParticleEffect::Render() then
// copies them into the vertex stream, in the same draw order as before. With r2_particles_direct the ranges are in one
// mapped vertex buffer instead and nothing is copied.
namespace particle_vertices
{
	// Render thread, once the simulation of this frame is over. Does nothing when already started or switched off
	void start(CDSGraphManager& graph);
	bool wanted();
	// Render thread, end of the scene: no worker touches the particles afterwards
	void finish();
	// Before the device goes
	void release();
}
