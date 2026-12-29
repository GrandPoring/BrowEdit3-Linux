#include "ModelImport.h"

#include <lib/tinygltf/tiny_gltf.h>
#include <glm/gtc/type_ptr.hpp>

#include <map>
#include <set>

namespace modelimport
{
	namespace
	{
		// The bytes of an accessor's element i, or nullptr past its end. The stride is the
		// buffer view's when it has one (interleaved data), else the element's size
		// (upstream added the two, and read to the end of the buffer view, not the
		// accessor's count).
		const unsigned char* element(const tinygltf::Model& model, int accessorIndex, size_t i, size_t elementSize)
		{
			if (accessorIndex < 0 || accessorIndex >= (int)model.accessors.size())
				return nullptr;
			const auto& accessor = model.accessors[accessorIndex];
			if (i >= accessor.count || accessor.bufferView < 0)
				return nullptr;
			const auto& view = model.bufferViews[accessor.bufferView];
			const auto& buffer = model.buffers[view.buffer];
			size_t stride = view.byteStride ? view.byteStride : elementSize;
			size_t at = view.byteOffset + accessor.byteOffset + i * stride;
			if (at + elementSize > buffer.data.size())
				return nullptr;
			return buffer.data.data() + at;
		}

		int textureOf(const tinygltf::Model& model, int material)
		{
			if (material < 0 || material >= (int)model.materials.size())
				return -1;
			return model.materials[material].pbrMetallicRoughness.baseColorTexture.index;
		}
	}

	bool importGlb(Rsm* rsm, Rsm::Mesh* mesh, const std::string& path, std::string& error)
	{
		tinygltf::Model model;
		tinygltf::TinyGLTF loader;
		std::string err, warn;
		if (!loader.LoadBinaryFromFile(&model, &err, &warn, path))
		{
			error = "can't read " + path + ": " + err;
			return false;
		}
		if (model.meshes.size() != 1)
		{
			error = "the file has " + std::to_string(model.meshes.size()) + " meshes; one is supported";
			return false;
		}
		for (const auto& primitive : model.meshes[0].primitives)
		{
			if (primitive.mode != TINYGLTF_MODE_TRIANGLES)
			{
				error = "only triangles are supported";
				return false;
			}
			auto pos = primitive.attributes.find("POSITION");
			if (pos == primitive.attributes.end())
			{
				error = "a part of the mesh has no positions";
				return false;
			}
			const auto& a = model.accessors[pos->second];
			if (a.type != TINYGLTF_TYPE_VEC3 || a.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT)
			{
				error = "positions must be three floats";
				return false;
			}
			auto uv = primitive.attributes.find("TEXCOORD_0");
			if (uv != primitive.attributes.end())
			{
				const auto& t = model.accessors[uv->second];
				if (t.type != TINYGLTF_TYPE_VEC2 || t.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT)
				{
					error = "texture coordinates must be two floats";
					return false;
				}
			}
		}

		mesh->vertices.clear();
		mesh->texCoords.clear();
		mesh->faces.clear();
		mesh->textures.clear();
		std::map<int, int> textureSlot;   // the glTF texture (-1: none) to the mesh's slot
		for (const auto& primitive : model.meshes[0].primitives)
		{
			int texture = textureOf(model, primitive.material);
			if (!textureSlot.count(texture))
			{
				textureSlot[texture] = (int)mesh->textures.size();
				mesh->textures.push_back((int)rsm->textures.size());
				rsm->textures.push_back("texture.bmp");
			}
		}

		for (const auto& primitive : model.meshes[0].primitives)
		{
			int positions = primitive.attributes.at("POSITION");
			auto uv = primitive.attributes.find("TEXCOORD_0");
			int uvs = uv == primitive.attributes.end() ? -1 : uv->second;
			size_t start = mesh->vertices.size();
			size_t count = model.accessors[positions].count;
			for (size_t i = 0; i < count; i++)
			{
				const unsigned char* p = element(model, positions, i, 3 * sizeof(float));
				const unsigned char* t = element(model, uvs, i, 2 * sizeof(float));
				mesh->vertices.push_back(p ? glm::make_vec3((const float*)p) : glm::vec3(0));
				mesh->texCoords.push_back(t ? glm::make_vec2((const float*)t) : glm::vec2(0));
			}

			// The triangles' corners: the index list, or the vertices in order without one.
			std::vector<size_t> corners;
			if (primitive.indices >= 0)
			{
				const auto& ia = model.accessors[primitive.indices];
				size_t size = ia.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ? 1 : ia.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT || ia.componentType == TINYGLTF_COMPONENT_TYPE_SHORT ? 2 : 4;
				for (size_t i = 0; i < ia.count; i++)
				{
					const unsigned char* e = element(model, primitive.indices, i, size);
					if (!e)
						break;
					size_t index = size == 1 ? *e : size == 2 ? *(const unsigned short*)e : *(const unsigned int*)e;
					corners.push_back(index);
				}
			}
			else
				for (size_t i = 0; i < count; i++)
					corners.push_back(i);

			Rsm::Mesh::Face f;
			f.texId = (short)textureSlot[textureOf(model, primitive.material)];
			f.twoSided = primitive.material >= 0 && primitive.material < (int)model.materials.size() && model.materials[primitive.material].doubleSided;
			f.padding = 0;
			for (size_t i = 0; i + 2 < corners.size(); i += 3)
			{
				bool inside = true;
				for (int c = 0; c < 3; c++)
				{
					if (corners[i + c] >= count || start + corners[i + c] > 0xFFFF)
						inside = false;
					else
						f.vertexIds[c] = f.texCoordIds[c] = (unsigned short)(start + corners[i + c]);
				}
				if (!inside)
				{
					error = "an index points past the vertices, or the model has more than 65536 of them";
					return false;
				}
				glm::vec3 n = glm::cross(mesh->vertices[f.vertexIds[1]] - mesh->vertices[f.vertexIds[0]], mesh->vertices[f.vertexIds[2]] - mesh->vertices[f.vertexIds[0]]);
				f.normal = glm::length(n) > 0 ? glm::normalize(n) : glm::vec3(0, -1, 0);
				for (auto& vn : f.vertexNormals)
					vn = f.normal;
				mesh->faces.push_back(f);
			}
		}
		rsm->updateMatrices();
		return true;
	}
}
