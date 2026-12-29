#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/Node.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <glm/gtc/type_ptr.hpp>
#include <browedit/components/GndRenderer.h>
#include <browedit/components/GatRenderer.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/components/WaterRenderer.h>
#include <browedit/MapResize.h>
#include <browedit/actions/DeleteObjectAction.h>
#include <browedit/actions/GroupAction.h>
#include <browedit/actions/MapResizeAction.h>

void BrowEdit::showCropSettingsWindow()
{
	if (activeMapView == nullptr)
		return;

	auto map = activeMapView->map;
	auto gnd = map->rootNode->getComponent<Gnd>();
	auto rsw = map->rootNode->getComponent<Rsw>();
	if (gnd == nullptr || rsw == nullptr || map->rootNode->getComponent<Gat>() == nullptr)
		return;   // before Begin (upstream returned between Begin and End)

	ImVec2 center = ImGui::GetMainViewport()->GetCenter();
	ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::Begin("Crop Settings");

	auto& settings = rsw->cropSettings;

	ImGui::Text("Current map size: %d / %d", gnd->width, gnd->height);
	ImGui::Checkbox("Height Edit Mode Selection Only", &settings.heightSelectionOnly);
	ImGui::DragInt("Crop left", &settings.cropLeft, 1, -gnd->width, gnd->width);
	ImGui::DragInt("Crop right", &settings.cropRight, 1, -gnd->width, gnd->width);
	ImGui::DragInt("Crop top", &settings.cropTop, 1, -gnd->height, gnd->height);
	ImGui::DragInt("Crop bottom", &settings.cropBottom, 1, -gnd->height, gnd->height);
	ImGui::TextDisabled("Tiles to cut at each side; negative values add flat ground.\nObjects left off the map are deleted. One undo step.");

	if (ImGui::Button("Crop!"))
	{
		// The same as the map.resize remote command (MapResize.h, MapResizeAction): with
		// undo, objects off the map removed, the cut tiles freed, walkability drawn on
		// added ground (upstream: none of these).
		mapresize::Margins margins{ -settings.cropLeft, -settings.cropRight, -settings.cropTop, -settings.cropBottom };
		bool ok = true;
		if (settings.heightSelectionOnly)
		{
			if (map->tileSelection.empty())
				ok = false;
			else
			{
				glm::ivec2 min(gnd->width, gnd->height), max(0);
				for (const auto& tile : map->tileSelection)
				{
					min = glm::min(min, tile);
					max = glm::max(max, tile);
				}
				margins = { -min.x, -(gnd->width - 1 - max.x), -(gnd->height - 1 - max.y), -min.y };
			}
		}
		mapresize::Plan plan;
		if (ok && mapresize::plan(gnd->width, gnd->height, margins, plan) && (plan.width != gnd->width || plan.height != gnd->height || plan.shift != glm::ivec2(0)))
		{
			auto group = new GroupAction("Crop map to " + std::to_string(plan.width) + " x " + std::to_string(plan.height));
			map->rootNode->traverse([&](Node* n)
			{
				if (auto object = n->getComponent<RswObject>())
					if (!mapresize::keeps(plan, glm::vec2(object->position.x, object->position.z)))
						group->addAction(new DeleteObjectAction(n));
			});
			group->addAction(new MapResizeAction(plan, 0.0f));
			map->doAction(group, this);
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Cancel"))
	{
		windowData.cropWindowVisible = false;
	}
	
	ImGui::End();
}
