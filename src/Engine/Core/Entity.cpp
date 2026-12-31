#include "Engine/Core/Entity.h"

#include "Engine/Core/CutsceneAnimator.h"

#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/EntityMedia.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/ModelImporter.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#undef GLM_ENABLE_EXPERIMENTAL
#include <utility>
#include <limits>
#include <filesystem>
#include <mutex>
#include <unordered_set>

namespace
{
	unsigned int g_nextEntityId = 1;

	glm::vec3 SanitizeColliderOffset(glm::vec3 offset)
	{
		for (int axis = 0; axis < 3; ++axis)
			if (!std::isfinite(offset[axis]))
				offset[axis] = 0.0f;
		return offset;
	}
	std::mutex g_liveEntitiesMutex;
	std::unordered_set<const Entity*> g_liveEntities;

	void RegisterEntity(const Entity* entity)
	{
		std::lock_guard<std::mutex> lock(g_liveEntitiesMutex);
		g_liveEntities.insert(entity);
	}

	void UnregisterEntity(const Entity* entity)
	{
		std::lock_guard<std::mutex> lock(g_liveEntitiesMutex);
		g_liveEntities.erase(entity);
	}

	struct PhysicsBinding
	{
		const char* name;
		Entity::PhysicsEvent event;
	};
	constexpr PhysicsBinding physicsBindings[] = {
		{ "OnCollide", Entity::PhysicsEvent::Collide },
		{ "OnOverlap", Entity::PhysicsEvent::Overlap },
		{ "OnOverlapEnd", Entity::PhysicsEvent::OverlapEnd }
	};

	std::vector<Component*> OrderedComponents(Entity& entity)
	{
		// Take a snapshot before sorting so update order is deterministic even if
		// components are added or removed elsewhere during the frame.
		std::vector<Component*> components = entity.Components();
		std::stable_sort(components.begin(), components.end(), [](const Component* left, const Component* right)
		{
			return left->ExecutionOrder() < right->ExecutionOrder();
		});
		return components;
	}
}

Entity::Entity(std::string name, bool addDefaultComponents)
	: m_name(std::move(name))
{
	// Each entity gets a monotonically increasing id so runtime systems can
	// distinguish instances even when the display name changes.
	m_id = g_nextEntityId++;
	RegisterEntity(this);
	if (addDefaultComponents)
	{
		AddComponent<EntityStateMachine>();
		AddComponent<Sounds>();
	}
}

Entity::Entity(std::vector<Vertex3D> vertices, std::vector<uint32_t> faces)
{
	m_id = g_nextEntityId++;
	RegisterEntity(this);
	m_skinned = false;
	m_mesh = new Mesh(vertices, faces);
	SyncSubmeshColliderSettings();
	m_shader.load("shaders/texture_perspective.vert", "shaders/texturing.frag");
	m_shader.activate();
	m_position = glm::vec3(0);
	m_rotation = glm::vec3(0);
	m_scale = glm::vec3(1);
	m_initialWorldCenter = glm::vec3(0.0f);
	if (m_mesh)
	{
		m_initialWorldCenter = glm::vec3(BuildModelMatrix() * glm::vec4(m_mesh->centerAABB(), 1.0f));
	}
}

Entity::Entity(const char* modelFile, bool addDefaultComponents, bool loadAnimations)
{
	// Imported models are converted into entities with a mesh, shader, and any
	// default components required by the asset type.
	m_id = g_nextEntityId++;
	RegisterEntity(this);
	m_position = glm::vec3(0);
	m_rotation = glm::vec3(0);
	m_scale = glm::vec3(1);
	m_initialWorldCenter = glm::vec3(0.0f);
	m_sourcePath = modelFile ? modelFile : "";
	m_name = m_sourcePath;
	size_t lastSlash = m_name.find_last_of("/\\");
	if (lastSlash != std::string::npos)
	{
		m_name = m_name.substr(lastSlash + 1);
	}
	m_name = std::filesystem::path(m_name).stem().string();
	Root::Current().Debugger().LogTagged("MeshLoad", std::string("Importing model: ") + modelFile);
	auto model = ModelImporter().Import(modelFile, true, loadAnimations);
	if (!model.scene)
	{
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning,
			"MeshLoad",
			"Model is unavailable; keeping meshless scene entity: " + m_sourcePath);
		if (addDefaultComponents)
		{
			AddComponent<EntityStateMachine>();
			AddComponent<Sounds>();
		}
		m_shader.load("shaders/phong.vert", "shaders/phong.frag");
		return;
	}
	m_mesh = new Mesh(std::move(model));
	SyncSubmeshColliderSettings();
	m_skinned = m_mesh->Skinned();
	if (addDefaultComponents)
		AddComponent<Sounds>();
	if (addDefaultComponents && m_mesh->HasSkeleton())
	{
		AddComponent<Animations>(m_mesh);
		AddComponent<EntityStateMachine>();
	}
	m_shader.load("shaders/phong.vert", "shaders/phong.frag");
	if (m_mesh)
	{
		m_initialWorldCenter = glm::vec3(BuildModelMatrix() * glm::vec4(m_mesh->centerAABB(), 1.0f));
	}
	Root::Current().Debugger().LogTagged("MeshLoad", "Imported model ready: " + m_name);
}

void Entity::SetId(unsigned int id)
{
	m_id = id;
	ReserveIdsThrough(id);
}

void Entity::ReserveIdsThrough(unsigned int id)
{
	if (g_nextEntityId <= id)
	{
		g_nextEntityId = id + 1;
	}
}

Entity::~Entity()
{
	// Children are not owned by their parent. Detach them before this entity's
	// transform becomes invalid so they never retain a dangling parent pointer.
	while (!m_children.empty())
	{
		m_children.back()->Detach(true);
	}
	Detach(false);
	while (!m_submeshComponentEntities.empty())
		m_submeshComponentEntities.back()->SetSubmeshComponentOwner(nullptr, -1);
	SetSubmeshComponentOwner(nullptr, -1);
	UnregisterEntity(this);
	delete m_mesh;
}

bool Entity::IsAlive(const Entity* entity)
{
	if (!entity)
		return false;
	std::lock_guard<std::mutex> lock(g_liveEntitiesMutex);
	return g_liveEntities.find(entity) != g_liveEntities.end();
}

Mesh* Entity::GetMesh()
{
	// Keep settings aligned if a future mesh replacement or reimport changes
	// the number of imported submeshes.
	SyncSubmeshColliderSettings();
	return m_mesh;
}

void Entity::SetPhysicsColliderShape(PhysicsColliderShape shape)
{
	m_physicsColliderShape = shape;
	for (SubmeshColliderSettings& settings : m_submeshColliderSettings)
	{
		if (settings.useEntityDefaultShape)
			settings.shape = shape;
	}
}

void Entity::SetCapsuleRadiusOverride(float radius)
{
	m_colliderDimensions.capsuleRadius = std::isfinite(radius) && radius > 0.0f ? radius : 0.0f;
}

void Entity::SetSphereRadiusOverride(float radius)
{
	m_colliderDimensions.sphereRadius = std::isfinite(radius) && radius > 0.0f ? radius : 0.0f;
}

void Entity::SetColliderPositionOffset(const glm::vec3& offset)
{
	m_colliderPositionOffset = SanitizeColliderOffset(offset);
}

void Entity::SyncSubmeshColliderSettings()
{
	const std::size_t submeshCount = m_mesh
		? static_cast<std::size_t>(std::max(m_mesh->NumBuffers(), 0)) : 0;
	if (m_submeshColliderSettings.size() > submeshCount)
	{
		m_submeshColliderSettings.resize(submeshCount);
	}
	else if (m_submeshColliderSettings.size() < submeshCount)
	{
		const std::size_t previousSize = m_submeshColliderSettings.size();
		m_submeshColliderSettings.resize(submeshCount);
		for (std::size_t index = previousSize; index < submeshCount; ++index)
		{
			m_submeshColliderSettings[index].shape = m_physicsColliderShape;
			m_submeshColliderSettings[index].useEntityDefaultShape = true;
		}
	}
	for (SubmeshColliderSettings& settings : m_submeshColliderSettings)
	{
		if (settings.useEntityDefaultShape)
			settings.shape = m_physicsColliderShape;
	}
}

const std::vector<SubmeshColliderSettings>& Entity::GetSubmeshColliderSettings()
{
	SyncSubmeshColliderSettings();
	return m_submeshColliderSettings;
}

SubmeshColliderSettings Entity::GetSubmeshColliderSettings(std::size_t submeshIndex) const
{
	const_cast<Entity*>(this)->SyncSubmeshColliderSettings();
	if (submeshIndex < m_submeshColliderSettings.size())
		return m_submeshColliderSettings[submeshIndex];
	return { true, m_physicsColliderShape, true };
}

void Entity::SetSubmeshColliderEnabled(std::size_t submeshIndex, bool enabled)
{
	SyncSubmeshColliderSettings();
	if (submeshIndex < m_submeshColliderSettings.size())
		m_submeshColliderSettings[submeshIndex].enabled = enabled;
}

void Entity::SetSubmeshColliderShape(std::size_t submeshIndex, PhysicsColliderShape shape)
{
	SyncSubmeshColliderSettings();
	if (submeshIndex >= m_submeshColliderSettings.size())
		return;
	SubmeshColliderSettings& settings = m_submeshColliderSettings[submeshIndex];
	settings.shape = shape;
	settings.useEntityDefaultShape = false;
}

void Entity::SetSubmeshColliderSettings(std::size_t submeshIndex, const SubmeshColliderSettings& settings)
{
	SyncSubmeshColliderSettings();
	if (submeshIndex >= m_submeshColliderSettings.size())
		return;
	SubmeshColliderSettings& destination = m_submeshColliderSettings[submeshIndex];
	destination = settings;
	destination.dimensions = settings.dimensions.Sanitized();
	destination.positionOffset = SanitizeColliderOffset(settings.positionOffset);
	if (destination.useEntityDefaultShape)
		destination.shape = m_physicsColliderShape;
	else if (destination.shape != PhysicsColliderShape::Capsule
		&& destination.shape != PhysicsColliderShape::Convex
		&& destination.shape != PhysicsColliderShape::Sphere)
		destination.shape = PhysicsColliderShape::Box;
}
bool Entity::RefreshAnimationsFromDisk()
{
	if (!m_mesh || !m_mesh->RefreshAnimationsFromDisk())
		return false;
	if (Animations* animations = GetComponent<Animations>())
		animations->Reload(m_mesh);
	if (CutsceneAnimator* cutsceneAnimator = GetCutsceneAnimator())
		cutsceneAnimator->ReloadAnimations(m_mesh);
	return true;
}
ShaderProgram* Entity::GetShader() { return &m_shader; }
EntityStateMachine* Entity::GetEntityState() { return GetComponent<EntityStateMachine>(); }

const Skeleton* Entity::EditorPreviewSkeleton() const
{
	if (!Root::HasCurrent() || !Root::Current().State().IsEditorMode() || GetComponent<CutsceneAnimator>())
		return nullptr;
	const Animations* animations = GetComponent<Animations>();
	return animations ? animations->PreviewSkeleton() : nullptr;
}
CutsceneAnimator* Entity::GetCutsceneAnimator() { return GetComponent<CutsceneAnimator>(); }
Controller* Entity::GetController() { return GetComponent<Controller>(); }
std::vector<Component*> Entity::Components()
{
	std::vector<Component*> components;
	components.reserve(m_components.size());
	for (auto& component : m_components)
	{
		components.push_back(component.get());
	}
	return components;
}

std::vector<const Component*> Entity::Components() const
{
	std::vector<const Component*> components;
	components.reserve(m_components.size());
	for (const auto& component : m_components)
	{
		components.push_back(component.get());
	}
	return components;
}

Component* Entity::AddComponent(std::unique_ptr<Component> component)
{
	if (!component)
	{
		return nullptr;
	}

	// Store the owner before the component enters the entity so any lifecycle
	// code sees the correct entity pointer immediately.
	component->SetOwner(this);
	Component* raw = component.get();
	m_components.push_back(std::move(component));
	return raw;
}
Component* Entity::GetComponentByName(const std::string& name)
{
	for (auto& component : m_components)
	{
		if (component && component->Name() == name)
		{
			return component.get();
		}
	}
	return nullptr;
}

const Component* Entity::GetComponentByName(const std::string& name) const
{
	for (const auto& component : m_components)
	{
		if (component && component->Name() == name)
		{
			return component.get();
		}
	}
	return nullptr;
}

bool Entity::RemoveComponent(Component* component)
{
	if (!component)
	{
		return false;
	}

	// Removal is by pointer identity because the same component type may appear
	// multiple times in the future.
	const auto it = std::find_if(m_components.begin(), m_components.end(), [component](const auto& ownedComponent)
	{
		return ownedComponent.get() == component;
	});
	if (it == m_components.end())
	{
		return false;
	}

	m_components.erase(it);
	return true;
}

void Entity::UpdateComponents(float dt)
{
	// Update all components in execution order so components with dependencies
	// can opt into predictable ordering.
	FrameProfiler& profiler = Root::Current().Profiler();
	for (Component* component : OrderedComponents(*this))
	{
		if (profiler.IsEnabled())
		{
			FrameProfiler::Scope componentScope(profiler, component->Name());
			component->Update(*this, dt);
		}
		else
		{
			component->Update(*this, dt);
		}
	}
}

void Entity::UpdateControllers(float dt)
{
	// Controllers are updated separately because the gameplay loop treats them
	// as an input/decision phase before the rest of the entity logic.
	for (Component* component : OrderedComponents(*this))
	{
		if (dynamic_cast<Controller*>(component))
		{
			component->Update(*this, dt);
		}
	}
}

void Entity::UpdateNonControllerComponents(float dt)
{
	// Non-controller components get the same ordered update pass, but after the
	// controller-specific phase has already run.
	for (Component* component : OrderedComponents(*this))
	{
		if (!dynamic_cast<Controller*>(component))
		{
			component->Update(*this, dt);
		}
	}
}

void Entity::FirstFrameComponents()
{
	m_pendingPhysicsEvents = 0;
	m_physicsEvents = 0;
	// First-frame hooks are dispatched after startup so components can do any
	// initialization that depends on the rest of the entity being present.
	for (Component* component : OrderedComponents(*this))
	{
		component->FirstFrame(*this);
	}
}

const std::vector<BindableMember>& Entity::PhysicsBindableMembers()
{
	static const auto members = []
	{
		std::vector<BindableMember> result;
		for (const auto& binding : physicsBindings)
			result.push_back({ binding.name, binding.name, "bool" });
		return result;
	}();
	return members;
}

bool Entity::TryGetPhysicsBindableValue(const std::string& name, float& value) const
{
	for (const auto& binding : physicsBindings)
	{
		if (name == binding.name)
		{
			value = (m_physicsEvents & static_cast<unsigned int>(binding.event)) ? 1.0f : 0.0f;
			return true;
		}
	}
	return false;
}

void Entity::RecordPhysicsEvent(PhysicsEvent event, Entity* other)
{
	const unsigned int flag = static_cast<unsigned int>(event);
	const auto record = [flag](Entity& entity)
	{
		entity.m_pendingPhysicsEvents |= flag;
		if (Entity* meshOwner = entity.SubmeshMeshOwner())
			meshOwner->m_pendingPhysicsEvents |= flag;
	};
	record(*this);
	if (other && other != this)
		record(*other);
}

void Entity::SnapshotPhysicsEvents()
{
	m_physicsEvents = m_pendingPhysicsEvents;
	m_pendingPhysicsEvents = 0;
}
void Entity::startUp()
{
	// Startup is also ordered, so dependent components can rely on a stable
	// execution sequence during initialization.
	for (Component* component : OrderedComponents(*this))
	{
		component->startUp(*this);
	}
}

void Entity::OnTriggerEnter(Entity& triggerOwner)
{
	for (Component* component : Components())
	{
		if (component)
		{
			component->OnTriggerEnter(triggerOwner);
		}
	}
}

void Entity::OnTriggerExit(Entity& triggerOwner)
{
	for (Component* component : Components())
	{
		if (component)
		{
			component->OnTriggerExit(triggerOwner);
		}
	}
}

glm::mat4 Entity::BuildModelMatrix()
{
	// Some engine and game systems hold borrowed Entity pointers. If an entity
	// was removed earlier in the frame, fail closed before reading its fields.
	if (!IsAlive(this))
		return glm::mat4(1.0f);

	auto m = glm::translate(glm::mat4(1), m_position);
	m = glm::rotate(m, m_rotation[1], glm::vec3(0, 1, 0));
	m = glm::rotate(m, m_rotation[0], glm::vec3(1, 0, 0));
	m = glm::rotate(m, m_rotation[2], glm::vec3(0, 0, 1));
	m = glm::scale(m, m_scale);
	return BuildParentModelMatrix() * m;
}

glm::mat4 Entity::BuildParentModelMatrix()
{
	if (!m_parent || !IsAlive(m_parent))
		return glm::mat4(1.0f);

	glm::mat4 parentTransform = m_parent->BuildModelMatrix();
	glm::mat4 socketTransform(1.0f);
	if (!m_parentSocketName.empty()
		&& m_parent->SkeletalSocketTransform(m_parentSocketName, socketTransform, &parentTransform))
		return socketTransform;
	return parentTransform;
}

void Entity::SetSubmeshComponentOwner(Entity* meshOwner, int submeshIndex)
{
	if (m_submeshMeshOwner)
		std::erase(m_submeshMeshOwner->m_submeshComponentEntities, this);
	m_submeshMeshOwner = meshOwner;
	m_submeshComponentIndex = meshOwner ? submeshIndex : -1;
	if (meshOwner)
		meshOwner->m_submeshComponentEntities.push_back(this);
}

Entity* Entity::FindSubmeshChild(int index) const
{
	if (index < 0)
		return nullptr;
	for (Entity* child : m_submeshComponentEntities)
		if (child->SubmeshComponentIndex() == index)
			return child;
	return nullptr;
}

bool Entity::HasSubmeshTransform() const
{
	const Mesh* mesh = m_submeshMeshOwner ? m_submeshMeshOwner->m_mesh : nullptr;
	return mesh && m_submeshComponentIndex < mesh->NumBuffers() &&
		(m_parent != m_submeshMeshOwner || !m_parentSocketName.empty() ||
		 m_position != mesh->SubMeshCenter(m_submeshComponentIndex) ||
		 m_rotation != glm::vec3(0.0f) || m_scale != glm::vec3(1.0f));
}

glm::mat4 Entity::BuildSubmeshModelMatrix(int index, const glm::mat4& baseModel) const
{
	Entity* child = FindSubmeshChild(index);
	if (!child || !child->HasSubmeshTransform())
		return baseModel;
	// Imported vertices share the base mesh's origin. Move them into the
	// child's pivot space before applying the child's world transform.
	return glm::translate(child->BuildModelMatrix(), -m_mesh->SubMeshCenter(index));
}

glm::mat4 Entity::BuildColliderModelMatrix(int index, const glm::mat4& baseModel) const
{
	glm::mat4 model = BuildSubmeshModelMatrix(index, baseModel);
	glm::vec3 worldOffset = glm::mat3(baseModel) * m_colliderPositionOffset;
	if (index >= 0 && static_cast<std::size_t>(index) < m_submeshColliderSettings.size())
		worldOffset += glm::mat3(model) * m_submeshColliderSettings[index].positionOffset;
	model[3] += glm::vec4(worldOffset, 0.0f);
	return model;
}

void Entity::Rotate(glm::vec3 delta) { m_rotation += delta; }
void Entity::RotateAroundWorldAxis(const glm::vec3& axis, float angle)
{
	const float axisLength = glm::length(axis);
	if (axisLength <= 0.0001f || std::abs(angle) <= 0.000001f)
		return;

	// Build the same Y-X-Z orientation used by BuildModelMatrix, then apply an
	// axis-angle delta as a quaternion. Adding the axis directly to Euler angles
	// causes the apparent roll axis to drift as the object turns.
	const glm::quat currentOrientation =
		glm::angleAxis(m_rotation.y, glm::vec3(0.0f, 1.0f, 0.0f))
		* glm::angleAxis(m_rotation.x, glm::vec3(1.0f, 0.0f, 0.0f))
		* glm::angleAxis(m_rotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::quat delta = glm::angleAxis(angle, axis / axisLength);
	const glm::mat4 updatedOrientation = glm::mat4_cast(delta * currentOrientation);
	float yaw = 0.0f;
	float pitch = 0.0f;
	float roll = 0.0f;
	glm::extractEulerAngleYXZ(updatedOrientation, yaw, pitch, roll);
	m_rotation = glm::vec3(pitch, yaw, roll);
}
void Entity::Move(glm::vec3 delta) { m_position += delta; updateMeshAABB(delta); }
void Entity::Translate(glm::vec3 delta) { m_position += delta; updateMeshAABB(delta); }
void Entity::Scale(glm::vec3 delta) { m_scale += delta; }
void Entity::SetScale(glm::vec3 scale) { m_scale = scale; }
void Entity::updateMeshAABB(glm::vec3 delta) { if (m_mesh) m_mesh->updateAABB(delta, m_scale); }
bool Entity::intersectsRayMesh(glm::vec3 origin, glm::vec3& direction) { return m_mesh && m_mesh->intersectsRay(origin, direction); }
bool Entity::skinned()
{
	return m_skinned &&
		(GetComponent<Animations>() != nullptr || GetComponent<CutsceneAnimator>() != nullptr);
}
std::string_view Entity::DisplayName() const
{
	const std::string_view name = m_name;
	if (!IsSubmeshComponentOwner())
		return name;

	// Older submeshes stored a qualified name used by name-based bindings.
	// The editor shows the child portion while keeping those bindings valid.
	constexpr std::string_view separator = " / ";
	const auto separatorPosition = name.rfind(separator);
	return separatorPosition == std::string_view::npos
		? name : name.substr(separatorPosition + separator.size());
}

std::string Entity::SourcePath() const { return m_sourcePath; }
glm::vec3 Entity::Position() const { return m_position; }
glm::vec3 Entity::WorldPosition() { return glm::vec3(BuildModelMatrix()[3]); }
glm::vec3 Entity::WorldCenterPosition()
{
	if (IsSubmeshComponentOwner())
		return WorldPosition();
	const glm::vec3 localCenter = m_mesh ? m_mesh->centerAABB() : glm::vec3(0.0f);
	return glm::vec3(BuildModelMatrix() * glm::vec4(localCenter, 1.0f));
}
bool Entity::WorldAABB(glm::vec3& minBounds, glm::vec3& maxBounds)
{
	if (!m_mesh)
	{
		return false;
	}

	const glm::vec3 localMin = m_mesh->LocalMinBounds();
	const glm::vec3 localMax = m_mesh->LocalMaxBounds();
	const glm::mat4 model = BuildModelMatrix();
	minBounds = glm::vec3(std::numeric_limits<float>::max());
	maxBounds = glm::vec3(std::numeric_limits<float>::lowest());
	for (int x = 0; x < 2; ++x)
	{
		for (int y = 0; y < 2; ++y)
		{
			for (int z = 0; z < 2; ++z)
			{
				const glm::vec3 corner(
					x ? localMax.x : localMin.x,
					y ? localMax.y : localMin.y,
					z ? localMax.z : localMin.z);
				const glm::vec3 worldCorner = glm::vec3(model * glm::vec4(corner, 1.0f));
				minBounds = glm::min(minBounds, worldCorner);
				maxBounds = glm::max(maxBounds, worldCorner);
			}
		}
	}
	return true;
}
glm::vec3 Entity::InitialWorldCenterPosition() const { return m_initialWorldCenter; }
glm::vec3 Entity::DefaultPosition() const { return m_defaultPosition; }
glm::vec3 Entity::DefaultRotation() const { return m_defaultRotation; }
glm::vec3 Entity::Rotation() const { return m_rotation; }
glm::vec3 Entity::Scale() const { return m_scale; }
void Entity::SetRotation(glm::vec3 newRotation) { m_rotation = newRotation; }
bool Entity::AttachTo(Entity& parent, glm::vec3 localPosition, glm::vec3 localRotation)
{
	if (&parent == this)
		return false;

	// Reject cycles because BuildModelMatrix recursively walks the parent chain.
	for (Entity* ancestor = &parent; ancestor; ancestor = ancestor->m_parent)
	{
		if (ancestor == this)
			return false;
	}

	Detach(false);
	m_parent = &parent;
	m_parentSocketName.clear();
	m_position = localPosition;
	m_rotation = localRotation;
	parent.m_children.push_back(this);
	return true;
}

bool Entity::AttachToSocket(Entity& parent, const std::string& socketName,
	glm::vec3 localPosition, glm::vec3 localRotation)
{
	const glm::mat4 parentWorldTransform = parent.BuildModelMatrix();
	glm::mat4 socketTransform(1.0f);
	if (socketName.empty() || !parent.SkeletalSocketTransform(socketName, socketTransform, &parentWorldTransform))
		return false;
	if (!AttachTo(parent, localPosition, localRotation))
		return false;
	m_parentSocketName = socketName;
	return true;
}

bool Entity::SkeletalSocketTransform(const std::string& socketName, glm::mat4& transform,
	const glm::mat4* entityWorldTransform) const
{
	if (!m_mesh)
		return false;
	const auto socket = std::find_if(m_skeletalSockets.begin(), m_skeletalSockets.end(),
		[&socketName](const SkeletalMeshSocket& candidate) { return candidate.name == socketName; });
	if (socket == m_skeletalSockets.end())
		return false;

	glm::mat4 boneTransform(1.0f);
	if (!m_mesh->BoneTransform(socket->boneName, boneTransform, EditorPreviewSkeleton()))
		return false;
	glm::mat4 offset = glm::translate(glm::mat4(1.0f), socket->localPosition);
	offset = glm::rotate(offset, socket->localRotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
	offset = glm::rotate(offset, socket->localRotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
	offset = glm::rotate(offset, socket->localRotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
	if (!entityWorldTransform)
		return false;
	const glm::mat4 boneWorldTransform = *entityWorldTransform * boneTransform;
	if (socket->worldSpace)
	{
		glm::mat4 worldOffset = glm::translate(glm::mat4(1.0f),
			glm::vec3(boneWorldTransform[3]) + socket->worldPosition);
		worldOffset = glm::rotate(worldOffset, socket->worldRotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
		worldOffset = glm::rotate(worldOffset, socket->worldRotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
		worldOffset = glm::rotate(worldOffset, socket->worldRotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
		transform = worldOffset;
	}
	else
	{
		transform = boneWorldTransform * offset;
	}
	return true;
}

void Entity::Detach(bool preserveWorldTransform)
{
	if (!m_parent)
		return;

	glm::mat4 worldTransform(1.0f);
	if (preserveWorldTransform)
		worldTransform = BuildModelMatrix();

	Entity* oldParent = m_parent;
	m_parent = nullptr;
	m_parentSocketName.clear();
	const auto child = std::find(oldParent->m_children.begin(), oldParent->m_children.end(), this);
	if (child != oldParent->m_children.end())
		oldParent->m_children.erase(child);

	if (!preserveWorldTransform)
		return;

	glm::vec3 skew;
	glm::vec4 perspective;
	glm::quat orientation;
	// Translation is unambiguous in the world matrix. Preserve it directly
	// instead of relying on decomposition to reconstruct the detached position.
	const glm::vec3 worldPosition = glm::vec3(worldTransform[3]);
	m_position = worldPosition;
	if (glm::decompose(worldTransform, m_scale, orientation, m_position, skew, perspective))
	{
		glm::extractEulerAngleYXZ(glm::mat4_cast(orientation), m_rotation.y, m_rotation.x, m_rotation.z);
	}
	m_position = worldPosition;
}

void Entity::SetDefaultPosition(glm::vec3 position) { m_defaultPosition = position; }
void Entity::SetDefaultRotation(glm::vec3 rotation) { m_defaultRotation = rotation; }
void Entity::ResetToDefaultPosition()
{
	const glm::vec3 delta = m_defaultPosition - m_position;
	Translate(delta);
}
void Entity::ResetToDefaultRotation()
{
	m_rotation = m_defaultRotation;
}
bool Entity::HasEntityState() const { return GetComponent<EntityStateMachine>() != nullptr; }
