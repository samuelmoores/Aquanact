#pragma once
#include <iostream>
#include <map>
#include <vector>
#include <memory>
#include <filesystem>
#include <unordered_set>
#include "Engine/Core/StbImage.h"
#include "Engine/Core/ShaderProgram.h"
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <glm/gtc/matrix_transform.hpp>

struct ImportedModel;

struct Vertex3D {
	glm::vec3 position;   // offset 0  (3 floats)
	glm::vec2 texCoord;   // offset 12 (2 floats)
	glm::vec3 normal;     // offset 20 (3 floats)
	glm::vec3 tangent;    // offset 32 (3 floats)

	int boneIDs[4] = {-1, -1, -1, -1};
	float weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
};

struct Skeleton {
	std::map<std::string, int> boneMapping;
	std::vector<aiMatrix4x4> boneOffsetMatrices;
	std::vector<aiMatrix4x4> finalTransformations;
	std::vector<aiMatrix4x4> animatedBoneTransforms;
};

struct SubMeshMaterial {
	glm::vec4 phong;
	glm::vec3 ambientColor;
	glm::vec3 directionalColor;
	glm::vec3 directionalLight;
	glm::vec3 emissiveColor{0.0f};
	bool emissiveEnabled = false;
	float emissiveBlendFactor = 0.5f;
	glm::vec4 baseColor{0.2f, 0.2f, 0.2f, 1.0f};
};

class Mesh {
	public:
		struct StaticDrawBatch {
			std::vector<int> submeshes;
			glm::vec3 minBounds{0.0f};
			glm::vec3 maxBounds{0.0f};
			uint32_t firstIndex = 0;
		};

		Mesh();
		Mesh(std::vector<Vertex3D> vertices, std::vector<uint32_t> faces);
		Mesh(ImportedModel&& importedModel);
		~Mesh();

		//open gl
		void Bind(int index = 0);
		void UnBind();
		uint32_t FacesSize(int index) const;
		const std::vector<StaticDrawBatch>& StaticDrawBatches();

		//bounding box
		void updateAABB(glm::vec3 position, glm::vec3 scale);
		glm::vec3 centerAABB();
		glm::vec3 dimensionAABB();
		bool intersectsRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir) const;
		bool IntersectsTriangles(const glm::vec3& rayOrigin, const glm::vec3& rayDirection, float& tHit, int submeshIndex = -1) const;
		bool HasTriangleBefore(const glm::vec3& rayOrigin, const glm::vec3& rayDirection, float limit, int submeshIndex) const;
		glm::vec3 minBounds();
		glm::vec3 maxBounds();
		const glm::vec3& LocalMinBounds() const { return m_minBounds; }
		const glm::vec3& LocalMaxBounds() const { return m_maxBounds; }
		void DrawBoundingBox();
		bool SphereAABBOverlap(const glm::vec3& center, float radius);
		bool RayHit(const glm::vec3& ro, const glm::vec3& rd, float& tHit, int submeshIndex = -1) const;

		//getter setter
		void SetBuffers(std::vector<Vertex3D> vertices, std::vector<uint32_t> faces);
		void SetTexture(const char* colorFile);
		bool SetColorTextureFile(int index, const std::filesystem::path& texturePath);
		bool SetRoughnessTextureFile(int index, const std::filesystem::path& texturePath);
		void LoadTexture(aiMaterial* mat, aiTextureType textureType);
		const Skeleton& GetSkeleton() const;
		Skeleton* GetSkeletonPtr();
		const SubMeshMaterial& GetMaterial(int index) const;
	void SetBaseColor(int index, const glm::vec4& color);
	bool HasBaseColorOverride(int index) const;
		void SetEmissiveEnabled(int index, bool enabled);
		void SetEmissiveColor(int index, const glm::vec3& color);
		void SetEmissiveBlendFactor(int index, float factor);
		bool CastsShadow(int index) const;
		void SetCastsShadow(int index, bool enabled);
		const std::vector<Vertex3D>& Vertices() const { return m_vertices; }
		const std::vector<uint32_t>& Faces() const { return m_faces; }
		bool HasColorTexture(int index) const;
		bool HasSpecularTexture(int index) const;
		bool HasNormalTexture(int index) const;
		bool HasRoughnessTexture(int index) const;
		bool HasHeightTexture(int index) const;
	float RoughnessValue(int index) const;
	void SetRoughnessValue(int index, float roughness);
		const std::string& ColorTexturePath(int index) const;
		const std::string& ColorTextureOverridePath(int index) const;
		const std::string& RoughnessTextureOverridePath(int index) const;
		const std::string& MaterialName(int index) const;
		bool ColorTextureEnabled(int index) const;
		bool SpecularTextureEnabled(int index) const;
		bool NormalTextureEnabled(int index) const;
		bool RoughnessTextureEnabled(int index) const;
		bool HeightTextureEnabled(int index) const;
		void SetColorTextureEnabled(int index, bool enabled);
		void SetSpecularTextureEnabled(int index, bool enabled);
		void SetNormalTextureEnabled(int index, bool enabled);
		void SetRoughnessTextureEnabled(int index, bool enabled);
		void SetHeightTextureEnabled(int index, bool enabled);
		uint32_t FacesOffset(int index) const;
		const glm::vec3& SubMeshMinBounds(int index) const;
		const glm::vec3& SubMeshMaxBounds(int index) const;
		glm::vec3 SubMeshCenter(int index) const { return (SubMeshMinBounds(index) + SubMeshMaxBounds(index)) * 0.5f; }
		void SetAmbientColor(int index, glm::vec3 color);
		bool Skinned() const;
		bool HasSkeleton() const;
		int NumBuffers() const;
		const std::string& SubMeshName(int index) const;

		//animation data access (for Animator setup)
		int NumAnimations() const;
		aiAnimation* GetAnimation(int i) const;
		const std::string& GetAnimationSource(int i) const;
		bool RefreshAnimationsFromDisk();
	const aiNode* GetRootNode() const;
	std::vector<std::string> BoneNames() const;
	glm::vec3 BonePosition(const std::string& boneName) const;
		bool BoneTransform(const std::string& boneName, glm::mat4& transform, const Skeleton* pose = nullptr) const;



	private:
		bool FindTriangleIntersection(const glm::vec3& rayOrigin, const glm::vec3& rayDirection,
			float& closest, int submeshIndex, bool stopAtFirst) const;
		enum class TextureSlot {
			Diffuse,
			Specular,
			Normal,
			Roughness,
			Height
		};

		void AdoptImportedModel(ImportedModel&& importedModel);
		void BuildStaticDrawBatches();
		uint32_t UploadMaterialTexture(const StbImage& image);
		void LoadMaterialTextures(aiMaterial* mat, int subMeshIndex);
		void LoadTexture(aiMaterial* mat, aiTextureType textureType, TextureSlot slot);
		void LoadTextureFile(TextureSlot slot, const std::filesystem::path& texturePath);
		void LoadTextureMemory(TextureSlot slot, const aiTexture* texture, const char* reference);
		TextureSlot SlotForTextureType(aiTextureType textureType) const;
		const char* TextureSlotName(TextureSlot slot) const;
		bool IsFbxSource() const;
		aiReturn GetMaterialTexturePath(aiMaterial* mat, aiTextureType textureType, aiString& texturePath) const;
		std::vector<uint32_t>& TexturesForSlot(TextureSlot slot);
		std::vector<Vertex3D> m_vertices;
		std::vector<uint32_t> m_faces;
		std::vector<uint32_t> m_vao;
		uint32_t m_indexBuffer = 0;
		std::vector<StaticDrawBatch> m_staticDrawBatches;
		bool m_staticDrawBatchesDirty = true;
		std::unordered_set<uint32_t> m_opaqueTextures;
		std::vector<uint32_t> m_textureColor;
		// The imported scene owns the texture keys. Material slots borrow the GL IDs.
		std::map<const aiTexture*, uint32_t> m_embeddedTextures;
		std::map<std::string, uint32_t> m_colorTextureOverrides;
		std::map<std::string, uint32_t> m_roughnessTextureOverrides;
		std::vector<std::string> m_colorTexturePaths;
		std::vector<std::string> m_colorTextureOverridePaths;
		std::vector<std::string> m_roughnessTextureOverridePaths;
		std::vector<std::string> m_materialNames;
		std::vector<uint32_t> m_textureSpecular;
		std::vector<uint32_t> m_textureNormal;
		std::vector<uint32_t> m_textureRoughness;
		std::vector<uint32_t> m_textureHeight;
		std::vector<bool> m_colorTextureEnabled;
		std::vector<bool> m_specularTextureEnabled;
		std::vector<bool> m_normalTextureEnabled;
		std::vector<bool> m_roughnessTextureEnabled;
		std::vector<bool> m_heightTextureEnabled;
		int m_currVao;
		int m_currTextureColor;
		glm::vec3 m_minBounds;
		glm::vec3 m_maxBounds;
		glm::vec3 m_meshMinBounds;
		glm::vec3 m_meshMaxBounds;
		Skeleton m_skeleton;
		std::unique_ptr<Assimp::Importer> m_importer;
		std::vector<std::unique_ptr<Assimp::Importer>> m_animImporters;
		std::vector<std::vector<std::unique_ptr<Assimp::Importer>>> m_retiredAnimImporters;
		const aiScene* m_scene;
		bool m_skinned;
		std::vector<int> m_facesSize;
		std::vector<bool> m_castsShadow;
		std::vector<std::string> m_subMeshNames;
		std::vector<unsigned int> m_sourceMeshIndices;
		std::vector<int> m_faceOffsets;
		std::vector<glm::vec3> m_subMeshMinBounds;
		std::vector<glm::vec3> m_subMeshMaxBounds;
		std::vector<aiAnimation*> m_animations;
		std::vector<std::string> m_animationSources;
		std::vector<SubMeshMaterial> m_materials;
	std::vector<bool> m_baseColorOverride;
		std::string m_sourcePath;
		static SubMeshMaterial s_defaultMaterial;

};


