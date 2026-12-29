// Automation tests for the idle demo mode (Po Game Standard C13). Run with a renderer (never -nullrhi), e.g.
//   UnrealEditor.exe PoRaceUnreal.uproject -ExecCmds="Automation RunTests PoRace.Showcase;Quit" -unattended -nosplash
//       -nosound -windowed -ResX=1280 -ResY=720 -TestExit="Automation Test Queue Empty"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "NNEModelData.h"
#include "RaceOnnxMlp.h"
#include "Racer.h"
#include "RacerGo2.h"
#include "RaceRegistry.h"
#include "RaceSha256.h"
#include "RaceShowcase.h"
#include "Unite/armored_racing_crab.gen.h"
#include "Unite/audience_worm3.gen.h"
#include "Unite/go2.gen.h"
#include "Unite/racing_beetle_bot.gen.h"
#include "Unite/racing_cheetah.gen.h"
#include "Unite/racing_greyhound.gen.h"
#include "Unite/robot_ostrich_racer.gen.h"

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
	TestTrue(TEXT("accepts matching racing_cheetah contract hashes"),
		UniteContract_racing_cheetah::VerifySidecarHashes(
			UniteContract_racing_cheetah::kInterfaceSha256,
			UniteContract_racing_cheetah::kMorphologySha256,
			UniteContract_racing_cheetah::kPhysicsSha256));
	TestTrue(TEXT("accepts matching racing_greyhound contract hashes"),
		UniteContract_racing_greyhound::VerifySidecarHashes(
			UniteContract_racing_greyhound::kInterfaceSha256,
			UniteContract_racing_greyhound::kMorphologySha256,
			UniteContract_racing_greyhound::kPhysicsSha256));
	TestTrue(TEXT("accepts matching robot_ostrich_racer contract hashes"),
		UniteContract_robot_ostrich_racer::VerifySidecarHashes(
			UniteContract_robot_ostrich_racer::kInterfaceSha256,
			UniteContract_robot_ostrich_racer::kMorphologySha256,
			UniteContract_robot_ostrich_racer::kPhysicsSha256));
	TestTrue(TEXT("accepts matching armored_racing_crab contract hashes"),
		UniteContract_armored_racing_crab::VerifySidecarHashes(
			UniteContract_armored_racing_crab::kInterfaceSha256,
			UniteContract_armored_racing_crab::kMorphologySha256,
			UniteContract_armored_racing_crab::kPhysicsSha256));
	TestTrue(TEXT("accepts matching racing_beetle_bot contract hashes"),
		UniteContract_racing_beetle_bot::VerifySidecarHashes(
			UniteContract_racing_beetle_bot::kInterfaceSha256,
			UniteContract_racing_beetle_bot::kMorphologySha256,
			UniteContract_racing_beetle_bot::kPhysicsSha256));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceUniteRosterTest, "PoRace.Roster.QuickStart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceUniteRosterTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("walk is racer"), RaceRegistry::ClassifySkill(TEXT("walk"), TEXT("go2")), ERacePackageRole::Racer);
	TestEqual(TEXT("walk_slow is racer"), RaceRegistry::ClassifySkill(TEXT("walk_slow"), TEXT("unitree_r1_a5")), ERacePackageRole::Racer);
	TestEqual(TEXT("trotting_pace is racer"), RaceRegistry::ClassifySkill(TEXT("trotting_pace"), TEXT("go2")), ERacePackageRole::Racer);
	TestEqual(TEXT("getup is getup"), RaceRegistry::ClassifySkill(TEXT("getup"), TEXT("go2")), ERacePackageRole::Getup);
	TestEqual(TEXT("self_right_ostrich is getup"), RaceRegistry::ClassifySkill(TEXT("self_right_ostrich"), TEXT("robot_ostrich_racer")), ERacePackageRole::Getup);
	TestEqual(TEXT("self_right_beetle is getup"), RaceRegistry::ClassifySkill(TEXT("self_right_beetle"), TEXT("racing_beetle_bot")), ERacePackageRole::Getup);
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
		A.Name = TEXT("Go2"); A.Creature = TEXT("go2"); A.Brain = TEXT("go2_walk_v2"); A.Skill = TEXT("walk");
		A.Role = ERacePackageRole::Racer; A.bReady = true;
		FRaceRacerInfo& B = Two.AddDefaulted_GetRef();
		B.Name = TEXT("Unitree R1"); B.Creature = TEXT("unitree_r1_a5"); B.Brain = TEXT("r1_walk_v12_portable"); B.Skill = TEXT("walk");
		B.Role = ERacePackageRole::Racer; B.bReady = true;
	}
	TestTrue(TEXT("2 racers fill 8 Quick Start slots"), RaceRegistry::QuickStartLineup(Two, 8, Slots, &Why));
	TestEqual(TEXT("8 slots created"), Slots.Num(), 8);
	TestEqual(TEXT("slot 0 is go2"), Slots[0].Brain, FString(TEXT("go2_walk_v2")));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceOnnxMlpParityTest, "PoRace.OnnxMlp.Parity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceOnnxMlpParityTest::RunTest(const FString& Parameters)
{
	const FString BrainsDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("unite/brains"));
	TArray<FString> SubDirs;
	IFileManager::Get().FindFiles(SubDirs, *FPaths::Combine(BrainsDir, TEXT("*")), false, true);
	SubDirs.Sort();
	TestTrue(TEXT("at least one deployed UNITE brain exists"), SubDirs.Num() > 0);

	int32 Tested = 0;
	for (const FString& Sub : SubDirs)
	{
		const FString Full = FPaths::Combine(BrainsDir, Sub, TEXT("policy.onnx"));
		if (!FPaths::FileExists(Full)) continue;
		TArray<uint8> Bytes;
		if (!TestTrue(FString::Printf(TEXT("read %s"), *Sub), FFileHelper::LoadFileToArray(Bytes, *Full))) continue;

		FRaceOnnxMlp Mlp;
		FString Err;
		if (!TestTrue(FString::Printf(TEXT("FRaceOnnxMlp::Load %s (%s)"), *Sub, *Err), Mlp.Load(Bytes, &Err))) continue;

		UNNEModelData* Data = NewObject<UNNEModelData>(GetTransientPackage(), FName(*FString::Printf(TEXT("TestOrt_%s"), *Sub)));
		Data->Init(TEXT("onnx"), Bytes);
		FRaceBrain OrtBrain;
		if (!TestTrue(FString::Printf(TEXT("ORT load %s"), *Sub), OrtBrain.Load(Data))) continue;
		TestEqual(FString::Printf(TEXT("input size match %s"), *Sub), Mlp.GetInputSize(), OrtBrain.NumIn);

		const int32 NIn = Mlp.GetInputSize();
		const int32 NOut = Mlp.GetOutputSize();
		TArray<float> Obs, OutMlp, OutOrt;
		Obs.SetNumUninitialized(NIn);
		OutMlp.SetNumZeroed(NOut);
		OutOrt.SetNumZeroed(NOut);

		FRandomStream Rng(1337 + Tested);
		float Worst = 0.f;
		for (int32 Trial = 0; Trial < 8; ++Trial)
		{
			for (int32 i = 0; i < NIn; ++i) Obs[i] = Rng.FRandRange(-2.f, 2.f);
			TestTrue(TEXT("MLP Run"), Mlp.Run(Obs.GetData(), OutMlp.GetData(), NOut));
			TestTrue(TEXT("ORT Run"), OrtBrain.Run(Obs.GetData(), OutOrt.GetData(), NOut));
			for (int32 j = 0; j < NOut; ++j)
			{
				Worst = FMath::Max(Worst, FMath::Abs(OutMlp[j] - OutOrt[j]));
			}
		}
		TestTrue(FString::Printf(TEXT("%s max abs diff %.3e < 1e-5"), *Sub, Worst), Worst < 1e-5f);
		++Tested;
	}
	TestTrue(TEXT("tested at least 9 deployed brains"), Tested >= 9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRaceVictoryBrainsTest, "PoRace.Showcase.VictoryBrains",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRaceVictoryBrainsTest::RunTest(const FString& Parameters)
{
	auto LoadBrain = [&](const TCHAR* Name, FRaceBrain& Out) -> bool
	{
		const FString Full = FPaths::Combine(FPaths::ProjectDir(), TEXT("unite/brains"), Name, TEXT("policy.onnx"));
		TArray<uint8> Bytes;
		if (!TestTrue(FString::Printf(TEXT("read %s"), Name), FFileHelper::LoadFileToArray(Bytes, *Full))) return false;
		return TestTrue(FString::Printf(TEXT("load %s"), Name), Out.LoadFromBytes(Name, Bytes, nullptr));
	};

	FGo2Racer R;
	if (!LoadBrain(TEXT("go2_walk_v2"), R.Loco)) return false;
	if (!LoadBrain(TEXT("go2_getup_v2"), R.Getup)) return false;
	if (!LoadBrain(TEXT("go2_hop_in_place_v1"), R.VictoryHop)) return false;
	if (!LoadBrain(TEXT("go2_hold_centre_v1"), R.HoldPose)) return false;

	R.PostFinishMode = ERacePostFinishMode::None;
	R.SetRecoveringModeForTest(false);
	TestEqual(TEXT("racing uses loco"), R.SelectActiveBrain().Label, FString(TEXT("go2_walk_v2")));

	R.PostFinishMode = ERacePostFinishMode::Hold;
	TestEqual(TEXT("finished non-winner uses hold pose"), R.SelectActiveBrain().Label, FString(TEXT("go2_hold_centre_v1")));

	R.PostFinishMode = ERacePostFinishMode::Celebrate;
	TestEqual(TEXT("finished winner uses victory hop"), R.SelectActiveBrain().Label, FString(TEXT("go2_hop_in_place_v1")));

	R.SetRecoveringModeForTest(true);
	TestEqual(TEXT("fallen/recovering still prioritizes getup after finish"), R.SelectActiveBrain().Label, FString(TEXT("go2_getup_v2")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
