#pragma once

// Dynamic UNITE v4 roster discovery and track list for the menu.
// Scans unite/brains/*/policy.json against contracts.lock.json and unite/models/<creature>/
// so newly deployed UNITE packages appear automatically with zero hardcoded creature edits.
// Mirrors tools/racesim/racelib/roster.py (PRD BR-2, BR-3, BR-4, BR-7).

#include "CoreMinimal.h"

enum class ERacePackageRole : uint8
{
	Racer,
	Getup,
	Spectator,
	Other
};

struct FRaceTrackInfo
{
	FString Id, Name, Terrain, Level;	// Level: /Game/Project/Environments/Levels/L_<Pascal>
	bool bClosed = false, bBuilt = false;
	double Length = 0.0;
	int32 DefaultLaps = 1;
	TArray<FString> Racers;				// racer names in the track's model (lower case)
};

struct FRaceRacerInfo
{
	FString Card, Name, Kind, Blocked, Brain;
	FString Creature, Skill, GetupBrain, ModelPath;
	ERacePackageRole Role = ERacePackageRole::Racer;
	FLinearColor Color = FLinearColor::White;
	double Height = 0.0, Mass = 0.0;	// m, kg
	int32 BrainVersion = 1, ModelVersion = 1;
	bool bReady = false;
	TArray<FString> Terrains;
};

struct FRaceQuickStartSlot
{
	int32 Slot = 0;
	int32 BrainVersion = 1, ModelVersion = 1;
	FString Label, Brain, Creature, Skill, GetupBrain;
	FLinearColor Color = FLinearColor::White;
};

namespace RaceRegistry
{
	/** Every track file, sorted by name; bBuilt when its level package exists. */
	TArray<FRaceTrackInfo> Tracks();
	/** Every deployed UNITE brain package, eligible racers first, then spectators/other/rejected. */
	TArray<FRaceRacerInfo> Racers();
	/** Classify a UNITE skill into Racer, Getup, Spectator, or Other. */
	ERacePackageRole ClassifySkill(const FString& Skill, const FString& Creature);
	/** Color-blind-safe 8-slot palette (BR-3). */
	FLinearColor SlotColor(int32 SlotIndex);
	/** Fill NumSlots distinct-first across eligible racers, duplicating round-robin as needed (BR-2, BR-3). */
	bool QuickStartLineup(const TArray<FRaceRacerInfo>& All, int32 NumSlots, TArray<FRaceQuickStartSlot>& OutSlots, FString* Why = nullptr);
	/** Can this racer be on this track's grid? Why it cannot, in a few words, when not. */
	bool CanRace(const FRaceRacerInfo& R, const FRaceTrackInfo& T, FString* Why = nullptr);
	const FRaceRacerInfo* FindRacer(const TArray<FRaceRacerInfo>& All, const FString& Name);
	/** Return the highest-versioned deployed brain for Creature matching Skills (in priority order), or empty if none. */
	FString LatestBrainForSkills(const FString& Creature, const TArray<FString>& Skills);
	/** Deployed model version (v1, v2, ...) from unite/deployed.json, or 1 if absent. */
	int32 DeployedModelVersion(const FString& Creature);
	FString LevelOf(const FString& TrackId);
}
