#pragma once

#include "Engine/Core/Animator.h"
#include "Engine/Core/Component.h"

#include <map>

class Animations final : public Component
{
public:
	struct PositionKeyframe { float seconds = 0.0f; glm::vec3 position{0.0f}; };
	struct PositionClip { std::string name; float lengthSeconds = 1.0f; std::vector<PositionKeyframe> keyframes; };
	explicit Animations(Mesh* mesh) { Reload(mesh); }
	const char* Name() const override { return "Animations"; }
	void Update(Entity& owner, float dt) override;
	void Reload(Mesh* mesh);
	Animator* RuntimeAnimator() { return m_runtime.get(); }
	const Animator* RuntimeAnimator() const { return m_runtime.get(); }
	const std::vector<std::string>& Names() const { return m_names; }
	int FindClip(const std::string& name) const;
	const std::vector<PositionClip>& PositionClips() const { return m_positionClips; }
	bool AddPositionClip(std::string name, float lengthSeconds);
	bool AddPositionKeyframe(const std::string& name, float seconds, glm::vec3 position);
	bool SetPositionClipLength(const std::string& name, float lengthSeconds);
	glm::vec3 EvaluatePositionClip(const std::string& name, float seconds, glm::vec3 fallback) const;

	Animator* PreviewAnimator(int initialClip = -1, bool loop = true);
	void ResetPreview() { m_preview.reset(); }
	const Skeleton* PreviewSkeleton() const { return m_preview ? &m_previewSkeleton : nullptr; }

private:
	Mesh* m_mesh = nullptr;
	std::vector<std::string> m_names;
	std::unique_ptr<Animator> m_runtime;
	Skeleton m_previewSkeleton;
	std::unique_ptr<Animator> m_preview;
	std::vector<PositionClip> m_positionClips;
};

class Sounds final : public Component
{
public:
	struct Event
	{
		std::string soundName;
		float frame = 0.0f;
		float volume = 100.0f;
		bool randomSample = false;
	};
	using EventMap = std::map<std::string, std::vector<Event>>;

	const char* Name() const override { return "Sounds"; }
	const EventMap& Events() const { return m_events; }
	const std::vector<Event>& EventsFor(const std::string& state) const;
	bool Add(const std::string& state, Event event);
	bool Edit(const std::string& state, std::size_t index, Event event);
	void RenameState(const std::string& oldName, const std::string& newName);
	void RemoveState(const std::string& state) { m_events.erase(state); }
	void PlayAtStateStart(const std::string& state, bool editorPreview = false, float stateVolume = 100.0f);
	void PlayCrossed(const std::string& state, float previousTicks, float currentTicks,
		float duration, int frameCount, bool editorPreview = false, float stateVolume = 100.0f);

private:
	void PlayEvent(const Event& event, float stateVolume = 100.0f);
	EventMap m_events;
};
