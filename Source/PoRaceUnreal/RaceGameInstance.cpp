#include "RaceGameInstance.h"

#include "Kismet/GameplayStatics.h"
#include "RaceNames.h"
#include "RaceRegistry.h"

void URaceGameInstance::StartRace(UObject* Context, int32 ExplicitSeed)
{
	const FString Level = RaceRegistry::LevelOf(Track);
	const int32 UseSeed = ExplicitSeed >= 0 ? ExplicitSeed : (LockedSeed >= 0 ? LockedSeed : FMath::RandRange(1, 0xFFFF));
	LastSeed = UseSeed;
	FString Options = FString::Printf(TEXT("Seed=%d"), UseSeed);
	if (SlotBrains.Num()) Options += TEXT("?Slots=") + FString::Join(SlotBrains, TEXT(","));
	else if (Racers.Num()) Options += TEXT("?Racers=") + FString::Join(Racers, TEXT(","));
	if (Laps > 0) Options += FString::Printf(TEXT("?Laps=%d"), Laps);
	if (bHandicap) Options += TEXT("?Handicap=1");
	if (bAttract) Options += TEXT("?Attract=1");
	UE_LOG(LogRace, Log, TEXT("menu: START %s ?%s"), *Level, *Options);
	UGameplayStatics::OpenLevel(Context, FName(*Level), true, Options);
}

void URaceGameInstance::OpenMenu(UObject* Context)
{
	UGameplayStatics::OpenLevel(Context, FName(TEXT("/Game/Project/Environments/Levels/L_Menu")), true);
}
