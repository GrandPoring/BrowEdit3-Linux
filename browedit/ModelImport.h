#pragma once
// Bringing a 3D model made elsewhere into an RSM: the model editor's Import file
// (docs/Roadmap.md, M15 and "Later: 3D models"). No OpenGL: unit tested.
#include <browedit/components/Rsm.h>
#include <string>

namespace modelimport
{
	// Reads a .glb (glTF binary) with one mesh into an RSM mesh, replacing its vertices,
	// texture coordinates and triangles; each material's base texture gets a texture slot
	// (named texture.bmp, for now: rename it in the model editor). False, with why, if the
	// file can't be read or holds something else (several meshes, lines, other formats).
	bool importGlb(Rsm* rsm, Rsm::Mesh* mesh, const std::string& path, std::string& error);
}
