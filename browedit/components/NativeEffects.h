#pragma once
// The game's map effects drawn by the editor itself, behind the same interface as
// RagEffects.dll (docs/adr/0021-native-map-effects.md): the same commands, callbacks and
// render queues, so RswEffectRenderer and the effect picker don't know which one runs.
// Only a preview: maps keep the game's effect ids and files, nothing of this is saved.
//
// What each effect id draws comes from data/effects/native.json: parts such as a sprite
// (.spr/.act from the GRF, animated as the game does). Ids not in it draw nothing (the
// editor shows their marker).
#include <browedit/components/RagEffects.h>

#include <string>

namespace native_effects
{
	// The engine's functions, with RagEffects.dll's signatures.
	struct Functions
	{
		RagEffects::GetObjectCount_t GetObjectCount = nullptr;
		RagEffects::GetDefaultLifetime_t GetDefaultLifetime = nullptr;
		RagEffects::LaunchEffect_t LaunchEffect = nullptr;
		RagEffects::SendCommand_t SendCommand = nullptr;
		RagEffects::RegisterEngineCallbacks_t RegisterEngineCallbacks = nullptr;
		RagEffects::RegisterGameModeCallbacks_t RegisterGameModeCallbacks = nullptr;
		RagEffects::GetResourceNames_t GetResourceNames = nullptr;
	};

	// Starts the engine afresh with the definitions in this file (read through FileIO, or
	// from disk); false if it can't be read.
	bool load(const std::string& definitionsFile = "data\\effects\\native.json");
	Functions functions();

	// load(), then points the RagEffects functions at the engine.
	bool install(RagEffects& ragEffects, const std::string& definitionsFile = "data\\effects\\native.json");

	// For tests: the ids the definitions cover.
	std::vector<int> definedIds();

	// For tests: drop the definitions and all state (game modes, instances).
	void reset();

	// The engine's frame clock; tests step it by hand (the next C_ON_PROGRESS takes the steps).
	void setManualClock(bool manual);
	void stepFrames(int frames);
}
