#pragma once
// Growing or shrinking the map at its edges, as one undo step: the ground's and
// walkability's cells, the water zones, and every object moved to stay over the same
// ground. Objects left off the map are deleted before it, in the same group
// (map.resize, the GUI's crop). New ground is flat at a height, walkable, untextured.
#include "Action.h"
#include <browedit/MapResize.h>
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <vector>

class MapResizeAction : public Action
{
	mapresize::Plan plan;
	float newHeight;   // up positive
	bool built = false, resized = false;
	std::vector<std::vector<Gnd::Cube*>> oldCubes, newCubes;
	std::vector<std::vector<Gat::Cube*>> oldGat, newGat;
	Rsw::WaterData oldWater, newWater;
	void build(Map* map);
	void apply(Map* map, BrowEdit* browEdit, bool toNew);
public:
	MapResizeAction(const mapresize::Plan& plan, float newHeight);
	~MapResizeAction();
	void perform(Map* map, BrowEdit* browEdit) override;
	void undo(Map* map, BrowEdit* browEdit) override;
	std::string str() override;
	const mapresize::Plan& getPlan() const { return plan; }
};
