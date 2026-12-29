#pragma once
// A change of cinematic mode's shot: its length and tracks, as one undo step.
#include "Action.h"
#include <browedit/components/Rsw.h>
#include <vector>

class CinematicChangeAction : public Action
{
	float oldLength, newLength;
	std::vector<Rsw::Track> oldTracks, newTracks;   // owned copies
	void apply(Map* map, float length, const std::vector<Rsw::Track>& tracks);
public:
	// The shot as it is now on the map, and what it becomes (copied).
	CinematicChangeAction(Rsw* rsw, float length, const std::vector<Rsw::Track>& tracks);
	~CinematicChangeAction();
	void perform(Map* map, BrowEdit* browEdit) override;
	void undo(Map* map, BrowEdit* browEdit) override;
	std::string str() override;
};
