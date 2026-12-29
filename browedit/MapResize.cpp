#include "MapResize.h"

namespace mapresize
{
	bool plan(int width, int height, const Margins& m, Plan& out)
	{
		out.oldWidth = width;
		out.oldHeight = height;
		out.width = width + m.left + m.right;
		out.height = height + m.top + m.bottom;
		if (out.width < 1 || out.height < 1)
			return false;
		out.shift = glm::ivec2(m.left, m.bottom);
		// An object's .rsw x is 5 x cell + 2.5 - 5 x width (z the same with height):
		// cells move by twice the shift and the centre by half the change in size.
		out.objectOffset = glm::vec2(5.0f * (m.left - m.right), 5.0f * (m.bottom - m.top));
		return true;
	}

	bool keeps(const Plan& p, const glm::vec2& xz)
	{
		glm::vec2 after = xz + p.objectOffset;
		// Back to cells on the new map: the map covers cells -0.5 to 2 x width - 0.5.
		float cellX = (after.x + 5.0f * p.width - 2.5f) / 5.0f;
		float cellY = (after.y + 5.0f * p.height - 2.5f) / 5.0f;
		return cellX >= -0.5f && cellX < 2 * p.width - 0.5f && cellY >= -0.5f && cellY < 2 * p.height - 0.5f;
	}

	bool oldTile(const Plan& p, int x, int y, glm::ivec2& old)
	{
		old = glm::ivec2(x, y) - p.shift;
		return old.x >= 0 && old.x < p.oldWidth && old.y >= 0 && old.y < p.oldHeight;
	}
}
