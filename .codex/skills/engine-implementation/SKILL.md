---
name: engine-implementation
description: Plan, implement, or review game engine systems and infrastructure, including runtime architecture, resources, simulation, rendering, audio, physics, animation, concurrency, and development tools.
---

# Engine Implementation

Use this skill for engine-level changes: systems that provide reusable runtime or authoring capabilities to games, rather than one game's specific mechanics. Adapt every recommendation to the repository's existing architecture, target platforms, performance budget, and user request.

## Approach

- Start by tracing the existing system boundary and its callers. Identify ownership of state and resources, update order, threading assumptions, serialization or asset formats, and public interfaces before changing code.
- Define the observable behavior and constraints first: frame-time or memory budget, determinism, supported platforms, failure behavior, and compatibility requirements. Avoid introducing abstractions or generality that the feature does not need.
- Keep engine services explicit. Make dependencies, lifetime, initialization, shutdown, and error paths understandable; avoid hidden global state and ambiguous ownership.
- Treat the frame loop as a real-time system. Keep per-frame work bounded, separate variable-time presentation from simulation where appropriate, and account for synchronization, stalls, and work that can accumulate across frames.
- For data-heavy paths, consider cache locality, allocation patterns, memory layout, and access frequency alongside code structure. Measure before optimizing, and preserve correctness when changing layouts or scheduling.
- Make concurrency ownership and synchronization clear. Prefer simple, well-defined handoff of data between threads; avoid shared mutable state unless its coordination is explicit and justified.
- Treat assets and runtime resources as a pipeline: define how they are discovered, loaded, validated, cached, referenced, released, and reported when missing or malformed.
- Build observability into difficult systems. Use diagnostics, debug views, assertions, profiling hooks, or logs that help explain failures without overwhelming normal operation.
- Implement engine subsystems behind the project's established interfaces. Rendering, lighting, animation, collision and physics, audio, input, and gameplay frameworks have different constraints; do not force them into one generic pattern.
- Consider tooling and iteration time part of the design. Prefer workflows that expose useful state and make common authoring or debugging tasks repeatable.

## Workflow

1. Read the relevant code, documentation, build configuration, and local `AGENTS.md` instructions. Find the system's entry points and existing conventions.
2. Write down the smallest behavior change, its invariants, and the affected interfaces or data formats.
3. Choose a design that fits the current engine and target constraints. Explain tradeoffs when they materially affect performance, determinism, memory, or compatibility.
4. Implement the narrow change, handling lifecycle and error paths as carefully as the success path.
5. Review call sites and adjacent systems for integration issues. Use static inspection and the verification steps permitted by repository instructions; do not run builds or tests when local instructions prohibit them.
6. Report what changed, how it was checked, and any remaining measured or unverified risks.

## Source basis

This skill distills implementation themes from Jason Gregory, *Game Engine Architecture*, 4th edition, Volumes I and II. Relevant coverage includes software engineering, concurrency, math, support systems, resources and files, real-time simulation, input and debugging tools, rendering and lighting, animation, collision and rigid-body dynamics, audio, and gameplay systems. These are guiding concepts, not requirements to reproduce a particular commercial engine.
