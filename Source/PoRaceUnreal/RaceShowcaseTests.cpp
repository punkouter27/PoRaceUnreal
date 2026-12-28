// Automation tests for the idle demo mode (Po Game Standard C13). Run with a renderer (never -nullrhi), e.g.
//   UnrealEditor.exe PoRaceUnreal.uproject -ExecCmds="Automation RunTests PoRace.Showcase;Quit" -unattended -nosplash
//       -nosound -windowed -ResX=1280 -ResY=720 -TestExit="Automation Test Queue Empty"
#include "Misc/AutomationTest.h"
#include "RaceRegistry.h"
#include "RaceSha256.h"
#include "RaceShowcase.h"
#include "Unite/audience_worm3.gen.h"
#include "Unite/go2.gen.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceIdleClockTest, "PoRace.Showcase.IdleClock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceIdleClockTest::RunTest(const FString& Parameters)
{
	const URaceShowcaseConfig* Cfg = GetDefault<URaceShowcaseConfig>();
	TestEqual(TEXT("idle threshold is 30 s"), Cfg->IdleSeconds, 30.f);
	TestEqual(TEXT("frames over 0.25 s are ignored"), Cfg->MaxIdleFrameSeconds, 0.25f);
	const float Max = Cfg->MaxIdleFrameSeconds;
	const float Threshold = Cfg->IdleSeconds;

	// 29.5 s of 60 fps frames: not yet; one more second: demo mode
	float Idle = 0.f;
	bool bStart = false;
	for (int32 i = 0; i < 29 * 60 + 30; ++i) bStart = FRaceIdleClock::Advance(Idle, 1.f / 60.f, Max, Threshold);
	TestFalse(TEXT("29.5 s idle does not start demo mode"), bStart);
	for (int32 i = 0; i < 60; ++i) bStart = FRaceIdleClock::Advance(Idle, 1.f / 60.f, Max, Threshold);
	TestTrue(TEXT("30.5 s idle starts demo mode"), bStart);

	// long frames do not count: a 45 s stall alone, or 20 s of frames plus a 15 s hitch, is not 30 s idle
	Idle = 0.f;
	TestFalse(TEXT("one 45 s frame is not idle time"), FRaceIdleClock::Advance(Idle, 45.f, Max, Threshold));
	TestFalse(TEXT("a 0.26 s frame is not idle time"), FRaceIdleClock::Advance(Idle, 0.26f, Max, Threshold));
	TestEqual(TEXT("idle stays 0 after long frames"), Idle, 0.f);
	for (int32 i = 0; i < 20 * 60; ++i) FRaceIdleClock::Advance(Idle, 1.f / 60.f, Max, Threshold);
	TestFalse(TEXT("20 s + a 15 s hitch is not 30 s"), FRaceIdleClock::Advance(Idle, 15.f, Max, Threshold));
	FRaceIdleClock::Advance(Idle, 0.25f, Max, Threshold);
	TestTrue(TEXT("a 0.25 s frame still counts"), FMath::IsNearlyEqual(Idle, 20.25f, 0.01f));
	TestFalse(TEXT("negative frame time is ignored"), FRaceIdleClock::Advance(Idle, -1.f, Max, Threshold));
	TestTrue(TEXT("idle unchanged by a negative frame"), FMath::IsNearlyEqual(Idle, 20.25f, 0.01f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceAudienceWormContractTest, "PoRace.AudienceWorm.Contract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceAudienceWormContractTest::RunTest(const FString& Parameters)
{
	const uint8 Abc[] = { 'a', 'b', 'c' };
	TestEqual(TEXT("FIPS 180-4 SHA-256('abc')"), RaceSha256::Hex(Abc, 3),
		FString(TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")));
	TestTrue(TEXT("accepts matching audience_worm3 contract hashes"),
		UniteContract_audience_worm3::VerifySidecarHashes(
			UniteContract_audience_worm3::kInterfaceSha256,
			UniteContract_audience_worm3::kMorphologySha256,
			UniteContract_audience_worm3::kPhysicsSha256));
	TestFalse(TEXT("refuses mismatched interface hash (R14)"),
		UniteContract_audience_worm3::VerifySidecarHashes(
			"0000000000000000000000000000000000000000000000000000000000000000",
			UniteContract_audience_worm3::kMorphologySha256,
			UniteContract_audience_worm3::kPhysicsSha256));
	TestTrue(TEXT("accepts matching go2 contract hashes"),
		UniteContract_go2::VerifySidecarHashes(
			UniteContract_go2::kInterfaceSha256,
			UniteContract_go2::kMorphologySha256,
			UniteContract_go2::kPhysicsSha256));
	TestFalse(TEXT("refuses mismatched go2 interface hash (R14)"),
		UniteContract_go2::VerifySidecarHashes(
			"0000000000000000000000000000000000000000000000000000000000000000",
			UniteContract_go2::kMorphologySha256,
			UniteContract_go2::kPhysicsSha256));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceUniteRosterTest, "PoRace.Roster.QuickStart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceUniteRosterTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("walk is racer"), RaceRegistry::ClassifySkill(TEXT("walk"), TEXT("go2")), ERacePackageRole::Racer);
	TestEqual(TEXT("walk_slow is racer"), RaceRegistry::ClassifySkill(TEXT("walk_slow"), TEXT("unitree_r1_a5")), ERacePackageRole::Racer);
	TestEqual(TEXT("getup is getup"), RaceRegistry::ClassifySkill(TEXT("getup"), TEXT("go2")), ERacePackageRole::Getup);
	TestEqual(TEXT("crawl_patrol is spectator"), RaceRegistry::ClassifySkill(TEXT("crawl_patrol"), TEXT("audience_worm3")), ERacePackageRole::Spectator);
	TestEqual(TEXT("stand is other"), RaceRegistry::ClassifySkill(TEXT("stand"), TEXT("unitree_r1_a5")), ERacePackageRole::Other);

	TArray<FRaceRacerInfo> Empty;
	TArray<FRaceQuickStartSlot> Slots;
	FString Why;
	TestFalse(TEXT("0 eligible racers refuses Quick Start"), RaceRegistry::QuickStartLineup(Empty, 8, Slots, &Why));
	TestFalse(TEXT("refusal includes reason"), Why.IsEmpty());

	TArray<FRaceRacerInfo> Two;
	{
		FRaceRacerInfo& A = Two.AddDefaulted_GetRef();
		A.Name = TEXT("Go2"); A.Creature = TEXT("go2"); A.Brain = TEXT("go2_walk_v1"); A.Skill = TEXT("walk");
		A.Role = ERacePackageRole::Racer; A.bReady = true;
		FRaceRacerInfo& B = Two.AddDefaulted_GetRef();
		B.Name = TEXT("Unitree R1"); B.Creature = TEXT("unitree_r1_a5"); B.Brain = TEXT("r1_walk_v12_portable"); B.Skill = TEXT("walk");
		B.Role = ERacePackageRole::Racer; B.bReady = true;
	}
	TestTrue(TEXT("2 racers fill 8 Quick Start slots"), RaceRegistry::QuickStartLineup(Two, 8, Slots, &Why));
	TestEqual(TEXT("8 slots created"), Slots.Num(), 8);
	TestEqual(TEXT("slot 0 is go2"), Slots[0].Brain, FString(TEXT("go2_walk_v1")));
	TestEqual(TEXT("slot 1 is r1"), Slots[1].Brain, FString(TEXT("r1_walk_v12_portable")));
	TestTrue(TEXT("slot labels differ"), Slots[0].Label != Slots[2].Label);
	TestTrue(TEXT("slot colors differ"), !Slots[0].Color.Equals(Slots[1].Color));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceAttractModeTest, "PoRace.Showcase.AttractMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceAttractModeTest::RunTest(const FString& Parameters)
{
	const URaceShowcaseConfig* Cfg = GetDefault<URaceShowcaseConfig>();
	TestEqual(TEXT("attract results dwell is 6 s"), Cfg->AttractResultsDwellSeconds, 6.f);

	FRaceAttractState State;
	TestEqual(TEXT("input while inactive is None"), State.OnUserInput(), FRaceAttractState::EAction::None);

	// Hitch over MaxIdleFrameSeconds is ignored; 30 s of steady frames launches Quick Start.
	TestEqual(TEXT("45 s hitch ignored"),
		State.TickMenuIdle(45.f, Cfg->MaxIdleFrameSeconds, Cfg->IdleSeconds), FRaceAttractState::EAction::None);
	TestFalse(TEXT("still inactive after hitch"), State.bActive);

	FRaceAttractState::EAction Act = FRaceAttractState::EAction::None;
	for (int32 i = 0; i < 30 * 60 + 30; ++i)
	{
		Act = State.TickMenuIdle(1.f / 60.f, Cfg->MaxIdleFrameSeconds, Cfg->IdleSeconds);
		if (Act != FRaceAttractState::EAction::None) break;
	}
	TestEqual(TEXT("30 s idle launches Quick Start"), Act, FRaceAttractState::EAction::LaunchQuickStart);
	TestTrue(TEXT("attract mode active"), State.bActive);

	// 5.5 s results dwell does not cycle yet; 6.0+ s cycles and resets dwell.
	TestEqual(TEXT("5.5 s dwell waits"), State.TickResultsDwell(5.5f, Cfg->AttractResultsDwellSeconds), FRaceAttractState::EAction::None);
	TestEqual(TEXT("6.0+ s dwell cycles to next Quick Start"), State.TickResultsDwell(0.6f, Cfg->AttractResultsDwellSeconds), FRaceAttractState::EAction::NextQuickStart);
	TestEqual(TEXT("dwell reset after cycle"), State.ResultsDwell, 0.f);

	// Any input exits attract mode and clears timers.
	TestEqual(TEXT("input returns to menu"), State.OnUserInput(), FRaceAttractState::EAction::ReturnToMenu);
	TestFalse(TEXT("attract mode inactive after input"), State.bActive);
	TestEqual(TEXT("idle reset after input"), State.Idle, 0.f);
	TestEqual(TEXT("dwell reset after input"), State.ResultsDwell, 0.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
