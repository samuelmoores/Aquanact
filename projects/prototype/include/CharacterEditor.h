#pragma once

#include "Engine/Core/Component.h"

class CharacterEditor final : public Component
{
public:
	#define CHARACTER_EDITOR_BINDABLES(VALUE, FUNCTION) \
		FUNCTION(IsOpen)
	AQUA_DECLARE_BINDABLES(CHARACTER_EDITOR_BINDABLES)
	#undef CHARACTER_EDITOR_BINDABLES

	const char* Name() const override { return "CharacterEditor"; }
	void Update(Entity& owner, float deltaTime) override;
	bool IsOpen() const { return m_open; }

private:
	void SetOpen(bool open);

	bool m_open = false;
	bool m_previousEPressed = false;
};
