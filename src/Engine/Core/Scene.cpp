#include "Engine/Core/Scene.h"
#include "Engine/Core/BootLog.h"
#include "Engine/Core/EventManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/ComponentFactory.h"
#include "Engine/Core/InteractionCapabilities.h"
#include "Engine/Core/TriggerSphere.h"

#include <iostream>
#include <algorithm>

Scene::Scene(std::string name)
	: m_name(std::move(name))
	, m_cameraSystem(std::make_unique<PathedCamera>())
{
	auto gameManager = std::make_unique<Entity>(GameManagerEntityName(), false);
	auto& factory = ComponentFactory::Instance();
	for (const auto& type : factory.SceneComponentTypes())
		if (auto component = factory.Create(type, *gameManager))
			gameManager->AddComponent(std::move(component));
	m_gameManager = AddObject(std::move(gameManager));
}

Scene::~Scene() = default;

void Scene::SetName(std::string name)
{
	const bool hasDefaultManagerName = m_gameManager && m_gameManager->Name() == GameManagerEntityName();
	m_name = std::move(name);
	if (hasDefaultManagerName)
		m_gameManager->SetName(GameManagerEntityName());
}

void Scene::startUp()
{
	EnsureCameraSystemStarted();
	for (const auto& entity : m_entities)
	{
		if (entity)
		{
			BootLog::WriteProfiler("Project boot profiler: starting entity '" + entity->Name() + "'");
			entity->startUp();
			BootLog::WriteProfiler("Project boot profiler: entity started '" + entity->Name() + "'");
		}
	}
	m_firstFramePending = true;
}

void Scene::EnsureCameraSystemStarted()
{
	if (m_cameraSystemStarted || !Root::HasCurrent() || !m_cameraSystem)
	{
		return;
	}
	m_cameraSystem->startUp();
	m_cameraSystemStarted = true;
}

PathedCamera& Scene::CameraSystem()
{
	return *m_cameraSystem;
}

const PathedCamera& Scene::CameraSystem() const
{
	return *m_cameraSystem;
}

CutsceneTimeline& Scene::Cutscene()
{
	return m_cutscene;
}

const CutsceneTimeline& Scene::Cutscene() const
{
	return m_cutscene;
}

void Scene::FirstFrame()
{
	if (!m_firstFramePending)
	{
		return;
	}

	m_firstFramePending = false;
	for (const auto& entity : m_entities)
	{
		if (entity)
		{
			entity->FirstFrameComponents();
		}
	}
}

void Scene::Clear()
{
	if (Root::HasCurrent())
	{
		Root::Current().Render().ClearPathedCameraTarget();
	}
	m_gameManager = nullptr;
	m_entities.clear();
	m_weather.Clear();
	Root::Current().Events().Clear();
	m_firstFramePending = false;
}

Entity* Scene::AddObject(std::unique_ptr<Entity> entity)
{
	if (!entity)
	{
		return nullptr;
	}

	Entity* rawEntity = entity.get();
	m_entities.push_back(std::move(entity));
	return rawEntity;
}

Entity* Scene::EnsureSubmeshComponentEntity(Entity& parent, int submeshIndex)
{
	if (Entity* child = parent.FindSubmeshChild(submeshIndex))
		return child;
	const Mesh* mesh = parent.GetMesh();
	if (!mesh || submeshIndex < 0 || submeshIndex >= mesh->NumBuffers())
		return nullptr;

	const std::string& sourceName = mesh->SubMeshName(submeshIndex);
	auto child = std::make_unique<Entity>(
		sourceName.empty() ? "Mesh " + std::to_string(submeshIndex + 1) : sourceName, false);
	const glm::vec3 center = mesh->SubMeshCenter(submeshIndex);
	child->SetSubmeshComponentOwner(&parent, submeshIndex);
	child->AttachTo(parent, center);
	child->SetDefaultPosition(center);
	return AddObject(std::move(child));
}

Entity* Scene::FindObjectByName(const std::string& name) const
{
	if (name.empty())
		return nullptr;
	for (const auto& entity : m_entities)
	{
		if (entity && entity->Name() == name)
			return entity.get();
	}
	return nullptr;
}

Entity* Scene::PlayerEntity() const
{
	for (const auto& entity : m_entities)
		if (entity && entity->GetCapability<IPlayerControlled>())
			return entity.get();
	return nullptr;
}

std::string Scene::GameManagerEntityName() const
{
	return "GameManager" + m_name;
}

Entity* Scene::GameManagerEntity() const
{
	return m_gameManager;
}

bool Scene::IsGameManagerEntity(const Entity& entity) const
{
	return GameManagerEntity() == &entity;
}

LevelCollider* Scene::AddLevelCollider(std::unique_ptr<LevelCollider> collider)
{
	if (!collider)
		return nullptr;
	LevelCollider* result = collider.get();
	m_levelColliders.push_back(std::move(collider));
	return result;
}

bool Scene::RemoveLevelCollider(LevelCollider* collider)
{
	const auto iterator = std::find_if(m_levelColliders.begin(), m_levelColliders.end(),
		[collider](const std::unique_ptr<LevelCollider>& candidate) { return candidate.get() == collider; });
	if (iterator == m_levelColliders.end())
		return false;
	m_levelColliders.erase(iterator);
	return true;
}

bool Scene::ReorderObject(Entity& entity, Entity& relativeEntity, bool insertAfter)
{
	if (&entity == &relativeEntity)
		return false;
	auto entityIt = std::find_if(m_entities.begin(), m_entities.end(), [&entity](const auto& candidate)
	{
		return candidate.get() == &entity;
	});
	if (entityIt == m_entities.end())
		return false;
	auto relativeIt = std::find_if(m_entities.begin(), m_entities.end(), [&relativeEntity](const auto& candidate)
	{
		return candidate.get() == &relativeEntity;
	});
	if (relativeIt == m_entities.end())
		return false;

	std::unique_ptr<Entity> movedEntity = std::move(*entityIt);
	m_entities.erase(entityIt);
	relativeIt = std::find_if(m_entities.begin(), m_entities.end(), [&relativeEntity](const auto& candidate)
	{
		return candidate.get() == &relativeEntity;
	});
	if (relativeIt == m_entities.end())
		return false;
	if (insertAfter)
		++relativeIt;
	m_entities.insert(relativeIt, std::move(movedEntity));
	return true;
}

bool Scene::RemoveObject(Entity* entity)
{
	if (!entity)
	{
		return false;
	}

	const auto it = std::find_if(m_entities.begin(), m_entities.end(), [entity](const auto& ownedEntity)
	{
		return ownedEntity.get() == entity;
	});
	if (it == m_entities.end())
	{
		return false;
	}
	while (!entity->SubmeshComponentEntities().empty())
	{
		Entity* part = entity->SubmeshComponentEntities().back();
		if (!RemoveObject(part))
			part->SetSubmeshComponentOwner(nullptr, -1);
	}

	// A removed entity may be a parent or child. Break those non-owning
	// transform links before destroying the object.
	for (const auto& candidate : m_entities)
	{
		if (candidate && candidate->GetComponent<TriggerSphere>())
		{
			for (Component* component : candidate->Components())
			{
				if (auto* trigger = dynamic_cast<TriggerSphere*>(component))
				{
					if (candidate.get() == entity)
						trigger->ClearOverlaps(*entity, true);
					else
						trigger->ForgetOverlappingActor(*candidate, *entity);
				}
			}
		}
		if (candidate && candidate->Parent() == entity)
			candidate->Detach(true);
	}
	entity->Detach(true);
	if (Root::HasCurrent() &&
		Root::Current().Render().GetPathedCamera().Target() == entity)
	{
		Root::Current().Render().ClearPathedCameraTarget();
	}

	PhysicsWorld::Instance().Remove(*entity);
	if (m_gameManager == entity)
		m_gameManager = nullptr;
	std::erase_if(m_entities, [entity](const auto& candidate) { return candidate.get() == entity; });
	return true;
}
