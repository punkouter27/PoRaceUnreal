#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "RaceGameInstance.generated.h"

/**
 * What outlives a level: the menu's choices (so Rematch and Next keep them, and the menu reopens on them) and the
 * unattended loop's counters (-AutoStart / -AutoOk / -AutoLoops).
 */
UCLASS()
class PORACEUNREAL_API URaceGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	FString Track;					// track id; empty = the first built one
	TArray<FString> Racers;			// legacy racer names (lower case) picked on the menu; empty = every eligible one
	TArray<FString> SlotBrains;		// ordered 8-slot UNITE brain package IDs (duplicates allowed)
	int32 Laps = 0;					// 0 = the track's default
	bool bHandicap = false;			// head starts (?Handicap=1)
	bool bAttract = false;			// idle attract mode (?Attract=1)
	int32 LockedSeed = -1;			// < 0 = random seed each race; >= 0 = deterministic seed
	int32 LastSeed = 1;				// seed used by the most recent race (for REPLAY SEED)
	int32 Loops = 0;				// races completed this session (the loop test counts them)
	double FirstLoopMB = 0.0;		// memory at the end of the first loop (the leak check)
	bool bDemo = false;				// idle demo mode (RaceShowcase) started this race: the next level keeps showing it

	/** Opens the track's level with these choices and a fresh (or locked) seed: ?Slots=b0,b1,...?Laps=2?Seed=<n>[?Handicap=1][?Attract=1]. */
	void StartRace(UObject* Context, int32 ExplicitSeed = -1);
	void OpenMenu(UObject* Context);
};
