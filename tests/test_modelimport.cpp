// The model editor's .glb import into an RSM, saved and opened again
// (browedit/ModelImport.h, docs/Roadmap.md M15).
#include <doctest.h>

#include <browedit/ModelImport.h>
#include <browedit/components/Rsm.h>
#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>
#include <lib/tinygltf/tiny_gltf.h>

#include <cstring>
#include <filesystem>
#include <memory>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{
	struct Folder
	{
		fs::path path = fs::temp_directory_path() / ("browedit_modelimport_" + std::to_string(getpid()));
		Folder() { fs::remove_all(path); fs::create_directories(path); }
		~Folder() { fs::remove_all(path); }
	};

	template<class T>
	void append(std::vector<unsigned char>& bytes, const T& value)
	{
		const unsigned char* p = reinterpret_cast<const unsigned char*>(&value);
		bytes.insert(bytes.end(), p, p + sizeof(T));
	}

	// A quad as a .glb the way Blender writes them: positions and texture coordinates
	// interleaved in one buffer view (a stride), indices in another; a second part, a
	// triangle with no material, no texture coordinates and no index list.
	void writeGlb(const std::string& file)
	{
		tinygltf::Model model;
		model.asset.version = "2.0";
		std::vector<unsigned char> data;
		const float quad[4][5] = { { 0, 0, 0, 0, 0 }, { 10, 0, 0, 1, 0 }, { 10, 0, 10, 1, 1 }, { 0, 0, 10, 0, 1 } };
		for (auto& v : quad)
			for (float f : v)
				append(data, f);
		const unsigned short indices[6] = { 0, 1, 2, 0, 2, 3 };
		for (auto i : indices)
			append(data, i);
		const float triangle[3][3] = { { 0, 5, 0 }, { 5, 5, 0 }, { 0, 5, 5 } };
		for (auto& v : triangle)
			for (float f : v)
				append(data, f);
		tinygltf::Buffer buffer;
		buffer.data = data;
		model.buffers.push_back(buffer);

		auto view = [&](size_t offset, size_t length, int stride)
		{
			tinygltf::BufferView v;
			v.buffer = 0;
			v.byteOffset = offset;
			v.byteLength = length;
			v.byteStride = stride;
			model.bufferViews.push_back(v);
			return (int)model.bufferViews.size() - 1;
		};
		auto accessor = [&](int view, size_t offset, int type, int component, size_t count)
		{
			tinygltf::Accessor a;
			a.bufferView = view;
			a.byteOffset = offset;
			a.type = type;
			a.componentType = component;
			a.count = count;
			model.accessors.push_back(a);
			return (int)model.accessors.size() - 1;
		};
		int interleaved = view(0, 80, 20), indexView = view(80, 12, 0), triangleView = view(92, 36, 0);
		int positions = accessor(interleaved, 0, TINYGLTF_TYPE_VEC3, TINYGLTF_COMPONENT_TYPE_FLOAT, 4);
		int uvs = accessor(interleaved, 12, TINYGLTF_TYPE_VEC2, TINYGLTF_COMPONENT_TYPE_FLOAT, 4);
		int index = accessor(indexView, 0, TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT, 6);
		int trianglePositions = accessor(triangleView, 0, TINYGLTF_TYPE_VEC3, TINYGLTF_COMPONENT_TYPE_FLOAT, 3);
		model.accessors[positions].minValues = { 0, 0, 0 };
		model.accessors[positions].maxValues = { 10, 0, 10 };
		model.accessors[trianglePositions].minValues = { 0, 5, 0 };
		model.accessors[trianglePositions].maxValues = { 5, 5, 5 };

		tinygltf::Material material;
		material.doubleSided = true;
		model.materials.push_back(material);

		tinygltf::Mesh mesh;
		tinygltf::Primitive quadPart;
		quadPart.attributes["POSITION"] = positions;
		quadPart.attributes["TEXCOORD_0"] = uvs;
		quadPart.indices = index;
		quadPart.material = 0;
		quadPart.mode = TINYGLTF_MODE_TRIANGLES;
		tinygltf::Primitive trianglePart;
		trianglePart.attributes["POSITION"] = trianglePositions;
		trianglePart.mode = TINYGLTF_MODE_TRIANGLES;
		mesh.primitives = { quadPart, trianglePart };
		model.meshes.push_back(mesh);
		tinygltf::Node node;
		node.mesh = 0;
		model.nodes.push_back(node);
		tinygltf::Scene scene;
		scene.nodes = { 0 };
		model.scenes.push_back(scene);
		model.defaultScene = 0;

		tinygltf::TinyGLTF writer;
		REQUIRE(writer.WriteGltfSceneToFile(&model, file, false, true, false, true));
	}

	// A model as the model editor starts one: one empty mesh.
	std::unique_ptr<Rsm> emptyModel()
	{
		auto rsm = std::make_unique<Rsm>("data\\model\\nothing_here.rsm");
		rsm->version = 0x0104;
		rsm->alpha = 255;
		rsm->animLen = 0;
		rsm->shadeType = Rsm::ShadeType::SHADE_SMOOTH;
		rsm->meshCount = 1;
		rsm->rootMesh = new Rsm::Mesh(rsm.get());
		auto mesh = rsm->rootMesh;
		mesh->name = "root";
		mesh->offset = glm::mat4(1.0f);
		mesh->pos_ = mesh->pos = glm::vec3(0);
		mesh->rotangle = 0;
		mesh->rotaxis = glm::vec3(0, 1, 0);
		mesh->scale = glm::vec3(1);
		return rsm;
	}
}

TEST_CASE("a .glb imported into a model, saved as .rsm and opened again")
{
	Folder folder;
	std::string glb = (folder.path / "quad.glb").string();
	writeGlb(glb);

	auto rsm = emptyModel();
	std::string error;
	REQUIRE_MESSAGE(modelimport::importGlb(rsm.get(), rsm->rootMesh, glb, error), error);
	auto mesh = rsm->rootMesh;
	REQUIRE(mesh->vertices.size() == 7);
	CHECK(mesh->vertices[2] == glm::vec3(10, 0, 10));   // read at the buffer view's stride
	CHECK(mesh->texCoords[2] == glm::vec2(1, 1));
	CHECK(mesh->vertices[6] == glm::vec3(0, 5, 5));
	CHECK(mesh->texCoords[6] == glm::vec2(0, 0));       // no texture coordinates: 0, 0
	REQUIRE(mesh->faces.size() == 3);
	CHECK(mesh->faces[1].vertexIds[2] == 3);
	CHECK(mesh->faces[2].vertexIds[0] == 4);            // no index list: the vertices in order
	CHECK(mesh->faces[0].twoSided == 1);
	CHECK(mesh->faces[2].texId == mesh->faces[0].texId); // neither has a texture: one slot
	CHECK(rsm->textures.size() == 1);

	fs::create_directories(folder.path / "data" / "model");
	std::string saved = platform::internalPath((folder.path / "data" / "model" / "quad.rsm").string());
	rsm->save(saved);

	util::FileIO::begin();
	util::FileIO::addDirectory(platform::internalPath(folder.path.string()) + "\\");
	util::FileIO::end();
	Rsm again("data\\model\\quad.rsm");
	REQUIRE(again.loaded);
	REQUIRE(again.rootMesh);
	CHECK(again.rootMesh->vertices.size() == 7);
	CHECK(again.rootMesh->faces.size() == 3);
	CHECK(again.rootMesh->vertices[2] == glm::vec3(10, 0, 10));
	CHECK(again.rootMesh->texCoords[1] == glm::vec2(1, 0));
	CHECK(again.textures.size() == 1);
	util::FileIO::begin();
	util::FileIO::end();
}

TEST_CASE("importGlb refuses what it can't read")
{
	Folder folder;
	auto rsm = emptyModel();
	std::string error;
	CHECK_FALSE(modelimport::importGlb(rsm.get(), rsm->rootMesh, (folder.path / "missing.glb").string(), error));
	CHECK(error.find("can't read") != std::string::npos);
}
