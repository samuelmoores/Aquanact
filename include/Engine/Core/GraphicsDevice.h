#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class Camera;
class Frustum;
class LightingManager;
class Window;
struct RenderCommand;
struct ParticleRenderCommand;

enum class GraphicsBackend
{
	OpenGL
};

class GraphicsDevice {
public:
	struct GpuSceneTiming {
		std::uint64_t frame;
		double milliseconds;
	};

	struct FrameStats {
		static constexpr std::size_t MaxPointLights = 8;
		static constexpr std::size_t MaxSpotLights = 8;
		std::size_t mainDrawCalls = 0;
		std::size_t mainDrawCallsSavedByBatching = 0;
		std::size_t shadowDrawCalls = 0;
		std::size_t directionalShadowDrawCalls = 0;
		std::array<std::size_t, MaxPointLights> pointShadowDrawCalls{};
		std::array<std::size_t, MaxSpotLights> spotShadowDrawCalls{};
		std::uint64_t mainTriangles = 0;
		std::uint64_t shadowTriangles = 0;
		std::uint64_t directionalShadowTriangles = 0;
		std::array<std::uint64_t, MaxPointLights> pointShadowTriangles{};
		std::array<std::uint64_t, MaxSpotLights> spotShadowTriangles{};
		double mainVisibilityTestMs = 0.0;
		double shadowPassMs = 0.0;
	};

	virtual ~GraphicsDevice() = default;

	virtual void startUp(Window& window) = 0;
	virtual void shutDown() = 0;

	virtual void ConfigureDefaultState() = 0;
	virtual void ConfigureGuiState() = 0;
	virtual void BeginFrame() = 0;
	virtual void Clear(float r, float g, float b, float a) = 0;
	virtual void EndFrame() = 0;
	virtual void BeginSceneGpuTiming(std::uint64_t frame) = 0;
	virtual void EndSceneGpuTiming() = 0;
	virtual std::optional<GpuSceneTiming> PollSceneGpuTiming() = 0;
	virtual bool SetSplashTexture(const std::string& path) = 0;
	virtual void RenderShadowMaps(const RenderCommand* commands, std::size_t commandCount,
		const LightingManager& lightingManager) = 0;

	virtual void Draw(const RenderCommand& command, const Camera& camera, const LightingManager& lightingManager) = 0;
	virtual void DrawSelectionOutline(const RenderCommand* commands, std::size_t commandCount,
		unsigned int selectedEntityId, int selectedSubmeshIndex, const Camera& camera) = 0;
	virtual void DrawParticles(const ParticleRenderCommand* commands, std::size_t commandCount,
		const Camera& camera, const LightingManager& lightingManager) = 0;
	virtual void DrawCulled(const RenderCommand& command, const Camera& camera,
		const LightingManager& lightingManager, const Frustum& frustum,
		std::size_t& visibleSubMeshes, std::size_t& culledSubMeshes) = 0;
	virtual const FrameStats& Stats() const = 0;
};

std::unique_ptr<GraphicsDevice> CreateGraphicsDevice(GraphicsBackend backend);

