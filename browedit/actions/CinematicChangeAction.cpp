#include "CinematicChangeAction.h"

#include <browedit/Cinematic.h>
#include <browedit/Map.h>
#include <browedit/Node.h>

CinematicChangeAction::CinematicChangeAction(Rsw* rsw, float length, const std::vector<Rsw::Track>& tracks)
	: oldLength(rsw->cinematicLength), newLength(length),
	  oldTracks(cinematic::copyTracks(rsw->cinematicTracks)), newTracks(cinematic::copyTracks(tracks))
{
}

CinematicChangeAction::~CinematicChangeAction()
{
	cinematic::freeTracks(oldTracks);
	cinematic::freeTracks(newTracks);
}

void CinematicChangeAction::apply(Map* map, float length, const std::vector<Rsw::Track>& tracks)
{
	auto rsw = map->rootNode->getComponent<Rsw>();
	cinematic::freeTracks(rsw->cinematicTracks);
	rsw->cinematicTracks = cinematic::copyTracks(tracks);
	rsw->cinematicLength = length;
}

void CinematicChangeAction::perform(Map* map, BrowEdit*) { apply(map, newLength, newTracks); }
void CinematicChangeAction::undo(Map* map, BrowEdit*) { apply(map, oldLength, oldTracks); }
std::string CinematicChangeAction::str() { return "Cinematic shot"; }
