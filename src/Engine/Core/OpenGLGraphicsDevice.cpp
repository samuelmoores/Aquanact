#include "Engine/Core/OpenGLGraphicsDevice.h"

#include "Engine/Core/OpenGLGraphics.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/RenderCommand.h"
#include "Engine/Core/Camera.h"
#include "Engine/Core/Mesh.h"
#include "Engine/Core/ShaderProgram.h"
#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/Frustum.h"
#include "Engine/Core/StbImage.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Debug.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

std::unique_ptr<GraphicsDevice> CreateGraphicsDevice(GraphicsBackend backend)
{
	switch (backend)
	{
	case GraphicsBackend::OpenGL:
		return std::make_unique<OpenGLGraphicsDevice>();
	}
	throw std::invalid_argument("Unsupported graphics backend");
}

namespace {
	constexpr int DirectionalShadowMapResolution = 2048;
	constexpr int PointShadowMapResolution = 512;
	constexpr int SpotShadowMapResolution = 1024;
	// Material roughness is bound to unit 3 by Mesh::Bind. Keep the directional
	// depth map on its own unit so binding a material cannot replace it.
	constexpr int DirectionalShadowTextureUnit = 12;
	constexpr int SpotShadowTextureUnit = 14;
	constexpr int FirstPointShadowTextureUnit = 4;
	constexpr int SplashTextureUnit = 5;
	void SetDepthOnlyFramebufferBuffers()
	{
#ifdef __EMSCRIPTEN__
		const GLenum noColorBuffers[] = { GL_NONE };
		glDrawBuffers(1, noColorBuffers);
#else
		glDrawBuffer(GL_NONE);
#endif
		glReadBuffer(GL_NONE);
	}

	int FirstBuffer(const RenderCommand& command)
	{
		return command.subMeshIndex >= 0 ? command.subMeshIndex : 0;
	}

	int BufferEnd(const RenderCommand& command)
	{
		return command.subMeshIndex >= 0
			? std::min(command.subMeshIndex + 1, command.mesh->NumBuffers())
			: command.mesh->NumBuffers();
	}

	bool SubMeshVisible(const RenderCommand& command, int subMeshIndex, const Frustum& localFrustum)
	{
		return localFrustum.IntersectsAabb(
			command.mesh->SubMeshMinBounds(subMeshIndex),
			command.mesh->SubMeshMaxBounds(subMeshIndex));
	}

	glm::mat4 AiToGlm(const aiMatrix4x4& aiMat)
	{
		glm::mat4 result;
		result[0][0] = aiMat.a1; result[1][0] = aiMat.a2; result[2][0] = aiMat.a3; result[3][0] = aiMat.a4;
		result[0][1] = aiMat.b1; result[1][1] = aiMat.b2; result[2][1] = aiMat.b3; result[3][1] = aiMat.b4;
		result[0][2] = aiMat.c1; result[1][2] = aiMat.c2; result[2][2] = aiMat.c3; result[3][2] = aiMat.c4;
		result[0][3] = aiMat.d1; result[1][3] = aiMat.d2; result[2][3] = aiMat.d3; result[3][3] = aiMat.d4;
		return result;
	}

	void UploadSkinning(const RenderCommand& command, const ShaderProgram* shader)
	{
		shader->setUniform("skinned", command.isSkinned);
		if (!command.isSkinned)
		{
			return;
		}

		const Skeleton& pose = command.skinningPose ? *command.skinningPose : command.mesh->GetSkeleton();
		const auto& assimpTransforms = pose.finalTransformations;
		std::vector<glm::mat4> glmTransforms;
		glmTransforms.reserve(assimpTransforms.size());
		for (const aiMatrix4x4& aiMat : assimpTransforms)
		{
			glmTransforms.push_back(AiToGlm(aiMat));
		}
		shader->setUniform("finalBones", glmTransforms);
	}

	void DrawShadowCasters(const RenderCommand* commands, std::size_t commandCount, const ShaderProgram* shader,
		const glm::mat4* lightViewProjection, std::size_t& drawCalls, std::uint64_t& triangles)
	{
		for (std::size_t commandIndex = 0; commandIndex < commandCount; ++commandIndex)
		{
			const RenderCommand& command = commands[commandIndex];
			if (!command.mesh)
			{
				continue;
			}

			shader->setUniform("model", command.modelMatrix);
			shader->setUniform("baseTexture", 0);
			UploadSkinning(command, shader);
			const Frustum localLightFrustum = lightViewProjection
				? Frustum::FromViewProjection(*lightViewProjection * command.modelMatrix)
				: Frustum{};
			for (int bufferIndex = FirstBuffer(command); bufferIndex < BufferEnd(command); ++bufferIndex)
			{
				if (!command.mesh->CastsShadow(bufferIndex))
					continue;
				// Animated bind-pose bounds are not conservative, so only static
				// submeshes participate in shadow-frustum culling.
				if (lightViewProjection && !command.isSkinned &&
					!SubMeshVisible(command, bufferIndex, localLightFrustum))
				{
					continue;
				}
				shader->setUniform("hasBaseTexture",
					command.mesh->HasColorTexture(bufferIndex) && command.mesh->ColorTextureEnabled(bufferIndex));
				shader->setUniform("materialOpacity", command.mesh->GetMaterial(bufferIndex).baseColor.a);
				command.mesh->Bind(bufferIndex);
				glDrawElements(GL_TRIANGLES, command.mesh->FacesSize(bufferIndex), GL_UNSIGNED_INT,
					reinterpret_cast<void*>(static_cast<uintptr_t>(command.mesh->FacesOffset(bufferIndex) * sizeof(uint32_t))));
				++drawCalls;
				triangles += static_cast<std::uint64_t>(command.mesh->FacesSize(bufferIndex)) / 3u;
				command.mesh->UnBind();
			}
		}
	}

	bool SceneBounds(const RenderCommand* commands, std::size_t commandCount, glm::vec3& minBounds, glm::vec3& maxBounds)
	{
		minBounds = glm::vec3(std::numeric_limits<float>::max());
		maxBounds = glm::vec3(std::numeric_limits<float>::lowest());
		bool foundBounds = false;
		for (std::size_t commandIndex = 0; commandIndex < commandCount; ++commandIndex)
		{
			const RenderCommand& command = commands[commandIndex];
			if (!command.mesh)
			{
				continue;
			}

			const glm::vec3 localMin = command.subMeshIndex >= 0
				? command.mesh->SubMeshMinBounds(command.subMeshIndex) : command.mesh->LocalMinBounds();
			const glm::vec3 localMax = command.subMeshIndex >= 0
				? command.mesh->SubMeshMaxBounds(command.subMeshIndex) : command.mesh->LocalMaxBounds();
			for (int x = 0; x < 2; ++x)
			{
				for (int y = 0; y < 2; ++y)
				{
					for (int z = 0; z < 2; ++z)
					{
						const glm::vec3 localCorner(
							x ? localMax.x : localMin.x,
							y ? localMax.y : localMin.y,
							z ? localMax.z : localMin.z);
						const glm::vec3 worldCorner = glm::vec3(command.modelMatrix * glm::vec4(localCorner, 1.0f));
						if (!std::isfinite(worldCorner.x) || !std::isfinite(worldCorner.y) || !std::isfinite(worldCorner.z))
						{
							continue;
						}
						minBounds = glm::min(minBounds, worldCorner);
						maxBounds = glm::max(maxBounds, worldCorner);
						foundBounds = true;
					}
				}
			}
		}
		return foundBounds;
	}
}

void OpenGLGraphicsDevice::startUp(Window& window)
{
	if (m_initialized) {
		return;
	}

	m_window = &window;
	startUp();
}

void OpenGLGraphicsDevice::startUp()
{
	if (m_initialized || !m_window) {
		return;
	}

	if (!m_platform)
	{
		m_platform = std::make_unique<OpenGLGraphics>();
	}
	m_platform->startUp(*m_window);
	InitializeShadowMap();
	m_particleShader = std::make_unique<ShaderProgram>();
	m_particleShader->load("shaders/particle.vert", "shaders/particle.frag");
	try
	{
		StbImage splashImage;
		splashImage.loadFromFile("spritesheets/rain splash.png");
		if (splashImage.getWidth() != 80 || splashImage.getHeight() != 16)
			throw std::runtime_error("expected an 80x16 sheet with five 16x16 frames");
		glGenTextures(1, &m_particleSplashTexture);
		glBindTexture(GL_TEXTURE_2D, m_particleSplashTexture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, splashImage.getWidth(), splashImage.getHeight(),
			0, GL_RGBA, GL_UNSIGNED_BYTE, splashImage.getData());
		glBindTexture(GL_TEXTURE_2D, 0);
	}
	catch (const std::exception& exception)
	{
		m_particleSplashTexture = 0;
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning, "ParticleTexture",
			std::string("Could not load splash sprite sheet: ") + exception.what());
	}
	glGenVertexArrays(1, &m_particleVao);
	glGenBuffers(1, &m_particleVbo);
	glBindVertexArray(m_particleVao);
	glBindBuffer(GL_ARRAY_BUFFER, m_particleVbo);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, position)));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, color)));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, size)));
	glEnableVertexAttribArray(3);
	glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, age)));
	glEnableVertexAttribArray(4);
	glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, lifetime)));
	glEnableVertexAttribArray(5);
	glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(ParticleInstance), reinterpret_cast<void*>(offsetof(ParticleInstance, shapeVariation)));
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	const uint32_t particleProgram = m_particleShader->GetID();
	m_particleModelUniform = glGetUniformLocation(particleProgram, "model");
	m_particleViewUniform = glGetUniformLocation(particleProgram, "view");
	m_particleProjectionUniform = glGetUniformLocation(particleProgram, "projection");
	m_particleViewportSizeUniform = glGetUniformLocation(particleProgram, "viewportSize");
	m_particleVisualShapeUniform = glGetUniformLocation(particleProgram, "particleVisualShape");
	m_particleSplashTextureUniform = glGetUniformLocation(particleProgram, "splashTexture");
	m_particleSplashBrightnessUniform = glGetUniformLocation(particleProgram, "splashBrightness");
	m_particleSplashOpacityUniform = glGetUniformLocation(particleProgram, "splashOpacity");
	if (m_particleSplashTextureUniform >= 0)
	{
		glUseProgram(particleProgram);
		glUniform1i(m_particleSplashTextureUniform, SplashTextureUnit);
		glUseProgram(0);
	}
	m_initialized = true;
}

bool OpenGLGraphicsDevice::SetSplashTexture(const std::string& path)
{
	try
	{
		StbImage image;
		image.loadFromFile(path);
		if (image.getWidth() != 80 || image.getHeight() != 16)
			return false;

		uint32_t texture = 0;
		glGenTextures(1, &texture);
		glBindTexture(GL_TEXTURE_2D, texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.getWidth(), image.getHeight(),
			0, GL_RGBA, GL_UNSIGNED_BYTE, image.getData());
		glBindTexture(GL_TEXTURE_2D, 0);
		if (m_particleSplashTexture != 0)
			glDeleteTextures(1, &m_particleSplashTexture);
		m_particleSplashTexture = texture;
		return true;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

void OpenGLGraphicsDevice::InitializeShadowMap()
{
	m_shadowShader = std::make_unique<ShaderProgram>();
	m_shadowShader->load("shaders/shadow_depth.vert", "shaders/shadow_depth.frag");
	m_pointShadowShader = std::make_unique<ShaderProgram>();
	m_pointShadowShader->load("shaders/point_shadow_depth.vert", "shaders/point_shadow_depth.frag");
#ifdef AQUANACT_EDITOR
	m_selectionOutlineShader = std::make_unique<ShaderProgram>();
	m_selectionOutlineShader->load("shaders/selection_outline.vert", "shaders/selection_outline.frag");
#endif

	glGenFramebuffers(1, &m_shadowFramebuffer);
	glGenTextures(1, &m_shadowDepthTexture);
	glBindTexture(GL_TEXTURE_2D, m_shadowDepthTexture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, DirectionalShadowMapResolution, DirectionalShadowMapResolution, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
#ifdef __EMSCRIPTEN__
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#else
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
	const float borderColor[] = { 1.0f, 1.0f, 1.0f, 1.0f };
	glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderColor);
#endif

	glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFramebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadowDepthTexture, 0);
	SetDepthOnlyFramebufferBuffers();
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		ReleaseShadowMap();
		throw std::runtime_error("Failed to create directional shadow framebuffer");
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, 0);

	glGenFramebuffers(1, &m_pointShadowFramebuffer);
	for (uint32_t& texture : m_pointShadowDepthTextures)
	{
		glGenTextures(1, &texture);
		glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
		for (int face = 0; face < 6; ++face)
		{
			glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_DEPTH_COMPONENT24,
				PointShadowMapResolution, PointShadowMapResolution, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
		}
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

		glBindFramebuffer(GL_FRAMEBUFFER, m_pointShadowFramebuffer);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_CUBE_MAP_POSITIVE_X, texture, 0);
		SetDepthOnlyFramebufferBuffers();
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			ReleaseShadowMap();
			throw std::runtime_error("Failed to create point-light shadow framebuffer");
		}
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	// Point-shadow PCF crosses cubemap faces. Seamless sampling prevents visible
	// face-edge curves where adjacent depth faces meet.
#ifndef __EMSCRIPTEN__
	glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
#endif
	m_pointShadowFarPlanes.fill(1.0f);
	m_pointShadowMapsReady.fill(false);

	glGenFramebuffers(1, &m_spotShadowFramebuffer);
	glGenTextures(1, &m_spotShadowDepthTextureArray);
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_spotShadowDepthTextureArray);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24,
		SpotShadowMapResolution, SpotShadowMapResolution, LightingManager::MaxSpotLights,
		0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
#ifdef __EMSCRIPTEN__
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
#else
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
	glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, borderColor);
#endif
	glBindFramebuffer(GL_FRAMEBUFFER, m_spotShadowFramebuffer);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, m_spotShadowDepthTextureArray, 0, 0);
	SetDepthOnlyFramebufferBuffers();
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		ReleaseShadowMap();
		throw std::runtime_error("Failed to create spot-light shadow framebuffer");
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
	m_spotShadowMatrices.fill(glm::mat4(1.0f));
	m_spotShadowMapsReady.fill(false);
}

void OpenGLGraphicsDevice::ReleaseShadowMap()
{
	if (m_shadowDepthTexture != 0)
	{
		glDeleteTextures(1, &m_shadowDepthTexture);
		m_shadowDepthTexture = 0;
	}
	if (m_shadowFramebuffer != 0)
	{
		glDeleteFramebuffers(1, &m_shadowFramebuffer);
		m_shadowFramebuffer = 0;
	}
	for (uint32_t& texture : m_pointShadowDepthTextures)
	{
		if (texture != 0)
		{
			glDeleteTextures(1, &texture);
			texture = 0;
		}
	}
	if (m_pointShadowFramebuffer != 0)
	{
		glDeleteFramebuffers(1, &m_pointShadowFramebuffer);
		m_pointShadowFramebuffer = 0;
	}
	if (m_spotShadowDepthTextureArray != 0)
	{
		glDeleteTextures(1, &m_spotShadowDepthTextureArray);
		m_spotShadowDepthTextureArray = 0;
	}
	if (m_spotShadowFramebuffer != 0)
	{
		glDeleteFramebuffers(1, &m_spotShadowFramebuffer);
		m_spotShadowFramebuffer = 0;
	}
	m_shadowShader.reset();
	m_pointShadowShader.reset();
	m_selectionOutlineShader.reset();
	m_particleShader.reset();
	if (m_particleVbo != 0) glDeleteBuffers(1, &m_particleVbo);
	if (m_particleVao != 0) glDeleteVertexArrays(1, &m_particleVao);
	m_particleVbo = 0;
	m_particleVao = 0;
	m_particleModelUniform = -1;
	m_particleViewUniform = -1;
	m_particleProjectionUniform = -1;
	m_particleViewportSizeUniform = -1;
	m_particleVisualShapeUniform = -1;
	m_particleSplashTextureUniform = -1;
	m_particleSplashBrightnessUniform = -1;
	m_particleSplashOpacityUniform = -1;
	if (m_particleSplashTexture != 0) glDeleteTextures(1, &m_particleSplashTexture);
	m_particleSplashTexture = 0;
	m_shadowMapReady = false;
	m_pointShadowMapsReady.fill(false);
	m_pointShadowFarPlanes.fill(1.0f);
	m_spotShadowMapsReady.fill(false);
	m_spotShadowMatrices.fill(glm::mat4(1.0f));
}

void OpenGLGraphicsDevice::shutDown()
{
	for (SceneQuery& query : m_sceneQueries)
	{
		if (query.id != 0)
			glDeleteQueries(1, &query.id);
		query = {};
	}
	m_sceneQueryRead = 0;
	m_sceneQueriesPending = 0;
	m_sceneQueryActive = false;
	ReleaseShadowMap();
	if (m_platform)
	{
		m_platform->shutDown();
		m_platform.reset();
	}

	m_window = nullptr;
	m_initialized = false;
}

OpenGLGraphicsDevice::~OpenGLGraphicsDevice()
{
	shutDown();
}

void OpenGLGraphicsDevice::BeginFrame()
{
	m_frameStats = {};
	if (m_platform)
	{
		// Make the window's context current and update the viewport before any draw calls.
		m_platform->MakeCurrent();
		m_platform->UpdateViewport();
	}
}

void OpenGLGraphicsDevice::Clear(float r, float g, float b, float a)
{
	glClearColor(r, g, b, a);
	// Selection rendering temporarily sets the stencil write mask to zero.
	// Restore it before clearing so stale outlines cannot survive into the next
	// camera frame.
	glStencilMask(0xFF);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

void OpenGLGraphicsDevice::EndFrame()
{
	if (m_platform && m_platform->IsInitialized())
	{
		m_platform->SwapBuffers();
	}
}

void OpenGLGraphicsDevice::BeginSceneGpuTiming(std::uint64_t frame)
{
#ifndef __EMSCRIPTEN__
	if (!GLAD_GL_VERSION_3_3 || !glGetQueryObjectui64v ||
		m_sceneQueriesPending == m_sceneQueries.size() || m_sceneQueryActive)
		return;

	SceneQuery& query = m_sceneQueries[(m_sceneQueryRead + m_sceneQueriesPending) % m_sceneQueries.size()];
	if (query.id == 0)
		glGenQueries(1, &query.id);
	if (query.id == 0)
		return;
	query.frame = frame;
	glBeginQuery(GL_TIME_ELAPSED, query.id);
	m_sceneQueryActive = true;
#else
	(void)frame;
#endif
}

void OpenGLGraphicsDevice::EndSceneGpuTiming()
{
#ifndef __EMSCRIPTEN__
	if (!m_sceneQueryActive)
		return;
	glEndQuery(GL_TIME_ELAPSED);
	m_sceneQueryActive = false;
	++m_sceneQueriesPending;
#endif
}

std::optional<GraphicsDevice::GpuSceneTiming> OpenGLGraphicsDevice::PollSceneGpuTiming()
{
#ifndef __EMSCRIPTEN__
	if (m_sceneQueriesPending != 0)
	{
		const SceneQuery& query = m_sceneQueries[m_sceneQueryRead];
		GLuint ready = GL_FALSE;
		glGetQueryObjectuiv(query.id, GL_QUERY_RESULT_AVAILABLE, &ready);
		if (ready == GL_TRUE)
		{
			GLuint64 elapsedNanoseconds = 0;
			glGetQueryObjectui64v(query.id, GL_QUERY_RESULT, &elapsedNanoseconds);
			m_sceneQueryRead = (m_sceneQueryRead + 1) % m_sceneQueries.size();
			--m_sceneQueriesPending;
			return GpuSceneTiming{ query.frame, static_cast<double>(elapsedNanoseconds) / 1000000.0 };
		}
	}
#endif
	return std::nullopt;
}

void OpenGLGraphicsDevice::ConfigureDefaultState()
{
	if (m_platform)
	{
		// Used by the scene renderer and 3D content.
		m_platform->ConfigureDefaultState();
	}
}

void OpenGLGraphicsDevice::ConfigureGuiState()
{
	if (m_platform)
	{
		// Used by the GUI overlay after the scene pass has finished.
		m_platform->ConfigureGuiState();
	}
}

void OpenGLGraphicsDevice::RenderShadowMaps(const RenderCommand* commands, std::size_t commandCount, const LightingManager& lightingManager)
{
	const auto shadowPassStart = std::chrono::high_resolution_clock::now();
	m_shadowMapReady = false;
	m_pointShadowMapsReady.fill(false);
	m_spotShadowMapsReady.fill(false);
	if (!lightingManager.ShadowsEnabled() || !commands || commandCount == 0)
	{
		m_frameStats.shadowPassMs = 0.0;
		return;
	}

	bool renderedAnyShadowMap = false;
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(2.0f, 4.0f);

	if (lightingManager.SunLight().castsShadows && m_shadowShader && m_shadowFramebuffer != 0)
	{
		glm::vec3 minBounds;
		glm::vec3 maxBounds;
		if (SceneBounds(commands, commandCount, minBounds, maxBounds))
		{
			const glm::vec3 sceneCenter = (minBounds + maxBounds) * 0.5f;
			const float sceneExtent = std::max(glm::length(maxBounds - minBounds) * 0.55f, 10.0f);
			glm::vec3 lightDirection = lightingManager.SunLight().direction;
			if (glm::length(lightDirection) <= 0.0001f)
			{
				lightDirection = glm::vec3(-0.3f, -1.0f, 0.2f);
			}
			lightDirection = glm::normalize(lightDirection);
			const glm::vec3 lightPosition = sceneCenter - lightDirection * (sceneExtent * 2.0f);
			const glm::vec3 lightUp = std::abs(glm::dot(lightDirection, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.98f
				? glm::vec3(0.0f, 0.0f, 1.0f)
				: glm::vec3(0.0f, 1.0f, 0.0f);
			const glm::mat4 lightView = glm::lookAt(lightPosition, sceneCenter, lightUp);
			glm::vec3 lightMin(std::numeric_limits<float>::max());
			glm::vec3 lightMax(std::numeric_limits<float>::lowest());
			for (int x = 0; x < 2; ++x)
			{
				for (int y = 0; y < 2; ++y)
				{
					for (int z = 0; z < 2; ++z)
					{
						const glm::vec3 worldCorner(
							x ? maxBounds.x : minBounds.x,
							y ? maxBounds.y : minBounds.y,
							z ? maxBounds.z : minBounds.z);
						const glm::vec3 lightCorner = glm::vec3(lightView * glm::vec4(worldCorner, 1.0f));
						lightMin = glm::min(lightMin, lightCorner);
						lightMax = glm::max(lightMax, lightCorner);
					}
				}
			}
			const float shadowPadding = std::max(std::max(lightMax.x - lightMin.x, lightMax.y - lightMin.y) * 0.02f, 0.5f);
			const float nearPlane = std::max(0.1f, -lightMax.z - shadowPadding);
			const float farPlane = std::max(nearPlane + 1.0f, -lightMin.z + shadowPadding);
			const glm::mat4 lightProjection = glm::ortho(
				lightMin.x - shadowPadding, lightMax.x + shadowPadding,
				lightMin.y - shadowPadding, lightMax.y + shadowPadding,
				nearPlane, farPlane);
			m_lightSpaceMatrix = lightProjection * lightView;

			glViewport(0, 0, DirectionalShadowMapResolution, DirectionalShadowMapResolution);
			glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFramebuffer);
			glClear(GL_DEPTH_BUFFER_BIT);
			m_shadowShader->activate();
			m_shadowShader->setUniform("lightSpaceMatrix", m_lightSpaceMatrix);
			DrawShadowCasters(commands, commandCount, m_shadowShader.get(), &m_lightSpaceMatrix,
				m_frameStats.directionalShadowDrawCalls, m_frameStats.directionalShadowTriangles);
			m_shadowMapReady = true;
			renderedAnyShadowMap = true;
		}
	}

	if (m_pointShadowShader && m_pointShadowFramebuffer != 0)
	{
		static const std::array<glm::vec3, 6> faceDirections = {
			glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(-1.0f, 0.0f, 0.0f),
			glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f),
			glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, -1.0f)
		};
		static const std::array<glm::vec3, 6> faceUpDirections = {
			glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f),
			glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, -1.0f),
			glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f)
		};

		const int pointLightCount = std::min(static_cast<int>(lightingManager.PointLights().size()), LightingManager::MaxPointLights);
		for (int lightIndex = 0; lightIndex < pointLightCount; ++lightIndex)
		{
			const PointLight& pointLight = lightingManager.PointLights()[lightIndex];
			if (!pointLight.castsShadows || pointLight.intensity <= 0.0f || m_pointShadowDepthTextures[lightIndex] == 0)
			{
				continue;
			}

			const float farPlane = std::max(pointLight.radius, 1.0f);
			const glm::mat4 shadowProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.01f, farPlane);
			m_pointShadowFarPlanes[lightIndex] = farPlane;

			glViewport(0, 0, PointShadowMapResolution, PointShadowMapResolution);
			glBindFramebuffer(GL_FRAMEBUFFER, m_pointShadowFramebuffer);
			m_pointShadowShader->activate();
			m_pointShadowShader->setUniform("lightPosition", pointLight.position);
			m_pointShadowShader->setUniform("farPlane", farPlane);
			for (int face = 0; face < 6; ++face)
			{
				glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
					m_pointShadowDepthTextures[lightIndex], 0);
				glClear(GL_DEPTH_BUFFER_BIT);
				const glm::mat4 shadowView = glm::lookAt(
					pointLight.position,
					pointLight.position + faceDirections[face],
					faceUpDirections[face]);
				const glm::mat4 shadowMatrix = shadowProjection * shadowView;
				m_pointShadowShader->setUniform("shadowMatrix", shadowMatrix);
				DrawShadowCasters(commands, commandCount, m_pointShadowShader.get(), &shadowMatrix,
					m_frameStats.pointShadowDrawCalls[lightIndex],
					m_frameStats.pointShadowTriangles[lightIndex]);
			}
			m_pointShadowMapsReady[lightIndex] = true;
			renderedAnyShadowMap = true;
		}
	}

	if (m_pointShadowShader && m_spotShadowFramebuffer != 0 && m_spotShadowDepthTextureArray != 0)
	{
		const int spotLightCount = std::min(static_cast<int>(lightingManager.SpotLights().size()), LightingManager::MaxSpotLights);
		for (int lightIndex = 0; lightIndex < spotLightCount; ++lightIndex)
		{
			const SpotLight& spotLight = lightingManager.SpotLights()[static_cast<std::size_t>(lightIndex)];
			if (!spotLight.castsShadows || spotLight.intensity <= 0.0f)
				continue;

			const glm::vec3 direction = glm::length(spotLight.direction) > 0.001f
				? glm::normalize(spotLight.direction) : glm::vec3(0.0f, -1.0f, 0.0f);
			const glm::vec3 up = std::abs(glm::dot(direction, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.98f
				? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			const float farPlane = std::max(spotLight.radius, 1.0f);
			const float fieldOfView = glm::radians(glm::clamp(spotLight.outerAngle * 2.0f, 1.0f, 178.0f));
			const glm::mat4 projection = glm::perspective(fieldOfView, 1.0f, 0.1f, farPlane);
			const glm::mat4 view = glm::lookAt(spotLight.position, spotLight.position + direction, up);
			const glm::mat4 shadowMatrix = projection * view;
			m_spotShadowMatrices[static_cast<std::size_t>(lightIndex)] = shadowMatrix;

			glViewport(0, 0, SpotShadowMapResolution, SpotShadowMapResolution);
			glBindFramebuffer(GL_FRAMEBUFFER, m_spotShadowFramebuffer);
			glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
				m_spotShadowDepthTextureArray, 0, lightIndex);
			glClear(GL_DEPTH_BUFFER_BIT);
			m_pointShadowShader->activate();
			m_pointShadowShader->setUniform("shadowMatrix", shadowMatrix);
			m_pointShadowShader->setUniform("lightPosition", spotLight.position);
			m_pointShadowShader->setUniform("farPlane", farPlane);
			DrawShadowCasters(commands, commandCount, m_pointShadowShader.get(), &shadowMatrix,
				m_frameStats.spotShadowDrawCalls[static_cast<std::size_t>(lightIndex)],
				m_frameStats.spotShadowTriangles[static_cast<std::size_t>(lightIndex)]);
			m_spotShadowMapsReady[static_cast<std::size_t>(lightIndex)] = true;
			renderedAnyShadowMap = true;
		}
	}
	glDisable(GL_POLYGON_OFFSET_FILL);
	if (renderedAnyShadowMap)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		if (m_platform)
		{
			m_platform->UpdateViewport();
			m_platform->ConfigureDefaultState();
		}
	}
	m_frameStats.shadowDrawCalls = m_frameStats.directionalShadowDrawCalls;
	m_frameStats.shadowTriangles = m_frameStats.directionalShadowTriangles;
	for (int lightIndex = 0; lightIndex < LightingManager::MaxPointLights; ++lightIndex)
	{
		m_frameStats.shadowDrawCalls += m_frameStats.pointShadowDrawCalls[lightIndex];
		m_frameStats.shadowTriangles += m_frameStats.pointShadowTriangles[lightIndex];
	}
	for (int lightIndex = 0; lightIndex < LightingManager::MaxSpotLights; ++lightIndex)
	{
		m_frameStats.shadowDrawCalls += m_frameStats.spotShadowDrawCalls[lightIndex];
		m_frameStats.shadowTriangles += m_frameStats.spotShadowTriangles[lightIndex];
	}
	m_frameStats.shadowPassMs = std::chrono::duration<double, std::milli>(
		std::chrono::high_resolution_clock::now() - shadowPassStart).count();
}

void OpenGLGraphicsDevice::Draw(const RenderCommand& command, const Camera& camera, const LightingManager& lightingManager)
{
	DrawInternal(command, camera, lightingManager, nullptr, nullptr, nullptr);
}

void OpenGLGraphicsDevice::DrawParticles(const ParticleRenderCommand* commands, std::size_t commandCount,
	const Camera& camera, const LightingManager& lightingManager)
{
	if (!m_particleShader || !commands || commandCount == 0) return;

	std::size_t totalParticleCount = 0;
	for (std::size_t commandIndex = 0; commandIndex < commandCount; ++commandIndex)
	{
		if (commands[commandIndex].particles)
			totalParticleCount += commands[commandIndex].particles->size();
	}
	if (totalParticleCount == 0) return;

	m_particleShader->activate();
	const glm::mat4 view = camera.GetViewMatrix();
	const glm::mat4 projection = camera.GetProjectionMatrix();
	if (m_particleViewUniform >= 0)
		glUniformMatrix4fv(m_particleViewUniform, 1, GL_FALSE, &view[0][0]);
	if (m_particleProjectionUniform >= 0)
		glUniformMatrix4fv(m_particleProjectionUniform, 1, GL_FALSE, &projection[0][0]);
	if (m_particleViewportSizeUniform >= 0)
		glUniform2f(m_particleViewportSizeUniform,
			static_cast<float>(m_platform ? m_platform->ViewportWidth() : 1),
			static_cast<float>(m_platform ? m_platform->ViewportHeight() : 1));
	const DirectionalLight& sun = lightingManager.SunLight();
	m_particleShader->setUniform("sunLight.direction", sun.direction);
	m_particleShader->setUniform("sunLight.color", sun.color);
	m_particleShader->setUniform("sunLight.intensity", sun.intensity);
	m_particleShader->setUniform("sunLight.ambient", sun.ambient);
	const int pointLightCount = static_cast<int>(std::min<std::size_t>(
		lightingManager.PointLights().size(), LightingManager::MaxPointLights));
	m_particleShader->setUniform("pointLightCount", pointLightCount);
	for (int lightIndex = 0; lightIndex < pointLightCount; ++lightIndex)
	{
		const PointLight& pointLight = lightingManager.PointLights()[static_cast<std::size_t>(lightIndex)];
		const std::string prefix = "pointLights[" + std::to_string(lightIndex) + "].";
		m_particleShader->setUniform(prefix + "position", pointLight.position);
		m_particleShader->setUniform(prefix + "color", pointLight.color);
		m_particleShader->setUniform(prefix + "intensity", pointLight.intensity);
		m_particleShader->setUniform(prefix + "radius", pointLight.radius);
		m_particleShader->setUniform(prefix + "radiusFade", pointLight.radiusFade);
		m_particleShader->setUniform(prefix + "constant", pointLight.constant);
		m_particleShader->setUniform(prefix + "linear", pointLight.linear);
		m_particleShader->setUniform(prefix + "quadratic", pointLight.quadratic);
	}
	const int spotLightCount = static_cast<int>(std::min<std::size_t>(
		lightingManager.SpotLights().size(), LightingManager::MaxSpotLights));
	m_particleShader->setUniform("spotLightCount", spotLightCount);
	for (int lightIndex = 0; lightIndex < spotLightCount; ++lightIndex)
	{
		const SpotLight& spotLight = lightingManager.SpotLights()[static_cast<std::size_t>(lightIndex)];
		const std::string prefix = "spotLights[" + std::to_string(lightIndex) + "].";
		const glm::vec3 direction = glm::length(spotLight.direction) > 0.001f
			? glm::normalize(spotLight.direction) : glm::vec3(0.0f, -1.0f, 0.0f);
		m_particleShader->setUniform(prefix + "position", spotLight.position);
		m_particleShader->setUniform(prefix + "direction", direction);
		m_particleShader->setUniform(prefix + "color", spotLight.color);
		m_particleShader->setUniform(prefix + "intensity", spotLight.intensity);
		m_particleShader->setUniform(prefix + "radius", spotLight.radius);
		m_particleShader->setUniform(prefix + "radiusFade", spotLight.radiusFade);
		m_particleShader->setUniform(prefix + "innerCutoff", glm::cos(glm::radians(spotLight.innerAngle)));
		m_particleShader->setUniform(prefix + "outerCutoff", glm::cos(glm::radians(spotLight.outerAngle)));
		m_particleShader->setUniform(prefix + "constant", spotLight.constant);
		m_particleShader->setUniform(prefix + "linear", spotLight.linear);
		m_particleShader->setUniform(prefix + "quadratic", spotLight.quadratic);
	}

	glBindVertexArray(m_particleVao);
	glBindBuffer(GL_ARRAY_BUFFER, m_particleVbo);
	glBufferData(GL_ARRAY_BUFFER,
		static_cast<GLsizeiptr>(totalParticleCount * sizeof(ParticleInstance)),
		nullptr, GL_STREAM_DRAW);

	std::size_t particleOffset = 0;
	for (std::size_t commandIndex = 0; commandIndex < commandCount; ++commandIndex)
	{
		const ParticleRenderCommand& command = commands[commandIndex];
		if (!command.particles || command.particles->empty()) continue;
		const std::size_t uploadSize = command.particles->size() * sizeof(ParticleInstance);
		glBufferSubData(GL_ARRAY_BUFFER,
			static_cast<GLintptr>(particleOffset * sizeof(ParticleInstance)),
			static_cast<GLsizeiptr>(uploadSize), command.particles->data());
		particleOffset += command.particles->size();
	}

	const GLboolean depthMaskWasEnabled = [] { GLboolean value = GL_TRUE; glGetBooleanv(GL_DEPTH_WRITEMASK, &value); return value; }();
	const GLboolean blendWasEnabled = glIsEnabled(GL_BLEND);
	glEnable(GL_BLEND);
	glDepthMask(GL_FALSE);
#ifndef __EMSCRIPTEN__
	glEnable(GL_PROGRAM_POINT_SIZE);
	glEnable(GL_POINT_SPRITE);
#endif
	particleOffset = 0;
	ParticleBlendMode activeBlendMode = static_cast<ParticleBlendMode>(-1);
	for (std::size_t commandIndex = 0; commandIndex < commandCount; ++commandIndex)
	{
		const ParticleRenderCommand& command = commands[commandIndex];
		if (!command.particles || command.particles->empty()) continue;
		if (activeBlendMode != command.blendMode)
		{
			activeBlendMode = command.blendMode;
			if (activeBlendMode == ParticleBlendMode::Alpha)
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			else
				glBlendFunc(GL_SRC_ALPHA, GL_ONE);
		}
		if (m_particleModelUniform >= 0)
			glUniformMatrix4fv(m_particleModelUniform, 1, GL_FALSE, &command.modelMatrix[0][0]);
		if (m_particleSplashBrightnessUniform >= 0)
			glUniform1f(m_particleSplashBrightnessUniform, command.splashBrightness);
		if (m_particleSplashOpacityUniform >= 0)
			glUniform1f(m_particleSplashOpacityUniform, command.splashOpacity);
		if (m_particleVisualShapeUniform >= 0)
		{
			const bool useSplashSprite = command.visualShape == ParticleVisualShape::SplashSpriteSheet &&
				m_particleSplashTexture != 0;
			glUniform1i(m_particleVisualShapeUniform, useSplashSprite
				? static_cast<int>(command.visualShape)
				: static_cast<int>(command.visualShape == ParticleVisualShape::SplashSpriteSheet
					? ParticleVisualShape::SoftCircle : command.visualShape));
			if (useSplashSprite)
			{
				glActiveTexture(GL_TEXTURE0 + SplashTextureUnit);
				glBindTexture(GL_TEXTURE_2D, m_particleSplashTexture);
			}
		}
		glDrawArrays(GL_POINTS, static_cast<GLint>(particleOffset), static_cast<GLsizei>(command.particles->size()));
		particleOffset += command.particles->size();
		++m_frameStats.mainDrawCalls;
	}
	glDisable(GL_POINT_SPRITE);
	glDisable(GL_PROGRAM_POINT_SIZE);
	glDepthMask(depthMaskWasEnabled);
	if (!blendWasEnabled) glDisable(GL_BLEND);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glBindVertexArray(0);
}

void OpenGLGraphicsDevice::DrawCulled(const RenderCommand& command, const Camera& camera,
	const LightingManager& lightingManager, const Frustum& frustum,
	std::size_t& visibleSubMeshes, std::size_t& culledSubMeshes)
{
	DrawInternal(command, camera, lightingManager, &frustum, &visibleSubMeshes, &culledSubMeshes);
}

void OpenGLGraphicsDevice::DrawInternal(const RenderCommand& command, const Camera& camera,
	const LightingManager& lightingManager, const Frustum* frustum,
	std::size_t* visibleSubMeshes, std::size_t* culledSubMeshes)
{
	const auto visibilityStart = std::chrono::steady_clock::now();
	const Frustum localFrustum = frustum
		? Frustum::FromViewProjection(camera.GetProjectionMatrix() * camera.GetViewMatrix() * command.modelMatrix)
		: Frustum{};
	m_visibleMeshDraws.clear();
	const auto appendVisible = [&](int index, uint32_t firstIndex, uint32_t indexCount, bool extendRange)
	{
		if (visibleSubMeshes) ++(*visibleSubMeshes);
		if (extendRange)
		{
			m_visibleMeshDraws.back().indexCount += indexCount;
			++m_frameStats.mainDrawCallsSavedByBatching;
		}
		else
		{
			m_visibleMeshDraws.push_back({index, firstIndex, indexCount});
		}
	};
	const auto* batches = frustum && !command.isSkinned && command.subMeshIndex < 0
		? &command.mesh->StaticDrawBatches() : nullptr;
	if (batches && !batches->empty())
	{
		for (const Mesh::StaticDrawBatch& batch : *batches)
		{
			if (!localFrustum.IntersectsAabb(batch.minBounds, batch.maxBounds))
			{
				if (culledSubMeshes) *culledSubMeshes += batch.submeshes.size();
				continue;
			}
			uint32_t firstIndex = batch.firstIndex;
			bool extendRange = false;
			for (int index : batch.submeshes)
			{
				const uint32_t count = command.mesh->FacesSize(index);
				if (SubMeshVisible(command, index, localFrustum))
				{
					// Consecutive visible submeshes occupy one packed index range.
					appendVisible(index, firstIndex, count, extendRange);
					extendRange = true;
				}
				else
				{
					if (culledSubMeshes) ++(*culledSubMeshes);
					extendRange = false;
				}
				firstIndex += count;
			}
		}
	}
	else
	{
		const int end = BufferEnd(command);
		for (int index = FirstBuffer(command); index < end; ++index)
		{
			if (!frustum || SubMeshVisible(command, index, localFrustum))
				appendVisible(index, command.mesh->FacesOffset(index), command.mesh->FacesSize(index), false);
			else if (culledSubMeshes)
				++(*culledSubMeshes);
		}
	}
	if (frustum)
		m_frameStats.mainVisibilityTestMs += std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - visibilityStart).count();
	if (m_visibleMeshDraws.empty())
		return;

	const GLboolean blendWasEnabled = glIsEnabled(GL_BLEND);
	GLint previousBlendSourceRgb = GL_ONE;
	GLint previousBlendDestinationRgb = GL_ZERO;
	GLint previousBlendSourceAlpha = GL_ONE;
	GLint previousBlendDestinationAlpha = GL_ZERO;
	glGetIntegerv(GL_BLEND_SRC_RGB, &previousBlendSourceRgb);
	glGetIntegerv(GL_BLEND_DST_RGB, &previousBlendDestinationRgb);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &previousBlendSourceAlpha);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &previousBlendDestinationAlpha);
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

	command.shader->activate();
	command.shader->ApplyEditorUniforms();

	command.shader->setUniform("baseTexture", 0);
	command.shader->setUniform("specularTexture", 1);
	command.shader->setUniform("normalTexture", 2);
	command.shader->setUniform("roughnessTexture", 3);
	command.shader->setUniform("heightTexture", 13);
	command.shader->setUniform("shadowMap", DirectionalShadowTextureUnit);
	command.shader->setUniform("spotShadowMap", SpotShadowTextureUnit);

	command.shader->setUniform("model", command.modelMatrix);
	command.shader->setUniform("view", camera.GetViewMatrix());
	command.shader->setUniform("projection", camera.GetProjectionMatrix());
	command.shader->setUniform("skinned", command.isSkinned);
	command.shader->setUniform("viewPos", camera.GetPosition());
	command.shader->setUniform("lightSpaceMatrix", m_lightSpaceMatrix);
	command.shader->setUniform("directionalShadowEnabled",
		lightingManager.ShadowsEnabled() && lightingManager.SunLight().castsShadows && m_shadowMapReady);

	for (int lightIndex = 0; lightIndex < LightingManager::MaxPointLights; ++lightIndex)
	{
		const std::string index = std::to_string(lightIndex);

		const bool lightCastsShadows = lightIndex < static_cast<int>(lightingManager.PointLights().size()) &&
			lightingManager.PointLights()[lightIndex].castsShadows;

		command.shader->setUniform("pointShadowMap" + index, FirstPointShadowTextureUnit + lightIndex);

		command.shader->setUniform("pointShadowReady[" + index + "]",
			lightingManager.ShadowsEnabled() && lightCastsShadows && m_pointShadowMapsReady[lightIndex]);

		command.shader->setUniform("pointShadowFarPlanes[" + index + "]", m_pointShadowFarPlanes[lightIndex]);
	}
	for (int lightIndex = 0; lightIndex < LightingManager::MaxSpotLights; ++lightIndex)
	{
		const std::string index = std::to_string(lightIndex);
		const bool lightCastsShadows = lightIndex < static_cast<int>(lightingManager.SpotLights().size()) &&
			lightingManager.SpotLights()[static_cast<std::size_t>(lightIndex)].castsShadows;
		command.shader->setUniform("spotShadowReady[" + index + "]",
			lightingManager.ShadowsEnabled() && lightCastsShadows && m_spotShadowMapsReady[static_cast<std::size_t>(lightIndex)]);
		command.shader->setUniform("spotLightSpaceMatrices[" + index + "]",
			m_spotShadowMatrices[static_cast<std::size_t>(lightIndex)]);
	}

	lightingManager.ApplyToShader(command.shader);

	UploadSkinning(command, command.shader);
	glActiveTexture(GL_TEXTURE0 + DirectionalShadowTextureUnit);
	glBindTexture(GL_TEXTURE_2D, m_shadowDepthTexture);

	for (int lightIndex = 0; lightIndex < LightingManager::MaxPointLights; ++lightIndex)
	{
		glActiveTexture(GL_TEXTURE0 + FirstPointShadowTextureUnit + lightIndex);
		glBindTexture(GL_TEXTURE_CUBE_MAP, m_pointShadowDepthTextures[lightIndex]);
	}
	glActiveTexture(GL_TEXTURE0 + SpotShadowTextureUnit);
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_spotShadowDepthTextureArray);

	for (const MeshDrawRange& range : m_visibleMeshDraws)
	{
		const int j = range.materialIndex;
		const SubMeshMaterial& mat = command.mesh->GetMaterial(j);
		command.shader->setUniform("materialBaseColor", mat.baseColor);
		command.shader->setUniform("material", mat.phong);
		command.shader->setUniform("ambientColor", mat.ambientColor);
		command.shader->setUniform("emissiveEnabled", mat.emissiveEnabled);
		command.shader->setUniform("emissiveColor", mat.emissiveColor);
		command.shader->setUniform("emissiveBlendFactor", mat.emissiveBlendFactor);
		command.shader->setUniform("hasBaseTexture",
			command.mesh->HasColorTexture(j) && command.mesh->ColorTextureEnabled(j));
		command.shader->setUniform("hasSpecularTexture",
			command.mesh->HasSpecularTexture(j) && command.mesh->SpecularTextureEnabled(j));
		command.shader->setUniform("hasNormalTexture",
			command.mesh->HasNormalTexture(j) && command.mesh->NormalTextureEnabled(j));
		command.shader->setUniform("hasRoughnessTexture",
			command.mesh->HasRoughnessTexture(j) && command.mesh->RoughnessTextureEnabled(j));
		command.shader->setUniform("hasHeightTexture",
			command.mesh->HasHeightTexture(j) && command.mesh->HeightTextureEnabled(j));
		command.mesh->Bind(j);

		glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(range.indexCount), GL_UNSIGNED_INT,
			reinterpret_cast<const void*>(static_cast<uintptr_t>(range.firstIndex) * sizeof(uint32_t)));
		++m_frameStats.mainDrawCalls;
		m_frameStats.mainTriangles += range.indexCount / 3u;
		command.mesh->UnBind();
	}

	glActiveTexture(GL_TEXTURE0 + DirectionalShadowTextureUnit);
	glBindTexture(GL_TEXTURE_2D, 0);

	for (int lightIndex = 0; lightIndex < LightingManager::MaxPointLights; ++lightIndex)
	{
		glActiveTexture(GL_TEXTURE0 + FirstPointShadowTextureUnit + lightIndex);
		glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	}
	glActiveTexture(GL_TEXTURE0 + SpotShadowTextureUnit);
	glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
	glActiveTexture(GL_TEXTURE0);
	glBlendFuncSeparate(previousBlendSourceRgb, previousBlendDestinationRgb,
		previousBlendSourceAlpha, previousBlendDestinationAlpha);
	if (!blendWasEnabled) glDisable(GL_BLEND);
}

void OpenGLGraphicsDevice::DrawSelectionOutline(const RenderCommand* commands, std::size_t commandCount,
	unsigned int selectedEntityId, int selectedSubmeshIndex, const Camera& camera)
{
	if (!m_selectionOutlineShader || !commands || commandCount == 0 || selectedEntityId == 0)
		return;

	const auto isSelected = [selectedEntityId, selectedSubmeshIndex](const RenderCommand& command)
	{
		return command.entityId == selectedEntityId && command.mesh &&
			(selectedSubmeshIndex < 0 ||
				(selectedSubmeshIndex >= FirstBuffer(command) && selectedSubmeshIndex < BufferEnd(command)));
	};
	if (std::none_of(commands, commands + commandCount, isSelected))
		return;

	int width = 0;
	int height = 0;
	if (m_window)
		m_window->GetWindowSize(width, height);
	if (width <= 0 || height <= 0)
		return;

	GLboolean previousDepthMask = GL_TRUE;
	GLboolean previousColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	GLint previousDepthFunction = GL_LESS;
	GLint previousBlendSourceRgb, previousBlendDestinationRgb;
	GLint previousBlendSourceAlpha, previousBlendDestinationAlpha;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &previousDepthMask);
	glGetBooleanv(GL_COLOR_WRITEMASK, previousColorMask);
	glGetIntegerv(GL_DEPTH_FUNC, &previousDepthFunction);
	glGetIntegerv(GL_BLEND_SRC_RGB, &previousBlendSourceRgb);
	glGetIntegerv(GL_BLEND_DST_RGB, &previousBlendDestinationRgb);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &previousBlendSourceAlpha);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &previousBlendDestinationAlpha);
	const GLboolean depthTestWasEnabled = glIsEnabled(GL_DEPTH_TEST);
	const GLboolean blendWasEnabled = glIsEnabled(GL_BLEND);
	const GLboolean cullWasEnabled = glIsEnabled(GL_CULL_FACE);

	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDepthFunc(GL_LEQUAL);
	glDisable(GL_CULL_FACE);
	glEnable(GL_STENCIL_TEST);
	glStencilMask(0xFF);

	m_selectionOutlineShader->activate();
	m_selectionOutlineShader->setUniform("view", camera.GetViewMatrix());
	m_selectionOutlineShader->setUniform("projection", camera.GetProjectionMatrix());
	m_selectionOutlineShader->setUniform("baseTexture", 0);
	m_selectionOutlineShader->setUniform("outlineColor", glm::vec4(1.0f, 0.78f, 0.32f, 0.68f));
	const auto drawSelectedMeshes = [&](const auto& offsets)
	{
		for (std::size_t index = 0; index < commandCount; ++index)
		{
			const RenderCommand& command = commands[index];
			if (!isSelected(command))
				continue;
			m_selectionOutlineShader->setUniform("model", command.modelMatrix);
			UploadSkinning(command, m_selectionOutlineShader.get());
			const int firstBuffer = selectedSubmeshIndex >= 0 ? selectedSubmeshIndex : FirstBuffer(command);
			const int endBuffer = selectedSubmeshIndex >= 0 ? selectedSubmeshIndex + 1 : BufferEnd(command);
			for (int bufferIndex = firstBuffer; bufferIndex < endBuffer; ++bufferIndex)
			{
				const Mesh& mesh = *command.mesh;
				m_selectionOutlineShader->setUniform("materialAlpha", mesh.GetMaterial(bufferIndex).baseColor.a);
				m_selectionOutlineShader->setUniform("hasBaseTexture",
					mesh.HasColorTexture(bufferIndex) && mesh.ColorTextureEnabled(bufferIndex));
				command.mesh->Bind(bufferIndex);
				for (const glm::vec2& offset : offsets)
				{
					m_selectionOutlineShader->setUniform("outlineOffset", offset);
					glDrawElements(GL_TRIANGLES, mesh.FacesSize(bufferIndex), GL_UNSIGNED_INT,
						reinterpret_cast<void*>(static_cast<uintptr_t>(mesh.FacesOffset(bufferIndex) * sizeof(uint32_t))));
				}
				command.mesh->UnBind();
			}
		}
	};

	// Mask all visible parts of the selected entity before outlining any of them.
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glStencilFunc(GL_ALWAYS, 1, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
	const glm::vec2 maskOffsets[] = { glm::vec2(0.0f) };
	drawSelectedMeshes(maskOffsets);

	// Offset the silhouette in screen space so thin and flat meshes also get a
	// border. Mark each colored sample to keep overlaps from blending twice.
	glColorMask(previousColorMask[0], previousColorMask[1], previousColorMask[2], previousColorMask[3]);
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glStencilFunc(GL_EQUAL, 0, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
	constexpr float outlineWidth = 1.5f;
	const float offsetX = 2.0f * outlineWidth / static_cast<float>(width);
	const float offsetY = 2.0f * outlineWidth / static_cast<float>(height);
	const glm::vec2 borderOffsets[] = {
		{ offsetX, 0.0f }, { -offsetX, 0.0f }, { 0.0f, offsetY }, { 0.0f, -offsetY }
	};
	drawSelectedMeshes(borderOffsets);

	glDisable(GL_STENCIL_TEST);
	glDepthFunc(previousDepthFunction);
	glDepthMask(previousDepthMask);
	glBlendFuncSeparate(previousBlendSourceRgb, previousBlendDestinationRgb,
		previousBlendSourceAlpha, previousBlendDestinationAlpha);
	if (!depthTestWasEnabled) glDisable(GL_DEPTH_TEST);
	if (!blendWasEnabled) glDisable(GL_BLEND);
	if (cullWasEnabled) glEnable(GL_CULL_FACE);
}
