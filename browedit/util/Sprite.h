#pragma once
// The game's sprites: .spr (images: palette or RGBA) and .act (actions: frames of layers
// that place, colour, scale, turn and mirror those images, with each action's frame time).
// Read-only; formats as the game client reads them (SPR 1.0 to 2.1, ACT 1.0 to 2.5).
#include <cstdint>
#include <string>
#include <vector>

namespace util
{
	struct SprFile
	{
		struct Image
		{
			int width = 0, height = 0;
			bool rgba = false;
			std::vector<uint8_t> pixels;   // palette indices (width * height), or RGBA bytes, top row first
		};
		int version = 0;   // major * 0x100 + minor: 0x201 is 2.1
		std::vector<Image> paletteImages, rgbaImages;
		std::vector<uint8_t> palette;   // 256 * RGBA; index 0 is transparent

		// The image a layer draws: type 0 palette, 1 RGBA; nullptr if out of range.
		const Image* image(int index, int type) const;
		// An image as RGBA bytes, top row first (palette images through the palette, index 0 clear).
		std::vector<uint8_t> toRgba(const Image& image) const;

		// Reads a .spr from its bytes; false (and error set) if it isn't one.
		bool load(const std::vector<uint8_t>& data, std::string& error);
	};

	struct ActFile
	{
		struct Layer
		{
			int x = 0, y = 0;          // centre, in sprite pixels from the frame's origin (y down)
			int image = -1;            // -1: nothing
			bool mirror = false;
			uint8_t color[4] = { 255, 255, 255, 255 };   // RGBA
			float scaleX = 1, scaleY = 1;
			int rotation = 0;          // degrees, clockwise
			int imageType = 0;         // 0 palette, 1 RGBA
			int width = 0, height = 0; // 2.5: the size the layer is drawn at; 0 means the image's
		};
		struct Frame
		{
			std::vector<Layer> layers;
			int sound = -1;
		};
		struct Action
		{
			std::vector<Frame> frames;
			float delay = 4;           // frame time in 25 ms steps (4 = 100 ms)
		};
		int version = 0;
		std::vector<Action> actions;
		std::vector<std::string> sounds;

		bool load(const std::vector<uint8_t>& data, std::string& error);
	};
}
