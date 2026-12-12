#include "Engine/Core/ComponentFactory.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/EntityMedia.h"
#include "Engine/Core/EntityStateMachine.h"

ComponentFactory& ComponentFactory::Instance()
{
	static ComponentFactory instance;
	static const bool registered = [] {
		instance.Register("Animations", [](Entity& owner) { return std::make_unique<Animations>(owner.GetMesh()); });
		instance.Register("Sounds", [](Entity&) { return std::make_unique<Sounds>(); });
		instance.Register("EntityStateMachine", [](Entity&) { return std::make_unique<EntityStateMachine>(); });
		return true;
	}();
	return instance;
}

void ComponentFactory::Register(std::string typeName, Creator creator)
{
	m_creators[std::move(typeName)] = std::move(creator);
}

bool ComponentFactory::Unregister(const std::string& typeName)
{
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
