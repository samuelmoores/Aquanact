#include "Engine/Gameplay/Gameplay.h"

#include "Engine/Core/ComponentFactory.h"

#include <algorithm>

namespace
{
	class GameplayHealth final : public Component
	{
	public:
		const char* Name() const override { return "GameplayHealth"; }

		std::vector<ComponentProperty> Properties() const override
		{
			return { EditableProperty("maxHealth", "Max Health", &GameplayHealth::m_maxHealth,
				{{1.0f, 1000000.0f}}) };
		}

		void startUp(Entity&) override { m_health = m_maxHealth; }

		bool ReceiveDamage(Entity&, float amount) override
		{
			if (m_health <= 0.0f || !std::isfinite(amount) || amount <= 0.0f)
				return false;
			m_health = std::max(0.0f, m_health - amount);
			DispatchBindableValueChanged("Health");
			if (m_health == 0.0f)
				DispatchBindableEvent("Died");
			return true;
		}

		float Health() const { return m_health; }
		float MaxHealth() const { return m_maxHealth; }

		#define HEALTH_VALUES(VALUE, FUNCTION) FUNCTION(Health) FUNCTION(MaxHealth)
		AQUA_DECLARE_BINDABLES(HEALTH_VALUES)
		#undef HEALTH_VALUES

		AQUA_EVENTS_BEGIN
			AQUA_EVENT(Died, "Died")
		AQUA_EVENTS_TEXT_END
			AQUA_EVENT_TEXT(Died, "Died")
		AQUA_EVENTS_END

	private:
		float m_maxHealth = 100.0f;
		float m_health = 100.0f;
	};
}

void RegisterGameplayComponents()
{
	ComponentFactory::Instance().Register("GameplayHealth",
		[](Entity&) { return std::make_unique<GameplayHealth>(); });
}
