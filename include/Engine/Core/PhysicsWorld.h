#pragma once

#include "Engine/Core/PhysicsCollider.h"
#include "Engine/Core/Physics.h"

#include <cstddef>
#include <optional>
#include <vector>

class Scene;
class LevelCollider;

class PhysicsWorld final
{
public:
	static PhysicsWorld& Instance();

	// Rebuilds the collision representation for one active scene. Existing
	// records are cleared first, then each scene entity is passed to Add(),
	// which registers each enabled submesh with usable mesh geometry.
	void RegisterScene(const Scene& scene);

	// Finds the first active ordinary collider record associated with an entity.
	ColliderHandle Find(const Entity& entity) const;
	// Picks the entity's current authored collision shapes along a unit ray.
	// A ray that starts inside a collider hits at distance zero.
	std::optional<float> RaycastEntity(Entity& entity, const glm::vec3& origin,
		const glm::vec3& direction, float maxDistance) const;
	// Finds the highest point on a convex entity's authored surface below the
	// supplied horizontal coordinate, with convex physics planes as fallback.
	bool FindConvexSurfacePoint(const Entity& entity, const glm::vec2& horizontal,
		glm::vec3& point) const;

	// Sweeps a moving collider through the cached world representation and
	// returns the earliest collision found against enabled collider records.
	// The caller supplies the moving shape's current bounds and movement; this
	// method only discovers a hit and does not move entities or resolve sliding.
	// When supplied, hitEntity receives the owner of the earliest hit collider.
	Physics::SweepCollision Sweep(
		ColliderHandle movingCollider,
		const glm::vec3& minBounds,
		const glm::vec3& maxBounds,
		const glm::vec3& movement,
		Entity** hitEntity = nullptr,
		const PhysicsCollider** hitCollider = nullptr) const;
	// Sweeps all enabled submesh colliders owned by an entity. offset is the
	// accumulated movement used during iterative slide resolution.
	Physics::SweepCollision SweepEntity(
		const Entity& movingEntity,
		const glm::vec3& movement,
		const glm::vec3& offset = glm::vec3(0.0f),
		Entity** hitEntity = nullptr,
		const PhysicsCollider** hitCollider = nullptr) const;

	// Sweeps the camera's sphere through registered colliders without moving it.
	// This is a continuous movement query: it finds whether the camera hits an
	// obstacle while moving and returns the earliest contact details.
	// Entities marked IgnoreCameraCollision() and the optional ignored entity are
	// excluded; an optional hitEntity receives the nearest blocking owner.
	Physics::SweepCollision SweepCamera(
		const glm::vec3& position,
		float radius,
		const glm::vec3& movement,
		Entity** hitEntity = nullptr,
		const Entity* ignoredEntity = nullptr) const;
	// Runs the same shape-aware camera sweep against one entity. This is used to
	// find the physical surface of the followed target before sweeping the boom.
	Physics::SweepCollision SweepCameraAgainst(
		const glm::vec3& position,
		float radius,
		const glm::vec3& movement,
		const Entity& entity) const;

	// Tests whether the camera sphere overlaps any registered collider at one
	// position, using the same camera-ignore filter as SweepCamera.
	// Unlike SweepCamera, this is an instantaneous position query with no
	// movement or collision time; it is used to validate safe camera positions.
	bool OverlapsCamera(
		const glm::vec3& position,
		float radius,
		const Entity* ignoredEntity = nullptr) const;
	std::vector<Entity*> QuerySphere(const glm::vec3& center, float radius, const Entity* ignoredEntity = nullptr) const;
	// Returns unique entities whose ordinary collision volume overlaps an attack
	// hitbox. Attack hitboxes themselves are deliberately excluded as targets.
	std::vector<Entity*> QueryHitbox(ColliderHandle hitbox, const Entity* ignoredEntity = nullptr) const;
	// Tests the segment from cameraPosition to targetPosition against each
	// blocker's box, capsule, or convex shape. The target itself and non-blocking
	// entities are ignored; true means no other collider obscures the target.
	bool HasCameraLineOfSight(
		const glm::vec3& cameraPosition,
		const glm::vec3& targetPosition,
		const Entity* target) const;

	// Adds one collider record for every enabled submesh. The returned handle is
	// the first record, or InvalidColliderHandle when none can be registered.
	ColliderHandle Add(Entity& entity);
	ColliderHandle AddHitbox(Entity& entity, PhysicsColliderShape shape,
		const glm::vec3& center, const glm::vec3& halfExtents);
	void RemoveHitbox(ColliderHandle handle, Entity& entity);
	bool UpdateHitbox(ColliderHandle handle, Entity& entity, PhysicsColliderShape shape,
		const glm::vec3& center, const glm::vec3& halfExtents);
	ColliderHandle Add(LevelCollider& collider);
	void Update(LevelCollider& collider);
	void Remove(LevelCollider& collider);
	void Remove(Entity& entity);

	void Remove(ColliderHandle handle);
	// Refreshes an entity's cached collider state when it has moved or changed
	// shape. This overload keeps callers from managing temporary handles.
	void Update(Entity& entity);
	void SimulateRigidBody(Entity& entity, float dt);

	// Refreshes the entity's cached bounds and shape without changing its handle.
	// Invalid or no-longer-collidable entities are disabled in world storage.
	void Update(ColliderHandle handle);

	void Clear();

	const std::vector<PhysicsCollider>& Colliders() const;

private:
	PhysicsWorld() = default;

	PhysicsWorld(const PhysicsWorld&) = delete;
	PhysicsWorld& operator=(const PhysicsWorld&) = delete;

	// Builds one collider record from a submesh's local bounds and settings.
	PhysicsCollider BuildSubmeshCollider(const Entity& entity, int submeshIndex) const;

	std::vector<PhysicsCollider> m_colliders;
};
