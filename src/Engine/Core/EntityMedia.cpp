#include "Engine/Core/EntityMedia.h"

#include "Engine/Core/Audio.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Root.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <random>
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

namespace
{
	std::string NormalizeAnimationPath(std::string value)
	{
		std::replace(value.begin(), value.end(), '\\', '/');
		std::transform(value.begin(), value.end(), value.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		return value;
	}

	std::string PortableAnimationPath(std::string value)
	{
		value = NormalizeAnimationPath(std::move(value));
		const std::size_t assetsMarker = value.find("assets/");
		// Saved graph paths are relative to the assets directory (for example,
		// models/animations/griff_idle.fbx), while imported mesh sources may be
		// absolute paths. Compare both forms using the path below assets/.
		return assetsMarker == std::string::npos
			? value
			: value.substr(assetsMarker + std::string("assets/").size());
	}

}

void Animations::Update(Entity& owner, float dt)
{
	// The graph advances playback after evaluating its transitions when present.
	if (m_runtime && !owner.HasEntityState())
		m_runtime->Update(dt);
}

void Animations::Reload(Mesh* mesh)
{
	struct ClipPlayback
	{
		std::string name;
		float seconds = 0.0f;
		bool loop = true;
	};
	ClipPlayback base;
	ClipPlayback partition;
	std::string partitionBone;
	bool partitionBelow = true;
	if (m_runtime)
	{
		const auto captureClip = [this](int index, float ticks, bool loop)
		{
			ClipPlayback clip;
			if (index >= 0 && static_cast<std::size_t>(index) < m_names.size())
			{
				clip.name = m_names[static_cast<std::size_t>(index)];
				const float ticksPerSecond = m_runtime->ClipTicksPerSecond(index);
				if (ticksPerSecond > 0.0f)
					clip.seconds = ticks / ticksPerSecond;
				clip.loop = loop;
			}
			return clip;
		};
		base = captureClip(m_runtime->BaseClipIndex(), m_runtime->BaseTimeTicks(), m_runtime->BaseLooping());
		partition = captureClip(m_runtime->PartitionClipIndex(), m_runtime->PartitionTimeTicks(), m_runtime->PartitionLooping());
		partitionBone = m_runtime->PartitionBoneName();
		partitionBelow = m_runtime->PartitionBelow();
	}

	m_mesh = mesh;
	m_preview.reset();
	m_runtime.reset();
	m_names.clear();
	if (!mesh)
		return;
	m_runtime = std::make_unique<Animator>(mesh->GetRootNode(), mesh->GetSkeletonPtr());
	for (int i = 0; i < mesh->NumAnimations(); ++i)
	{
		m_runtime->AddClip(new Animation(mesh->GetAnimation(i)));
		m_names.push_back(mesh->GetAnimationSource(i));
	}
	if (const int clip = FindClip(base.name); clip >= 0)
	{
		m_runtime->SetLooping(base.loop);
		m_runtime->EvaluateClipAt(clip, base.seconds, base.loop);
	}
	if (const int clip = FindClip(partition.name); clip >= 0)
		m_runtime->PlayPartition(clip, partitionBone, partitionBelow, 0.0f, partition.loop, partition.seconds);
}

Animator* Animations::PreviewAnimator(int initialClip, bool loop)
{
	if (m_preview)
		return m_preview.get();
	if (!m_mesh || !m_mesh->GetRootNode())
		return nullptr;

	const Skeleton& skeleton = m_mesh->GetSkeleton();
	m_previewSkeleton.boneMapping = skeleton.boneMapping;
	m_previewSkeleton.boneOffsetMatrices = skeleton.boneOffsetMatrices;
	m_previewSkeleton.finalTransformations.assign(skeleton.boneOffsetMatrices.size(), aiMatrix4x4());
	m_previewSkeleton.animatedBoneTransforms = skeleton.boneOffsetMatrices;
	for (aiMatrix4x4& transform : m_previewSkeleton.animatedBoneTransforms)
		transform.Inverse();
	m_preview = std::make_unique<Animator>(m_mesh->GetRootNode(), &m_previewSkeleton);
	for (int i = 0; i < m_mesh->NumAnimations(); ++i)
		m_preview->AddClip(new Animation(m_mesh->GetAnimation(i)));

	// Establish a pose before any editor controls play or scrub an animation.
	m_preview->EvaluateBindPose();
	m_preview->SetPaused(true);
	if (initialClip >= 0)
	{
		m_preview->SetLooping(loop);
		m_preview->Restart(initialClip);
	}
	return m_preview.get();
}

int Animations::FindClip(const std::string& animationName) const
{
	if (animationName.empty())
		return -1;
	const std::string requested = PortableAnimationPath(animationName);
	for (std::size_t index = 0; index < m_names.size(); ++index)
	{
		if (m_names[index] == animationName ||
			PortableAnimationPath(m_names[index]) == requested)
		{
			return static_cast<int>(index);
		}
	}

	// Keep legacy/truncated animation references usable by matching their file
	// stem to the imported source stem. The exact source path remains preferred.
	std::string requestedStem = std::filesystem::path(animationName).stem().string();
	std::transform(requestedStem.begin(), requestedStem.end(), requestedStem.begin(),
		[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
	if (!requestedStem.empty())
	{
		for (std::size_t index = 0; index < m_names.size(); ++index)
		{
			std::string sourceStem = std::filesystem::path(m_names[index]).stem().string();
			std::transform(sourceStem.begin(), sourceStem.end(), sourceStem.begin(),
				[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
			if (sourceStem == requestedStem
				|| sourceStem.rfind(requestedStem, 0) == 0
				|| (sourceStem.size() > requestedStem.size()
					&& sourceStem.compare(sourceStem.size() - requestedStem.size(), requestedStem.size(), requestedStem) == 0
					&& sourceStem[sourceStem.size() - requestedStem.size() - 1] == '_'))
				return static_cast<int>(index);
		}
	}
	return -1;
}

bool Animations::AddPositionClip(std::string name, float lengthSeconds,
	bool hasRotation, bool hasScale)
{
	if (name.empty() || std::find(m_names.begin(), m_names.end(), name) != m_names.end()
		|| std::any_of(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& clip) { return clip.name == name; })) return false;
	m_positionClips.push_back({ std::move(name), std::max(0.01f, lengthSeconds), {}, hasRotation, hasScale });
	return true;
}

bool Animations::RemovePositionClip(const std::string& name)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end())
		return false;
	m_positionClips.erase(clip);
	return true;
}

bool Animations::AddPositionKeyframe(const std::string& name, float seconds, glm::vec3 position)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end()) return false;
	seconds = std::clamp(seconds, 0.0f, clip->lengthSeconds);
	auto key = std::find_if(clip->keyframes.begin(), clip->keyframes.end(),
		[seconds](const PositionKeyframe& value) { return std::abs(value.seconds - seconds) < 0.0001f; });
	if (key == clip->keyframes.end()) clip->keyframes.push_back({ seconds, position });
	else key->position = position;
	std::sort(clip->keyframes.begin(), clip->keyframes.end(),
		[](const PositionKeyframe& left, const PositionKeyframe& right) { return left.seconds < right.seconds; });
	return true;
}

bool Animations::AddTransformKeyframe(const std::string& name, float seconds,
	glm::vec3 position, glm::vec3 rotation, glm::vec3 scale)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end())
		return false;
	seconds = std::clamp(seconds, 0.0f, clip->lengthSeconds);
	auto key = std::find_if(clip->keyframes.begin(), clip->keyframes.end(),
		[seconds](const PositionKeyframe& value) { return std::abs(value.seconds - seconds) < 0.0001f; });
	if (key != clip->keyframes.end())
		*key = { key->seconds, position, rotation, scale };
	else
	{
		const auto next = std::lower_bound(clip->keyframes.begin(), clip->keyframes.end(), seconds,
			[](const PositionKeyframe& value, float time) { return value.seconds < time; });
		clip->keyframes.insert(next, { seconds, position, rotation, scale });
	}
	return true;
}

bool Animations::MoveTransformKeyframe(const std::string& name, std::size_t index, float seconds)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end() || index >= clip->keyframes.size())
		return false;
	seconds = std::clamp(seconds, 0.0f, clip->lengthSeconds);
	for (std::size_t other = 0; other < clip->keyframes.size(); ++other)
		if (other != index && std::abs(clip->keyframes[other].seconds - seconds) < 0.0001f)
			return false;
	clip->keyframes[index].seconds = seconds;
	std::sort(clip->keyframes.begin(), clip->keyframes.end(),
		[](const PositionKeyframe& left, const PositionKeyframe& right) { return left.seconds < right.seconds; });
	return true;
}

bool Animations::RemoveTransformKeyframe(const std::string& name, std::size_t index)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end() || index >= clip->keyframes.size())
		return false;
	clip->keyframes.erase(clip->keyframes.begin() + static_cast<std::ptrdiff_t>(index));
	return true;
}

void Animations::SetTransformClipChannels(const std::string& name, bool hasRotation, bool hasScale)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip != m_positionClips.end())
	{
		clip->hasRotation = hasRotation;
		clip->hasScale = hasScale;
	}
}

bool Animations::SetPositionClipLength(const std::string& name, float lengthSeconds)
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end()) return false;
	clip->lengthSeconds = std::max(0.01f, lengthSeconds);
	for (auto& key : clip->keyframes) key.seconds = std::min(key.seconds, clip->lengthSeconds);
	std::sort(clip->keyframes.begin(), clip->keyframes.end(),
		[](const PositionKeyframe& left, const PositionKeyframe& right) { return left.seconds < right.seconds; });
	return true;
}

glm::vec3 Animations::EvaluatePositionClip(const std::string& name, float seconds, glm::vec3 fallback) const
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	if (clip == m_positionClips.end() || clip->keyframes.empty()) return fallback;
	if (seconds <= clip->keyframes.front().seconds) return clip->keyframes.front().position;
	if (seconds >= clip->keyframes.back().seconds) return clip->keyframes.back().position;
	for (std::size_t i = 1; i < clip->keyframes.size(); ++i)
		if (seconds <= clip->keyframes[i].seconds)
		{
			const auto& a = clip->keyframes[i - 1]; const auto& b = clip->keyframes[i];
			const float t = (seconds - a.seconds) / std::max(0.0001f, b.seconds - a.seconds);
			return glm::mix(a.position, b.position, t);
		}
	return fallback;
}

const Animations::PositionClip* Animations::FindTransformClip(const std::string& name) const
{
	auto clip = std::find_if(m_positionClips.begin(), m_positionClips.end(),
		[&name](const PositionClip& value) { return value.name == name; });
	return clip == m_positionClips.end() ? nullptr : &*clip;
}

bool Animations::EvaluateTransformClip(const std::string& name, float seconds, bool loop,
	glm::vec3& position, glm::vec3& rotation, glm::vec3& scale) const
{
	const PositionClip* clip = FindTransformClip(name);
	if (!clip || clip->keyframes.empty())
		return false;
	if (loop && clip->lengthSeconds > 0.0f)
		seconds = std::fmod(std::max(0.0f, seconds), clip->lengthSeconds);
	seconds = std::clamp(seconds, 0.0f, clip->lengthSeconds);
	const PositionKeyframe* first = &clip->keyframes.front();
	const PositionKeyframe* second = first;
	float blend = 0.0f;
	if (seconds >= clip->keyframes.back().seconds)
		first = second = &clip->keyframes.back();
	else if (seconds > first->seconds)
		for (std::size_t index = 1; index < clip->keyframes.size(); ++index)
			if (seconds <= clip->keyframes[index].seconds)
			{
				first = &clip->keyframes[index - 1];
				second = &clip->keyframes[index];
				blend = (seconds - first->seconds) / std::max(0.0001f, second->seconds - first->seconds);
				break;
			}
	position = glm::mix(first->position, second->position, blend);
	if (clip->hasRotation)
	{
		const auto orientation = [](glm::vec3 euler)
		{
			return glm::angleAxis(euler.y, glm::vec3(0.0f, 1.0f, 0.0f))
				* glm::angleAxis(euler.x, glm::vec3(1.0f, 0.0f, 0.0f))
				* glm::angleAxis(euler.z, glm::vec3(0.0f, 0.0f, 1.0f));
		};
		const glm::quat blended = glm::normalize(glm::slerp(orientation(first->rotation),
			orientation(second->rotation), blend));
		glm::extractEulerAngleYXZ(glm::mat4_cast(blended), rotation.y, rotation.x, rotation.z);
	}
	if (clip->hasScale)
		scale = glm::mix(first->scale, second->scale, blend);
	return true;
}

const std::vector<Sounds::Event>& Sounds::EventsFor(const std::string& state) const
{
	static const std::vector<Event> empty;
	const auto entry = m_events.find(state);
	return entry == m_events.end() ? empty : entry->second;
}

namespace
{
	bool ValidEvent(const Sounds::Event& event)
	{
		return !event.soundName.empty() && event.frame >= 0.0f && event.volume >= 0.0f;
	}

	void SortEvents(std::vector<Sounds::Event>& events)
	{
		std::stable_sort(events.begin(), events.end(),
			[](const Sounds::Event& left, const Sounds::Event& right) { return left.frame < right.frame; });
	}
}

bool Sounds::Add(const std::string& state, Event event)
{
	if (state.empty() || !ValidEvent(event))
		return false;
	event.volume = std::min(event.volume, 100.0f);
	auto& events = m_events[state];
	events.push_back(std::move(event));
	SortEvents(events);
	return true;
}

bool Sounds::Edit(const std::string& state, std::size_t index, Event event)
{
	const auto entry = m_events.find(state);
	if (entry == m_events.end() || index >= entry->second.size() || !ValidEvent(event))
		return false;
	event.volume = std::min(event.volume, 100.0f);
	entry->second[index] = std::move(event);
	SortEvents(entry->second);
	return true;
}

void Sounds::RenameState(const std::string& oldName, const std::string& newName)
{
	auto entry = m_events.extract(oldName);
	if (entry.empty())
		return;
	for (auto& event : entry.mapped())
		Add(newName, std::move(event));
}

void Sounds::PlayCrossed(const std::string& state,
	float previousTicks, float currentTicks, float duration, int frameCount, bool editorPreview, float stateVolume)
{
	if ((!Root::Current().State().IsGameMode() && !editorPreview) || duration <= 0.0f)
	{
		return;
	}

	// Check every sound event belonging to the active state. Events are stored
	// as animation-frame positions, while Animator reports its cursor in ticks.
	for (const Event& event : EventsFor(state))
	{
		// Convert the authored frame index into the corresponding animation tick.
		// The final frame maps to the end of the clip, so frameCount - 1 is used
		// as the divisor. A one-frame clip has no range to convert.
		const float eventTicks = frameCount > 1
			? duration * (std::max(0.0f, event.frame - 1.0f) / static_cast<float>(frameCount - 1))
			: event.frame;

		// An event is crossed when the cursor moves past it during this update.
		// If currentTicks is lower than previousTicks, the animation wrapped from
		// the end back to the beginning, so the comparison spans both ranges.
		const bool crossed = previousTicks <= currentTicks
			? (eventTicks > previousTicks && eventTicks <= currentTicks)
			: (eventTicks > previousTicks || eventTicks <= currentTicks);
		if (crossed)
			PlayEvent(event, stateVolume);
	}
}

void Sounds::PlayEvent(const Event& event, float stateVolume)
{
	const float effectiveVolume = event.volume * std::clamp(stateVolume, 0.0f, 100.0f) / 100.0f;
	const auto resolveAssetPath = [](const std::string& relativePath)
	{
		const std::string normalizedPath = relativePath.rfind("assets/", 0) == 0
			? relativePath.substr(std::string("assets/").size()) : relativePath;
		const std::filesystem::path requested(normalizedPath);
		if (requested.is_absolute())
			return requested;
		if (Root::HasCurrent() && !Root::Current().Projects().CurrentProjectPath().empty())
			return Root::Current().Projects().ProjectAssetsDirectory() / requested;
		return std::filesystem::path("assets") / requested;
	};

	if (!event.randomSample)
	{
		if (!Audio::IsSoundLoaded(event.soundName))
		{
			const std::filesystem::path path = resolveAssetPath(event.soundName);
			if (std::filesystem::exists(path))
				Audio::LoadSound(event.soundName, path.string());
		}
		Audio::PlaySound(event.soundName, effectiveVolume);
		return;
	}

	const std::filesystem::path folder = resolveAssetPath(event.soundName);
	std::vector<std::filesystem::path> samples;
	std::error_code error;
	if (!std::filesystem::is_directory(folder, error))
		return;
	for (const auto& entry : std::filesystem::directory_iterator(folder, error))
	{
		if (error || !entry.is_regular_file()) continue;
		const std::string extension = entry.path().extension().string();
		if (extension == ".wav" || extension == ".mp3" || extension == ".ogg" || extension == ".flac")
			samples.push_back(entry.path());
	}
	if (samples.empty()) return;

	static std::mt19937 generator(std::random_device{}());
	const auto selected = samples[std::uniform_int_distribution<std::size_t>(0, samples.size() - 1)(generator)];
	const std::string soundName = std::filesystem::relative(selected, "assets").generic_string();
	if (!Audio::IsSoundLoaded(soundName))
		Audio::LoadSound(soundName, std::filesystem::absolute(selected).string());
	Audio::PlaySound(soundName, effectiveVolume);
}

void Sounds::PlayAtStateStart(const std::string& state, bool editorPreview, float stateVolume)
{
	if (!Root::Current().State().IsGameMode() && !editorPreview)
	{
		return;
	}

	// Frame numbers in the editor are one-based. Trigger every event assigned
	// to frame 1 immediately when the state becomes active, before the first
	// animator update can move the cursor past the start of the clip.
	for (const Event& event : EventsFor(state))
	{
		if (event.frame > 1.0f)
		{
			continue;
		}

		PlayEvent(event, stateVolume);
	}
}

