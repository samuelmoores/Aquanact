---
name: game-programming
description: Implement or review game-specific behavior and gameplay features, including game loops, 2D or 3D movement, cameras, input, collision, physics, AI, UI, scripting, and networking.
---

# Game Programming

Use this skill for gameplay code and player-facing game behavior. Follow the project's engine and framework conventions, and adapt algorithms to the game's genre, scale, controls, performance needs, and multiplayer model.

## Approach

- Translate the feature into concrete game behavior: what the player or world observes, which state changes, when it changes, and what edge cases matter.
- Trace the update flow before coding. Keep input interpretation, simulation, and presentation understandable and coordinated with the existing game loop.
- Make time and coordinate spaces explicit. Use the project's conventions for units, axes, handedness, transforms, and elapsed time; avoid frame-rate-dependent motion and ambiguous conversions.
- Choose the simplest algorithm that meets gameplay and scale requirements. State machines, geometric tests, collision checks, pathfinding, or planning should be sized to the feature rather than generalized prematurely.
- Keep related game state coherent. Make object identity, ownership, lifetime, and transitions clear, especially when entities are spawned, removed, pooled, or loaded from data.
- Handle player input as intent mapped into actions. Account for multiple devices, edge-triggered versus continuous input, input latency, and remapping where the existing project supports them.
- Treat graphics, cameras, audio, physics, and UI as connected parts of the experience. Define what data each consumes and avoid letting presentation code silently own gameplay rules.
- For AI, distinguish decision logic from movement and world queries. Make behavior transitions and failure cases inspectable; use deterministic or reproducible choices when debugging or networking requires them.
- For data-driven or scripted behavior, validate input and provide useful errors. Keep serialized formats and script interfaces aligned with project conventions and compatibility needs.
- For networked features, decide which side owns authoritative state and which events or state changes must be synchronized. Account for latency and invalid or stale input; do not assume local execution is equivalent to multiplayer behavior.
- Verify behavior with focused scenarios that reflect actual gameplay, including boundaries and transitions, not only the ideal path. Follow repository instructions about whether automated checks may be run.

## Workflow

1. Inspect the game objects, systems, update callbacks, data formats, and tests or examples around the feature.
2. Describe the player-visible behavior and identify state, timing, coordinate, and lifecycle invariants.
3. Select an algorithm and data representation appropriate to the expected number of objects, world size, and interaction frequency.
4. Implement the behavior in the established extension points, keeping game rules separate from rendering or device-specific code when the architecture supports it.
5. Review edge cases such as zero or large time steps, object removal, invalid content, blocked movement, state transitions, and network delay if relevant.
6. Check the result using permitted static or runtime verification and summarize what was verified.

## Source basis

This skill distills platform-agnostic topics from Sanjay Madhav, *Game Programming Algorithms and Techniques: A Platform-Agnostic Approach*: game loops and game objects; 2D and 3D graphics and math; input; sound; physics; cameras; AI; user interfaces; scripting and data formats; networking; and sample game architecture. Apply those concepts in the project's own language and framework rather than copying a book's sample structure.
