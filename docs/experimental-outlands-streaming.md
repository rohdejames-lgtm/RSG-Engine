# RSG Engine 2.0.18 Experimental

Windows x64, DirectX 11, AVX. Based on the RSG Engine 1.8.8 release source.

## Added

- An opt-in R4 geometry cache for the original Outlands Works level. It
  defers 38 original vertex buffers used exclusively by ordinary static
  visuals, loads the original data when it is first drawn, and retires
  buffers after 45 idle frames. The selected buffers total 78.4 MiB.
- A separate playable Outlands junction fixture with per-tile collision
  acceleration and GPU buffers. The fixture uses clipped terrain from
  Airfield, Burnt Flats, River Valley, and Great Lake and a walkable
  connector. Its world data must be provided separately.
- Terrain LOD and Low, Default, and High chunk-distance presets in the
  experimental terrain preview. F5 lowers the setting and F6 raises it.
- A test-only walking script that drives the normal actor input, takes
  waypoints, records movement, and stops on failure or cancellation.

## Fixed

- Zones with missing, empty, or unresolved idle-light animations disable
  that light. This guards the campfire update that crashed the first
  Works test in an isolated profile with incomplete loose game assets.

## Verified gameplay

- **2.0.18, original Works, RTX 3080 Ti.** The actor walked 212.675 m
  through all eight waypoints in 80.518 seconds. R4 published 54 vertex
  buffers and retired 54 during the route, with no game loading
  transition or streaming failure. Cold synchronous uploads took
  1.336–18.344 ms per buffer and can cause frame-time spikes.
- **2.0.16, playable four-region junction fixture, RTX 3080 Ti.** The
  game actor walked 124.188 m through eight waypoints across the four
  corners. Collision and rendering recorded seven publications and six
  retirements each, with zero loading transitions during the walk.
  The fixture implementation remains in 2.0.18.

The Works test covers a subset of render geometry in one original
region. Its collision and other assets use the existing game loading
path. Predictive prefetch, seamless gameplay across the full four-region
world, and the 17-region world remain unverified.

## Use in a test installation

Use an isolated, compatible Anomaly or GAMMA installation with the
existing RSG runtime dependencies. The experimental ZIP contains the
tested DX11-AVX executable rather than an installer. It requires a
separate game and Outlands installation.

For the optional Works experiment, copy
`tests/region_streaming/fixtures/wm04_works/rsg_original_vb.ltx` to the test
installation's appdata directory. ZIP downloads include the same manifest and test scripts in "support/". Launch the DX11-AVX binary with
`-rsg_outlands_junction` and load a Works save. The test mode requires the
RTX 3080 Ti selected by the game. The log should report
`[RSG-ORIGINAL] event=enabled level=wm04_works`. The supplied manifest is
for the tested Works compilation and the engine checks ownership and
buffer layouts before deferring them. Use the regular launch for
ordinary gameplay and keep the stable executable available.

For automation, see `tools/rsg_outlands_physics_walk.script` and
`tools/Invoke-OutlandsWalk.ps1`. The script belongs in an isolated
game's `gamedata/scripts` directory. The PowerShell controller expects a
named test profile directory beside `tools`, with an `appdata/play`
directory and the game launched from that profile directory.

The Windows executable reports PE version `2.0.18.0`.
SHA-256 `D96FF709F9279A74EFA0A8BE7DD1481D9794083F40D108C1D89F2E0BEBF13EE1`.
