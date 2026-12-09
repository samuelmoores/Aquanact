# Boot Optimization Updates

## 2026-12-09

### Findings

- The latest inspected boot log showed model construction taking 2.09 seconds
  for `kyle.fbx` and 3.27 seconds for `bedroom_secondwall.fbx`.
- That log stopped after `registering scene with physics world`; no scene
  registration completion line was present. Physics registration is the next
  area to measure before choosing an optimization.

### Recommended optimization order

1. Measure physics scene registration by entity and collider. If collider
   generation is slow, simplify or bake static collision data and defer work
   for inactive scenes.
2. Add a versioned asset cache for processed mesh, skeleton, animation, and
   material data so later launches can skip repeated Assimp import work.
3. Defer materializing scenes that are not active or currently needed by the
   editor.
4. Share shader programs, textures, and repeated model resources instead of
   loading identical resources for each entity.
5. Move CPU-side asset preparation to worker threads and batch GPU uploads on
   the graphics thread.

### Implemented

- `PhysicsWorld::RegisterScene` now logs scene totals, per-entity registration
  duration, mesh geometry counts, and collider counts.
- `PhysicsWorld::Add(Entity&)` logs entity collider totals and duration.
- `PhysicsWorld::BuildSubmeshCollider` logs each collider's entity, submesh,
  shape, vertex/index counts, convex output counts, and build duration. These
  detailed physics entries are enabled only while registering a scene, so
  normal gameplay updates do not add boot-log noise.
- Profiler entries also refresh the on-screen startup log at a capped rate.
- The project-loading overlay is now a scrollable profiler history. It displays
  elapsed time between events plus explicit durations for file reading, parsing,
  scene materialization, model import, mesh processing, texture/GPU setup, and
  physics collider registration.

### Verification

- `git diff --check` passed.
- No build or automated tests were run, per workspace instructions.
