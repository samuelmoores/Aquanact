#include "Engine/Core/ComponentFactory.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/EntityMedia.h"
#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/ParticleSystem.h"
#include "Engine/Core/Pickup.h"
#include "Engine/Core/TriggerSphere.h"

#include <stdexcept>

ComponentFactory& ComponentFactory::Instance()
{
	static ComponentFactory instance;
	static const bool registered = [] {
		instance.Register("Animations", [](Entity& owner) { return std::make_unique<Animations>(owner.GetMesh()); });
		instance.Register("Sounds", [](Entity&) { return std::make_unique<Sounds>(); });
		instance.Register("EntityStateMachine", [](Entity&) { return std::make_unique<EntityStateMachine>(); });
		instance.Register("Controller", [](Entity&) { return std::make_unique<Controller>(); });
		instance.Register("ParticleSystem", [](Entity&) { return std::make_unique<ParticleSystem>(); });
		instance.Register("Pickup", [](Entity&) { return std::make_unique<Pickup>(); });
		instance.Register("TriggerSphere", [](Entity&) { return std::make_unique<TriggerSphere>(); });
		return true;
	}();
	return instance;
}

void ComponentFactory::Register(std::string typeName, Creator creator, bool sceneComponent)
{
	if (!m_creators.try_emplace(typeName, std::move(creator)).second)
		throw std::logic_error("Duplicate component ID: " + typeName);
	if (sceneComponent)
		m_sceneComponents.push_back(std::move(typeName));
}

bool ComponentFactory::Unregister(const std::string& typeName)
{
	std::erase(m_sceneComponents, typeName);
	return m_creators.erase(typeName) > 0;
}

std::unique_ptr<Component> ComponentFactory::Create(const std::string& typeName, Entity& owner) const
{
	const auto it = m_creators.find(typeName);
	if (it == m_creators.end())
	{
		return nullptr;
	}

	std::unique_ptr<Component> component = it->second(owner);
	if (component)
	{
		component->SetOwner(&owner);
	}
	return component;
}

std::vector<std::string> ComponentFactory::Names() const
{
	std::vector<std::string> names;
	names.reserve(m_creators.size());
	for (const auto& entry : m_creators)
	{
		names.push_back(entry.first);
	}
	return names;
}
