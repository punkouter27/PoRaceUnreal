// URacerController: the race (or the parity testbed) on URLab's physics thread. Every step here has a twin in
// tools/racesim/race.py (race) or tools/racesim/parity_check.py (testbed); change both or the checks fail.

#include "RacerController.h"

#include "Async/Async.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NNEModelData.h"
#include "RaceContract.gen.h"
#include "RaceHUD.h"
#include "RaceModel.h"
#include "RacerGo2.h"
#include "RacerHumanoid.h"
#include "RacerUnite.h"
#include "RaceNames.h"
#include "RaceSha256.h"
#include "Unite/armored_racing_crab.gen.h"
#include "Unite/go2.gen.h"
#include "Unite/racing_beetle_bot.gen.h"
#include "Unite/racing_cheetah.gen.h"
#include "Unite/racing_greyhound.gen.h"
#include "Unite/robot_ostrich_racer.gen.h"
#include "Unite/unitree_r1_a5.gen.h"

DEFINE_LOG_CATEGORY(LogRace);

using namespace RaceContract;

static_assert(mjVERSION_HEADER == RaceContract::MuJoCoVersionHeader, "URLab's MuJoCo is not the version the brains are gated on (tools/racesim/contract.py)");

std::atomic<int32> URacerController::CheckFailures = 0;

ARaceGameMode::ARaceGameMode()
{
	DefaultPawnClass = nullptr;
	HUDClass = ARaceHUD::StaticClass();
	PlayerControllerClass = ARacePlayerController::StaticClass();
}

namespace
{
	FString JsonRow(const double* X, int32 N)
	{
		FString Out = TEXT("[");
		for (int32 i = 0; i < N; ++i) Out += FString::Printf(TEXT("%s%.17g"), i ? TEXT(", ") : TEXT(""), X[i]);
		return Out + TEXT("]");
	}

	FString JsonRow(const float* X, int32 N)
	{
		FString Out = TEXT("[");
		for (int32 i = 0; i < N; ++i) Out += FString::Printf(TEXT("%s%.9g"), i ? TEXT(", ") : TEXT(""), X[i]);
		return Out + TEXT("]");
	}

	FString CtrlJsonStr(const FJsonObject& O, const TCHAR* Key)
	{
		FString V;
		return O.TryGetStringField(Key, V) ? V : FString();
	}

	bool VerifyUniteSidecarFields(
		const FString& CreatureId,
		int32 ExpectedContractVersion,
		const char* ExpectedMujocoVersion,
		int32 ExpectedNObs,
		int32 ExpectedNAction,
		bool (*VerifyHashesFn)(const char*, const char*, const char*),
		const FString& OnnxFullPath,
		FString& OutError)
	{
		auto MujocoCompatible = [](const FString& Actual, const char* Expected) -> bool
		{
			const FString Exp = UTF8_TO_TCHAR(Expected);
			return Actual == Exp || (Exp == TEXT("4.2.0") && Actual == TEXT("4.1.0"));
		};

		// 1. Verify contracts.lock.json matches generated header (R14, R26, R46).
		const TSharedPtr<FJsonObject> LockJson = Race::ReadJson(FPaths::Combine(FPaths::ProjectDir(), TEXT("contracts.lock.json")));
		const TArray<TSharedPtr<FJsonValue>>* Creatures = nullptr;
		if (!LockJson || !LockJson->TryGetArrayField(TEXT("creatures"), Creatures))
		{
			OutError = TEXT("cannot read contracts.lock.json");
			return false;
		}
		bool bLocked = false;
		for (const TSharedPtr<FJsonValue>& V : *Creatures)
		{
			const TSharedPtr<FJsonObject> E = V->AsObject();
			if (!E.IsValid() || CtrlJsonStr(*E, TEXT("id")) != CreatureId) continue;
			int32 Version = 0;
			E->TryGetNumberField(TEXT("contract_version"), Version);
			const TSharedPtr<FJsonObject>* H = nullptr;
			if (!E->TryGetObjectField(TEXT("hashes"), H) || !H || !(*H).IsValid()) continue;
			const FString LI = CtrlJsonStr(**H, TEXT("interface_sha256"));
			const FString LM = CtrlJsonStr(**H, TEXT("morphology_sha256"));
			const FString LP = CtrlJsonStr(**H, TEXT("physics_sha256"));
			const FString LMj = CtrlJsonStr(*E, TEXT("mujoco"));
			if (Version == ExpectedContractVersion
				&& MujocoCompatible(LMj, ExpectedMujocoVersion)
				&& VerifyHashesFn(TCHAR_TO_UTF8(*LI), TCHAR_TO_UTF8(*LM), TCHAR_TO_UTF8(*LP)))
			{
				bLocked = true;
			}
		}
		if (!bLocked)
		{
			OutError = FString::Printf(TEXT("contracts.lock.json %s entry does not match generated header"), *CreatureId);
			return false;
		}

		// 2. Verify sidecar policy.json and ONNX hash (R10, R14, R41, R46).
		if (!FPaths::FileExists(OnnxFullPath))
		{
			OutError = FString::Printf(TEXT("missing ONNX at %s"), *OnnxFullPath);
			return false;
		}
		const FString SidecarPath = FPaths::ChangeExtension(OnnxFullPath, TEXT("json"));
		const TSharedPtr<FJsonObject> Sc = Race::ReadJson(SidecarPath);
		if (!Sc)
		{
			OutError = FString::Printf(TEXT("missing sidecar at %s"), *SidecarPath);
			return false;
		}
		const FString SI = CtrlJsonStr(*Sc, TEXT("interface_sha256"));
		const FString SM = CtrlJsonStr(*Sc, TEXT("morphology_sha256"));
		const FString SP = CtrlJsonStr(*Sc, TEXT("physics_sha256"));
		if (CtrlJsonStr(*Sc, TEXT("creature")) != CreatureId
			|| !VerifyHashesFn(TCHAR_TO_UTF8(*SI), TCHAR_TO_UTF8(*SM), TCHAR_TO_UTF8(*SP)))
		{
			OutError = FString::Printf(TEXT("sidecar creature or hashes do not match %s contract"), *CreatureId);
			return false;
		}
		int32 ContractVer = 0, NObs = -1, NAct = -1;
		Sc->TryGetNumberField(TEXT("contract_version"), ContractVer);
		Sc->TryGetNumberField(TEXT("n_obs"), NObs);
		Sc->TryGetNumberField(TEXT("n_action"), NAct);
		if (ContractVer != ExpectedContractVersion)
		{
			OutError = FString::Printf(TEXT("contract_version %d != %d"), ContractVer, ExpectedContractVersion);
			return false;
		}
		if (NObs != ExpectedNObs || NAct != ExpectedNAction)
		{
			OutError = FString::Printf(TEXT("shape %d->%d != %d->%d"), NObs, NAct, ExpectedNObs, ExpectedNAction);
			return false;
		}
		if (!MujocoCompatible(CtrlJsonStr(*Sc, TEXT("mujoco")), ExpectedMujocoVersion))
		{
			OutError = TEXT("sidecar mujoco version mismatch");
			return false;
		}
		bool bPortable = false;
		Sc->TryGetBoolField(TEXT("portable"), bPortable);
		if (!bPortable)
		{
			OutError = FString::Printf(TEXT("%s brain is not portable (R41)"), *CreatureId);
			return false;
		}
		if (CtrlJsonStr(*Sc, TEXT("policy_sha256")) != RaceSha256::HexFile(OnnxFullPath))
		{
			OutError = TEXT("policy_sha256 mismatch against ONNX bytes");
			return false;
		}
		return true;
	}

#define PORACE_MAKE_CONTRACT_DESC(NS) \
	FUniteContractDesc{ \
		NS::kCreature, NS::kContractVersion, NS::kMujocoVersion, \
		NS::kNObs, NS::kNAction, NS::kNRoles, NS::kControlDt, \
		NS::kRoleMask, NS::kRoleDefaults, \
		&NS::BuildObs, &NS::MapAction, &NS::VerifySidecarHashes }

	const FUniteContractDesc* FindUniteContract(const FString& CreatureId)
	{
		static const FUniteContractDesc kContracts[] = {
			PORACE_MAKE_CONTRACT_DESC(UniteContract_go2),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_unitree_r1_a5),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_racing_cheetah),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_racing_greyhound),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_robot_ostrich_racer),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_armored_racing_crab),
			PORACE_MAKE_CONTRACT_DESC(UniteContract_racing_beetle_bot),
		};
		for (const FUniteContractDesc& Desc : kContracts)
		{
			if (CreatureId == UTF8_TO_TCHAR(Desc.Creature)) return &Desc;
		}
		return nullptr;
	}
#undef PORACE_MAKE_CONTRACT_DESC

	bool VerifyUniteSidecar(const FString& CreatureId, const FString& OnnxFullPath, FString& OutError)
	{
		if (const FUniteContractDesc* Desc = FindUniteContract(CreatureId))
		{
			return VerifyUniteSidecarFields(
				CreatureId,
				Desc->ContractVersion,
				Desc->MujocoVersion,
				Desc->NObs,
				Desc->NAction,
				Desc->VerifySidecarHashes,
				OnnxFullPath,
				OutError);
		}
		OutError = FString::Printf(TEXT("unsupported UNITE creature %s"), *CreatureId);
		return false;
	}

	bool VerifyUniteGo2Sidecar(const FString& OnnxFullPath, FString& OutError)
	{
		return VerifyUniteSidecar(UTF8_TO_TCHAR(UniteContract_go2::kCreature), OnnxFullPath, OutError);
	}

	void ClampCommandLimitsFromTrainingCard(const FString& BrainName, double& InOutCruise, double& InOutMaxYaw, double& InOutMaxLat)
	{
		const FString CardPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectDir(), FString::Printf(TEXT("unite/brains/%s/policy.training.json"), *BrainName)));
		const TSharedPtr<FJsonObject> Card = Race::ReadJson(CardPath);
		if (!Card) return;
		const TSharedPtr<FJsonObject>* SkillObj = nullptr;
		const TSharedPtr<FJsonObject>* RangesObj = nullptr;
		if (!Card->TryGetObjectField(TEXT("skill"), SkillObj) || !SkillObj || !(*SkillObj).IsValid()) return;
		if (!(*SkillObj)->TryGetObjectField(TEXT("command_ranges"), RangesObj) || !RangesObj || !(*RangesObj).IsValid()) return;
		const TArray<TSharedPtr<FJsonValue>>* VxArr = nullptr;
		if ((*RangesObj)->TryGetArrayField(TEXT("vx"), VxArr) && VxArr && VxArr->Num() >= 2)
		{
			const double VxMax = (*VxArr)[1]->AsNumber();
			if (VxMax > 0.0) InOutCruise = FMath::Min(InOutCruise, VxMax);
		}
		const TArray<TSharedPtr<FJsonValue>>* VyArr = nullptr;
		if ((*RangesObj)->TryGetArrayField(TEXT("vy"), VyArr) && VyArr && VyArr->Num() >= 2)
		{
			const double VyMax = (*VyArr)[1]->AsNumber();
			if (VyMax > 0.0) InOutMaxLat = FMath::Min(InOutMaxLat, VyMax);
		}
		const TArray<TSharedPtr<FJsonValue>>* WzArr = nullptr;
		if ((*RangesObj)->TryGetArrayField(TEXT("wz"), WzArr) && WzArr && WzArr->Num() >= 2)
		{
			const double WzMax = (*WzArr)[1]->AsNumber();
			if (WzMax > 0.0) InOutMaxYaw = FMath::Min(InOutMaxYaw, WzMax);
		}
	}

	FLinearColor Color(const FJsonObject& O, const TCHAR* Key)
	{
		const TArray<TSharedPtr<FJsonValue>>* A;
		if (!O.TryGetArrayField(Key, A) || A->Num() < 3) return FLinearColor::White;
		return FLinearColor((float)(*A)[0]->AsNumber(), (float)(*A)[1]->AsNumber(), (float)(*A)[2]->AsNumber());
	}
}

URacerController* URacerController::Find(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<AActor> It(World); It; ++It)
		if (URacerController* C = It->FindComponentByClass<URacerController>()) return C;
	return nullptr;
}

UNNEModelData* URacerController::LoadBrainFile(const FString& Path)
{
	TArray<uint8> Bytes;
	const FString Full = FPaths::IsRelative(Path) ? FPaths::Combine(FPaths::ProjectDir(), Path) : Path;
	if (!FFileHelper::LoadFileToArray(Bytes, *Full))
	{
		UE_LOG(LogRace, Error, TEXT("brain %s: no such file"), *Full);
		return nullptr;
	}
	UNNEModelData* Data = NewObject<UNNEModelData>(this, FName(*FPaths::GetBaseFilename(Path)));
	Data->Init(TEXT("onnx"), Bytes);
	LoadedBrains.Add(Data);
	return Data;
}

void URacerController::Bind(mjModel* m, mjData* d, const TMap<int32, UMjActuator*>& ActuatorIdMap)
{
	Super::Bind(m, d, ActuatorIdMap);
	StepCount = 0;
	bReady = bStarted = bReported = bDumped = false;
	Racers.Reset();
	bRace = !TrackFingerprint.IsEmpty();
	bReady = bRace ? BindRace(m, d) : BindTestbed(m, d);
}

// --- race ---------------------------------------------------------------------------------------------------------------

bool URacerController::BindRace(mjModel* m, mjData* d)
{
	// Options: the level URL the menu opened (?Racers=blue,matt?Laps=2?Seed=7), then the command line (tests) over it
	const TCHAR* Cmd = FCommandLine::Get();
	const FURL* Url = GetWorld() ? &GetWorld()->URL : nullptr;
	auto Opt = [&](const TCHAR* Key, FString& Out) -> bool	// Key without '=': "Racers"
	{
		bool bFound = false;
		if (Url && Url->HasOption(Key)) { Out = Url->GetOption(*(FString(Key) + TEXT("=")), TEXT("")); bFound = true; }
		FString V;
		if (FParse::Value(Cmd, *(FString(Key) + TEXT("=")), V, false)) { Out = V; bFound = true; }
		return bFound;
	};
	bTest = FParse::Param(Cmd, TEXT("RaceTest"));
	FString S;
	uint64 Seed = (uint64)(FDateTime::Now().GetTicks() & 0xFFFF);
	if (Opt(TEXT("Seed"), S) && FCString::Atoi64(*S) >= 0) Seed = (uint64)FCString::Atoi64(*S);
	RequestedLaps = Opt(TEXT("Laps"), S) ? FCString::Atoi(*S) : 0;
	if (RequestedLaps <= 0 && !bTest) RequestedLaps = 1;
	const double FlipAt = Opt(TEXT("RaceFlipAt"), S) ? FCString::Atod(*S) : -1.0;
	TArray<FString> Want;	// Racers=blue,matt: who is on the grid (default every racer of the track model)
	if (Opt(TEXT("Racers"), S)) S.ToLower().ParseIntoArray(Want, TEXT(","));
	TArray<FString> RequestedSlots;	// Slots=b0,b1,...: optional per-slot UNITE brain override from 8-slot menu
	if (Opt(TEXT("Slots"), S)) S.ParseIntoArray(RequestedSlots, TEXT(","));
	// Skip pre-race intros by default (use -Intro=<sec> to opt in). Interactive races finish in <1 minute:
	// 6 s post-winner finish window and 52 s limit (tests keep 0 s window and 600 s limit).
	IntroSeconds = Opt(TEXT("Intro"), S) ? FCString::Atod(*S) : -1.0;
	const double Window = Opt(TEXT("FinishWindow"), S) ? FCString::Atod(*S) : bTest ? 0.0 : 6.0;
	bExplicitLimit = Opt(TEXT("RaceLimit"), S);
	const double Limit = bExplicitLimit ? FCString::Atod(*S) : bTest ? 600.0 : 52.0;
	Rules.FinishWindowSteps = FMath::RoundToInt64(Window / FRaceRules::Dt);
	Rules.LimitSteps = FMath::RoundToInt64(Limit / FRaceRules::Dt);
	// Slice 5: tactics on unless -NoTactics; the yellow flag on in interactive races, in a test only with -YellowFlag
	// (Unity kept regression races without it); the handicap from the menu (?Handicap=1) or -Handicap; the contact audit
	// always (it only reads), failing the test (exit 4) with -ContactGate
	Rules.bTactics = !FParse::Param(Cmd, TEXT("NoTactics"));
	Rules.bPredictiveTactics = bTest ? FParse::Param(Cmd, TEXT("PredictiveTactics")) : true;
	Rules.Yellow.bEnabled = bTest ? FParse::Param(Cmd, TEXT("YellowFlag")) : true;
	Rules.bHandicap = FParse::Param(Cmd, TEXT("Handicap")) || (Opt(TEXT("Handicap"), S) && S != TEXT("0"));
	Rules.FlipCount = Opt(TEXT("RaceFlipCount"), S) ? FMath::Max(1, FCString::Atoi(*S)) : 1;
	Rules.bAudit = true;
	bContactGate = FParse::Param(Cmd, TEXT("ContactGate"));
	if (FParse::Param(Cmd, TEXT("RaceSelfTest")))
		for (const FString& L : FRaceRules::SelfTest()) UE_LOG(LogRace, Display, TEXT("[SelfTest] %s"), *L);

	const TSharedPtr<FJsonObject> Fp = Race::LoadJson(TrackFingerprint);
	if (!Fp) return false;
	const FString TrackId = Fp->GetStringField(TEXT("track"));
	const TSharedPtr<FJsonObject> TrackJson = Race::LoadJson(FString::Printf(TEXT("data/tracks/%s.json"), *TrackId));
	if (!TrackJson || !Rules.Track.Load(*TrackJson)) { UE_LOG(LogRace, Error, TEXT("track %s: could not load"), *TrackId); return false; }

	// the training numbers over URLab's rebuild: options, the world, then every racer's body (RaceModel.h)
	RaceModel::ApplyOptions(m, *Fp->GetObjectField(TEXT("option")));
	m->opt.gravity[0] = 0.0;
	m->opt.gravity[1] = 0.0;
	m->opt.gravity[2] = -9.81;
	UE_LOG(LogRace, Display, TEXT("physics options: dt=%.4fs (%.0f Hz), gravity=(%.2f, %.2f, %.2f), impratio=%g"),
		m->opt.timestep, m->opt.timestep > 0.0 ? 1.0 / m->opt.timestep : 0.0,
		m->opt.gravity[0], m->opt.gravity[1], m->opt.gravity[2], m->opt.impratio);
	int32 Missing = RaceModel::ApplyNumbers(m, *Fp->GetObjectField(TEXT("world")), FString());
	TMap<FString, TSharedPtr<FJsonObject>> Creatures;
	Rules.Entries.Reset();
	Rules.Parked.Reset();
	ParkedPrefixes.Reset();
	ParkedRootBodies.Reset();
	bool bOk = true;
	int32 SlotIdx = 0;
	for (const TSharedPtr<FJsonValue>& V : Fp->GetArrayField(TEXT("racers")))
	{
		const FJsonObject& R = *V->AsObject();
		const FString Prefix = R.GetStringField(TEXT("prefix"));
		const FString CardFp = R.GetStringField(TEXT("fingerprint"));
		if (!Creatures.Contains(CardFp)) Creatures.Add(CardFp, Race::LoadJson(CardFp));
		const TSharedPtr<FJsonObject> CreatureFp = Creatures[CardFp];
		if (!CreatureFp) { bOk = false; ++SlotIdx; continue; }
		Missing += RaceModel::ApplyNumbers(m, *CreatureFp->GetObjectField(TEXT("model")), Prefix);

		const FString CardName = R.GetStringField(TEXT("card"));
		const TSharedPtr<FJsonObject> Card = Race::LoadJson(FString::Printf(TEXT("data/characters/%s.json"), *CardName));
		if (!Card) { bOk = false; ++SlotIdx; continue; }
		const FString CreatureId = R.GetStringField(TEXT("creature"));
		FString LocoName = R.GetStringField(TEXT("brain"));
		if (RequestedSlots.IsValidIndex(SlotIdx) && !RequestedSlots[SlotIdx].IsEmpty())
		{
			const FString OverrideBrain = RequestedSlots[SlotIdx];
			const FString OverrideFull = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), FString::Printf(TEXT("unite/brains/%s/policy.onnx"), *OverrideBrain)));
			FString OverrideErr;
			if (VerifyUniteSidecar(CreatureId, OverrideFull, OverrideErr))
			{
				LocoName = OverrideBrain;
			}
			else
			{
				UE_LOG(LogRace, Warning, TEXT("slot %d override brain %s refused for %s (%s); keeping %s"), SlotIdx, *OverrideBrain, *CreatureId, *OverrideErr, *LocoName);
			}
		}
		++SlotIdx;
		const FString GetupName = CtrlJsonStr(R, TEXT("getupBrain"));
		auto LoadVerifiedBrain = [&](const FString& Name, FRaceBrain& OutBrain) -> bool
		{
			if (const FRaceBrain* Cached = BrainCache.Find(Name))
			{
				return OutBrain.ShareFrom(*Cached);
			}
			const FString Rel = FString::Printf(TEXT("unite/brains/%s/policy.onnx"), *Name);
			const FString Full = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Rel));
			FString PolicyErr;
			if (!VerifyUniteSidecar(CreatureId, Full, PolicyErr))
			{
				UE_LOG(LogRace, Error, TEXT("UNITE %s brain %s refused: %s"), *CreatureId, *Name, *PolicyErr);
				return false;
			}
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *Full))
			{
				UE_LOG(LogRace, Error, TEXT("brain %s: no such file"), *Full);
				return false;
			}
			UNNEModelData* Data = NewObject<UNNEModelData>(this, FName(*Name));
			Data->Init(TEXT("onnx"), Bytes);
			LoadedBrains.Add(Data);
			if (!OutBrain.LoadFromBytes(Name, Bytes, Data)) return false;
			BrainCache.Add(Name, OutBrain);
			return true;
		};
		auto LoadOptionalBrain = [&](const TCHAR* OptName, FRaceBrain& OutBrain)
		{
			if (!OptName || !*OptName) return;
			const FString OptFull = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), FString::Printf(TEXT("unite/brains/%s/policy.onnx"), OptName)));
			if (FPaths::FileExists(OptFull)) LoadVerifiedBrain(OptName, OutBrain);
		};
		const FString Kind = Card->GetStringField(TEXT("kind"));
		TUniquePtr<FRacer> Racer;
		if (CreatureId == TEXT("go2"))
		{
			TUniquePtr<FGo2Racer> G = MakeUnique<FGo2Racer>();
			bOk &= G->Bind(m, Prefix, R.GetNumberField(TEXT("homeHeight")));
			bOk &= LoadVerifiedBrain(LocoName, G->Loco);
			if (!GetupName.IsEmpty()) LoadVerifiedBrain(GetupName, G->Getup);
			if (LocoName != TEXT("go2_walk_v2")) LoadOptionalBrain(TEXT("go2_walk_v2"), G->WalkBrain);
			LoadOptionalBrain(TEXT("go2_hop_in_place_v1"), G->VictoryHop);
			LoadOptionalBrain(TEXT("go2_stand_v1"), G->HoldPose);
			if (!G->HoldPose.IsValid()) LoadOptionalBrain(TEXT("go2_hold_centre_v1"), G->HoldPose);
			Racer = MoveTemp(G);
		}
		else if (CreatureId == TEXT("unitree_r1_a5"))
		{
			TUniquePtr<FHumanoidRacer> H = MakeUnique<FHumanoidRacer>();
			bOk &= H->Bind(m, Prefix, R.GetNumberField(TEXT("homeHeight")));
			bOk &= LoadVerifiedBrain(LocoName, H->Loco);
			if (!GetupName.IsEmpty()) LoadVerifiedBrain(GetupName, H->Getup);
			if (LocoName != TEXT("r1_walk_v12_portable")) LoadOptionalBrain(TEXT("r1_walk_v12_portable"), H->WalkBrain);
			LoadOptionalBrain(TEXT("r1_stand_v5_portable"), H->HoldPose);
			Racer = MoveTemp(H);
		}
		else if (const FUniteContractDesc* Desc = FindUniteContract(CreatureId))
		{
			TUniquePtr<FUniteRacer> U = MakeUnique<FUniteRacer>();
			bOk &= U->Bind(m, Prefix, *Desc, R.GetNumberField(TEXT("homeHeight")));
			bOk &= LoadVerifiedBrain(LocoName, U->Loco);
			if (!GetupName.IsEmpty()) LoadVerifiedBrain(GetupName, U->Getup);
			if (CreatureId == TEXT("racing_cheetah"))
			{
				if (LocoName != TEXT("racing_cheetah_base_walk_v1")) LoadOptionalBrain(TEXT("racing_cheetah_base_walk_v1"), U->WalkBrain);
				LoadOptionalBrain(TEXT("racing_cheetah_victory_bow_v1"), U->VictoryPose);
				LoadOptionalBrain(TEXT("racing_cheetah_grid_stand_v1"), U->HoldPose);
			}
			else if (CreatureId == TEXT("racing_greyhound"))
			{
				if (LocoName != TEXT("racing_greyhound_base_walk_v1")) LoadOptionalBrain(TEXT("racing_greyhound_base_walk_v1"), U->WalkBrain);
				LoadOptionalBrain(TEXT("racing_greyhound_victory_bow_v1"), U->VictoryPose);
				LoadOptionalBrain(TEXT("racing_greyhound_grid_stand_v1"), U->HoldPose);
			}
			else if (CreatureId == TEXT("robot_ostrich_racer"))
			{
				LoadOptionalBrain(TEXT("robot_ostrich_racer_finish_cheer_v1"), U->VictoryPose);
				LoadOptionalBrain(TEXT("robot_ostrich_racer_grid_stand_v1"), U->HoldPose);
			}
			else if (CreatureId == TEXT("armored_racing_crab"))
			{
				LoadOptionalBrain(TEXT("armored_racing_crab_grid_stand_v1"), U->HoldPose);
			}
			else if (CreatureId == TEXT("racing_beetle_bot"))
			{
				LoadOptionalBrain(TEXT("racing_beetle_bot_grid_stand_v1"), U->HoldPose);
			}
			Racer = MoveTemp(U);
		}
		else
		{
			UE_LOG(LogRace, Error, TEXT("racer %s: unsupported non-UNITE creature \"%s\" (kind \"%s\")"), *CardName, *CreatureId, *Kind);
			bOk = false;
			continue;
		}
		const FString Name = R.GetStringField(TEXT("name"));
		const FString PrefixNoTrail = Prefix.EndsWith(TEXT("_")) ? Prefix.LeftChop(1) : Prefix;
		if (Want.Num() && !Want.Contains(Name.ToLower()) && !Want.Contains(Prefix.ToLower()) && !Want.Contains(PrefixNoTrail.ToLower()))
		{
			UE_LOG(LogRace, Log, TEXT("racer %s (%s): parked (not on the grid)"), *Name, *Prefix);
			Rules.Parked.Add(Racer.Get());
			ParkedPrefixes.Add(Prefix);
			ParkedRootBodies.Add(m->body_rootid[Racer->BaseBody()]);
			Racers.Add(MoveTemp(Racer));
			continue;
		}
		FRaceEntry& E = Rules.Entries.AddDefaulted_GetRef();
		E.Name = Name;
		E.Color = Color(R, TEXT("color"));
		E.Cruise = R.GetNumberField(TEXT("cruise"));
		if (!bTest && LocoName == TEXT("r1_run_v2")) E.Cruise = FMath::Max(E.Cruise, 1.05);
		E.MaxYaw = R.GetNumberField(TEXT("maxYawRate"));
		E.MaxLat = FRaceRules::MaxLateral;
		ClampCommandLimitsFromTrainingCard(LocoName, E.Cruise, E.MaxYaw, E.MaxLat);
		E.bUsesUnstick = R.GetBoolField(TEXT("usesUnstick"));
		Card->TryGetBoolField(TEXT("holdsHeadingAtRest"), E.bHoldsHeading);
		Card->TryGetNumberField(TEXT("impratio"), E.ImpRatio);
		Card->TryGetNumberField(TEXT("pace"), E.Pace);
		Card->TryGetNumberField(TEXT("width"), E.Width);
		const TArray<TSharedPtr<FJsonValue>>* Feet;
		if (Card->TryGetArrayField(TEXT("footGeoms"), Feet))
			for (const TSharedPtr<FJsonValue>& F : *Feet) E.Feet.Add(Prefix + F->AsString());
		E.Racer = Racer.Get();
		UE_LOG(LogRace, Log, TEXT("racer %s (%s, %s): brain %s, cruise %.2f m/s, impratio %g"), *E.Name, *Prefix, *Kind,
			*LocoName, E.Cruise, E.ImpRatio);
		Racers.Add(MoveTemp(Racer));
	}
	mj_setConst(m, d);
	const FString Bound = RaceModel::Save(m, *FString::Printf(TEXT("model_bound_%s.mjb"), *TrackId));	// per track: parallel race tests
	Rules.Seed = Seed;
	Rules.FlipAt = FlipAt;
	Rules.StartOffset = (!bTest && RequestedLaps == 1) ? FMath::Max(0.0, Rules.Track.Length - 42.0) : 0.0;
	const double Intro = IntroSeconds >= 0.0 ? IntroSeconds : 0.0;
	Rules.IntroSteps = FMath::RoundToInt64(Intro / FRaceRules::Dt);
	UE_LOG(LogRace, Log, TEXT("MuJoCo %s, track %s (%.1f m, %s), %d racers, seed %llu, %d names missing; bound model %s"),
		UTF8_TO_TCHAR(mj_versionString()), *Rules.Track.Name, Rules.Track.Length, *Rules.Track.Terrain, Rules.Entries.Num(), Seed, Missing, *Bound);
	return bOk && Missing == 0 && Rules.Entries.Num() > 0;
}

void URacerController::PublishHud(const mjModel* M, const mjData* d)
{
	FScopeLock L(&HudLock);
	Hud.bRace = true;
	Hud.Track = Rules.Track.Name;
	Hud.Laps = Rules.Laps;
	Hud.Seed = Rules.Seed;
	Hud.Total = FMath::Max(1.0, Rules.Total - Rules.StartOffset);
	Hud.Phase = Rules.Phase;
	Hud.CountdownLeft = Rules.CountdownLeft();
	Hud.IntroLeft = Rules.IntroLeft();
	Hud.IntroSeconds = (double)Rules.IntroSteps * FRaceRules::Dt;
	Hud.bCalled = Rules.bCalled;
	Hud.bYellow = Rules.Yellow.bOut;
	Hud.bHandicap = Rules.bHandicap;
	Hud.TrackId = Rules.Track.Id;
	Hud.RaceTime = Rules.RaceTime();
	Hud.Steps = StepCount.load(std::memory_order_relaxed);
	Hud.NanInfCount = FRaceBrain::NanInfCount.load(std::memory_order_relaxed);
	const int32 InfCalls = FRaceBrain::InferenceCalls.exchange(0, std::memory_order_relaxed);
	const uint64 InfCycles = FRaceBrain::InferenceCycles.exchange(0, std::memory_order_relaxed);
	if (InfCalls > 0)
	{
		Hud.AvgInferMs = static_cast<float>((static_cast<double>(InfCycles) * FPlatformTime::GetSecondsPerCycle64() * 1000.0) / InfCalls);
	}
	Hud.Bumps = Rules.Bumps;
	const double BumpMj[3] = { Rules.LastBumpPosMj.X, Rules.LastBumpPosMj.Y, Rules.LastBumpPosMj.Z };
	Hud.LastBumpPosUE = MjUtils::MjToUEPosition(BumpMj);
	Hud.LastBumpImpulseN = Rules.LastBumpImpulseN;
	Hud.ContactAuditLine = Rules.Audit.Line();
	Hud.RecentEvents.Reset();
	const int32 EvStart = FMath::Max(0, Rules.Events.Num() - 6);
	for (int32 ei = EvStart; ei < Rules.Events.Num(); ++ei) Hud.RecentEvents.Add(Rules.Events[ei]);

	// Sample per-racer contact impulses & slip speed from current mjData (zero allocs).
	Hud.Rows.SetNum(Rules.Entries.Num());
	double Mean = 0.0;
	int32 Running = 0;
	const TArray<int32> Order = Rules.Standings();
	for (int32 k = 0; k < Order.Num(); ++k)
	{
		const FRaceEntry& E = Rules.Entries[Order[k]];
		FRaceHudRow& Row = Hud.Rows[k];
		Row.Name = E.Name;
		Row.Color = E.Color;
		Row.Distance = FMath::Max(0.0, E.Distance - Rules.StartOffset);
		Row.FinishTime = E.FinishTime;
		Row.Speed = E.Speed;
		Row.Lap = E.Lap;
		Row.Place = E.Place;
		Row.State = E.State;
		Row.bGettingUp = E.Racer->Recovering();
		Row.Intent = E.Intent;
		Row.HeadStart = E.HeadStart;
		Row.BaseBody = E.Racer->BaseBody();
		Row.PosUE = MjUtils::MjToUEPosition(d->qpos + E.Racer->RootQpos());
		Row.YawRad = static_cast<float>(E.Racer->Yaw(d));
		Row.TargetCmd = FVector(E.Racer->Target[0], E.Racer->Target[1], E.Racer->Target[2]);
		Row.MeanJointVel = E.Racer->MeanJointVelocity(d);
		Row.TorqueStress = M ? E.Racer->TorqueStress(M, d) : 0.f;

		// Pre-fall ZMP / angular-velocity instability score [0..1]
		const int32 RootV = E.Racer->RootDof();
		const double Up = E.Racer->UpZBase(d);
		const double Wx = d->qvel[RootV + 3], Wy = d->qvel[RootV + 4];
		const double TiltScore = FMath::Clamp((0.92 - Up) / 0.45, 0.0, 1.0);
		const double AngScore = FMath::Clamp(std::sqrt(Wx * Wx + Wy * Wy) / 3.5, 0.0, 1.0);
		Row.InstabilityScore = static_cast<float>(FMath::Max(TiltScore, AngScore * 0.85));

		// Extrapolated capture point: r_com + v_com / sqrt(g / z_home)
		const double ZHome = FMath::Max(E.Racer->HomeHeight, 0.15);
		const double Omega0 = std::sqrt(9.81 / ZHome);
		const double CpMj[3] = {
			d->qpos[E.Racer->RootQpos() + 0] + d->qvel[RootV + 0] / Omega0,
			d->qpos[E.Racer->RootQpos() + 1] + d->qvel[RootV + 1] / Omega0,
			0.02
		};
		Row.CapturePointUE = MjUtils::MjToUEPosition(CpMj);

		// Max foot contact normal force & tangential slip speed
		Row.FootImpulseN = 0.f;
		Row.FootSlipSpeed = 0.f;
		if (M)
		{
			const int32 RootId = M->body_rootid[Row.BaseBody];
			for (int32 ci = 0; ci < d->ncon; ++ci)
			{
				const mjContact& C = d->contact[ci];
				const int32 R0 = M->body_rootid[M->geom_bodyid[C.geom[0]]];
				const int32 R1 = M->body_rootid[M->geom_bodyid[C.geom[1]]];
				if (R0 != RootId && R1 != RootId) continue;
				const int32 Other = (R0 == RootId) ? R1 : R0;
				if (Other != 0) continue; // ground contact
				mjtNum Wrench[6] = {};
				mj_contactForce(M, d, ci, Wrench);
				Row.FootImpulseN = FMath::Max(Row.FootImpulseN, static_cast<float>(std::abs(Wrench[0])));
				const double Slip = std::sqrt(d->qvel[RootV] * d->qvel[RootV] + d->qvel[RootV + 1] * d->qvel[RootV + 1]);
				Row.FootSlipSpeed = FMath::Max(Row.FootSlipSpeed, static_cast<float>(Slip));
			}
		}
		if (E.FinishTime < 0.0) { Mean += E.Distance; ++Running; }
	}
	FVector2D T;
	Rules.Track.PointAt(Running ? Mean / Running : (Order.Num() ? Rules.Entries[Order[0]].Distance : 0.0), T);
	Hud.TangentUE = FVector(T.X, -T.Y, 0.0);
}

void URacerController::Finish()
{
	bReported = true;
	const FString Line = Rules.ResultLine();
	UE_LOG(LogRace, Display, TEXT("[Race] %s"), *Line);
	for (const FString& Ev : Rules.Events) UE_LOG(LogRace, Display, TEXT("[Event] %s"), *Ev);
	UE_LOG(LogRace, Display, TEXT("[ContactAudit] %s"), *Rules.Audit.Line());
	const TArray<FString> Gate = bContactGate ? Rules.Audit.Failures() : TArray<FString>();
	for (const FString& F : Gate) UE_LOG(LogRace, Error, TEXT("[ContactGate] FAIL %s"), *F);
	{
		FScopeLock L(&HudLock);
		Hud.Result = Line;
	}
	if (!bTest) return;
	// 1: not everyone finished (unless the test asked for a short race with -RaceLimit); 3: a check failed;
	// 4: -ContactGate and a contact class stayed past its limit (Unity's exit 4)
	const bool bAllHome = Rules.Finished == Rules.Entries.Num();
	const int32 Code = CheckFailures.load() > 0 ? 3 : Gate.Num() ? 4 : (!bAllHome && !bExplicitLimit) ? 1 : 0;
	UE_LOG(LogRace, Display, TEXT("[RaceTest] exit %d (%d check failures)"), Code, CheckFailures.load());
	AsyncTask(ENamedThreads::GameThread, [Code] { FPlatformMisc::RequestExitWithStatus(false, (uint8)Code); });
}

// --- testbed ------------------------------------------------------------------------------------------------------------

bool URacerController::BindTestbed(mjModel* m, mjData* d)
{
	const TCHAR* Cmdline = FCommandLine::Get();
	Home.Reset(); DumpSlots.Reset(); ReplayAct.Reset(); ReplayCtrl.Reset(); Recorded.Reset(); RecordedObs.Reset(); RecordedAct.Reset();
	RecordSteps = 0;
	FString S;
	if (FParse::Value(Cmdline, TEXT("RaceMode="), S)) Mode = S == TEXT("Replay") ? ERaceControlMode::Replay : ERaceControlMode::Policy;
	FParse::Value(Cmdline, TEXT("RaceReplay="), ReplayFile);
	FParse::Value(Cmdline, TEXT("RaceDump="), DumpFile);
	bQuitWhenDone = FParse::Param(Cmdline, TEXT("RaceQuit"));
	if (FParse::Value(Cmdline, TEXT("RaceCommand="), S, false))
	{
		TArray<FString> P;
		S.ParseIntoArray(P, TEXT(","));
		if (P.Num() == 3) Command = FVector(FCString::Atod(*P[0]), FCString::Atod(*P[1]), FCString::Atod(*P[2]));
	}

	const TSharedPtr<FJsonObject> Fp = Race::LoadJson(Fingerprint);
	if (!Fp) return false;
	RaceModel::ApplyOptions(m, *Fp->GetObjectField(TEXT("option")));
	const int32 Missing = RaceModel::ApplyNumbers(m, *Fp->GetObjectField(TEXT("model")), FString());
	mj_setConst(m, d);
	const FString Bound = RaceModel::Save(m, TEXT("model_bound.mjb"));
	UE_LOG(LogRace, Log, TEXT("MuJoCo %s testbed, options from %s: timestep %.17g, impratio %g, iterations %d/%d; %d names missing; bound model %s"),
		UTF8_TO_TCHAR(mj_versionString()), *Fingerprint, m->opt.timestep, m->opt.impratio, m->opt.iterations, m->opt.ls_iterations, Missing, *Bound);

	TUniquePtr<FGo2Racer> Racer = MakeUnique<FGo2Racer>();
	bool bOk = Racer->Bind(m, FString(), 0.27) && Missing == 0;
	Testbed = Racer.Get();

	TArray<double> Q0 = Race::Numbers(Fp->GetArrayField(TEXT("qpos_home")));
	if (Mode == ERaceControlMode::Replay)
	{
		const TSharedPtr<FJsonObject> Ref = Race::LoadJson(ReplayFile);
		if (!Ref) return false;
		for (const TSharedPtr<FJsonValue>& V : Ref->GetArrayField(TEXT("actuators")))
		{
			const int32 A = Race::Find(m, mjOBJ_ACTUATOR, m->nu, V->AsString());
			bOk &= A >= 0;
			ReplayAct.Add(A);
		}
		for (const TSharedPtr<FJsonValue>& Row : Ref->GetArrayField(TEXT("ctrl")))
			for (const TSharedPtr<FJsonValue>& V : Row->AsArray()) ReplayCtrl.Add(V->AsNumber());
		Q0 = Race::Numbers(Ref->GetArrayField(TEXT("qpos0")));
		RecordSteps = (int64)(ReplayCtrl.Num() / FMath::Max(1, ReplayAct.Num())) * UniteContract_go2::kDecimation;
		UE_LOG(LogRace, Log, TEXT("replay %s: %d actuators, %lld physics steps"), *ReplayFile, ReplayAct.Num(), RecordSteps);
	}
	else
	{
		double Seconds = 0.0;
		if (FParse::Value(Cmdline, TEXT("RaceRecord="), Seconds)) RecordSteps = FMath::RoundToInt64(Seconds / m->opt.timestep);
		FString Path;
		bool bLoadedBrain = false;
		if (FParse::Value(Cmdline, TEXT("RaceBrain="), Path))
		{
			const FString Full = FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Path)) : Path;
			FString PolicyErr;
			if (!VerifyUniteGo2Sidecar(Full, PolicyErr))
			{
				UE_LOG(LogRace, Error, TEXT("UNITE go2 testbed brain %s refused: %s"), *Path, *PolicyErr);
			}
			else
			{
				TArray<uint8> Bytes;
				if (FFileHelper::LoadFileToArray(Bytes, *Full))
				{
					UNNEModelData* Data = NewObject<UNNEModelData>(this, FName(*FPaths::GetBaseFilename(Path)));
					Data->Init(TEXT("onnx"), Bytes);
					LoadedBrains.Add(Data);
					bLoadedBrain = Racer->Loco.LoadFromBytes(FPaths::GetBaseFilename(Path), Bytes, Data);
				}
			}
		}
		else if (Brain.Get())
		{
			bLoadedBrain = Racer->Loco.Load(Brain.Get());
		}
		if (!bLoadedBrain) { UE_LOG(LogRace, Warning, TEXT("no brain: the Go2 holds its home pose")); }
		else { UE_LOG(LogRace, Log, TEXT("brain %s: %d inputs%s"), *Racer->Loco.Label, Racer->Loco.NumIn, Racer->Loco.bUsingFallback ? TEXT(" (FRaceOnnxMlp)") : TEXT("")); }
	}

	const TArray<TSharedPtr<FJsonValue>>& Names = Fp->GetArrayField(TEXT("qpos_names"));
	for (int32 i = 0; i < Names.Num() && i < Q0.Num(); ++i)
	{
		const int32 Slot = Race::QposSlot(m, Names[i]->AsString());
		UE_CLOG(Slot < 0, LogRace, Error, TEXT("no qpos slot %s"), *Names[i]->AsString());
		bOk &= Slot >= 0;
		DumpSlots.Add(Slot);
		if (Slot >= 0) Home.Emplace(Slot, Q0[i]);
	}
	Racers.Add(MoveTemp(Racer));
	UE_LOG(LogRace, Log, TEXT("racer bound: %s, nq %d nv %d nu %d nbody %d, mode %s, command (%.2f, %.2f, %.2f), record %lld steps"),
		bOk ? TEXT("ok") : TEXT("FAILED"), (int32)m->nq, (int32)m->nv, (int32)m->nu, (int32)m->nbody,
		Mode == ERaceControlMode::Replay ? TEXT("Replay") : TEXT("Policy"), Command.X, Command.Y, Command.Z, RecordSteps);
	return bOk;
}

void URacerController::StartPose(const mjModel* m, mjData* d) const
{
	// sim.py reset(): the home keyframe, zero velocity, ctrl at the default pose, then forward
	mj_resetData(m, d);
	for (const TPair<int32, double>& Q : Home) d->qpos[Q.Key] = Q.Value;
	static const TCHAR* Names[] = { TEXT("FL_hip"), TEXT("FL_thigh"), TEXT("FL_calf"), TEXT("FR_hip"), TEXT("FR_thigh"), TEXT("FR_calf"),
		TEXT("RL_hip"), TEXT("RL_thigh"), TEXT("RL_calf"), TEXT("RR_hip"), TEXT("RR_thigh"), TEXT("RR_calf") };
	for (int32 j = 0; j < UniteContract_go2::kNAction; ++j)
	{
		const int32 A = Race::Find(m, mjOBJ_ACTUATOR, m->nu, Names[j]);
		if (A >= 0) d->ctrl[A] = UniteContract_go2::kRoleDefaults[j];
	}
	mj_forward(m, d);
}

// --- the step -----------------------------------------------------------------------------------------------------------

void URacerController::ComputeAndApply(mjModel* m, mjData* d, uint8 Source)
{
	if (!bReady) return;
	const int64 Step = StepCount.load(std::memory_order_relaxed);

	if (bRace)
	{
		if (!bStarted && !bGameReady.load(std::memory_order_acquire))
		{
			const double Now = FPlatformTime::Seconds();
			if (Now > WaitLogAt) { WaitLogAt = Now + 10.0; UE_LOG(LogRace, Log, TEXT("race: waiting for the first drawn frame")); }
			return;	// the model runs uncontrolled meanwhile; Setup resets it completely
		}
		if (bRestartRequested.exchange(false, std::memory_order_acq_rel))
		{
			bStarted = false;
			bReported = false;
		}
		if (!bStarted)
		{
			Rules.Setup(m, d, RequestedLaps);
			bStarted = true;
			UE_LOG(LogRace, Log, TEXT("race: %s, %d laps, %.1f m, seed %llu"), *Rules.Track.Name, Rules.Laps, Rules.Total, Rules.Seed);
		}
		if (!Rules.Over())
		{
			Rules.PreStep(m, d);
			Rules.Control(m, d);
		}
		else
		{
			for (FRaceEntry& E : Rules.Entries) { E.Racer->Target[0] = E.Racer->Target[1] = E.Racer->Target[2] = 0.0; E.Racer->Control(m, d); }
			if (!bReported) Finish();
		}
		++StepCount;
		if (Step % 10 == 0 || Rules.Over()) PublishHud(m, d);
		return;
	}

	// testbed
	if (Step == 0) StartPose(m, d);
	if (RecordSteps > 0 && !bDumped && Step <= RecordSteps)	// qpos before this step; sample RecordSteps is the final state
	{
		for (const int32 Slot : DumpSlots) Recorded.Add(Slot >= 0 ? d->qpos[Slot] : 0.0);
		if (Step == RecordSteps) WriteDump(m);
	}
	if (Mode == ERaceControlMode::Replay)
	{
		const int64 C = Step / UniteContract_go2::kDecimation;
		const int32 N = ReplayAct.Num();
		if (N > 0 && (C + 1) * N <= ReplayCtrl.Num())
			for (int32 a = 0; a < N; ++a) d->ctrl[ReplayAct[a]] = ReplayCtrl[C * N + a];
	}
	else
	{
		FGo2Racer& R = *Testbed;
		R.Target[0] = Command.X;
		R.Target[1] = Command.Y;
		R.Target[2] = Command.Z;
		R.Control(m, d);
		if (R.bDecided && RecordSteps > 0 && !bDumped)
		{
			RecordedObs.Append(R.Obs, UniteContract_go2::kNObs);
			RecordedAct.Append(R.LastAction, UniteContract_go2::kNAction);
		}
	}
	++StepCount;
}

void URacerController::WriteDump(const mjModel* m)
{
	bDumped = true;
	const int32 Nq = DumpSlots.Num();
	const int32 Steps = Recorded.Num() / FMath::Max(1, Nq);
	FString Out = FString::Printf(TEXT("{\"mujoco\": \"%s\", \"timestep\": %.17g, \"mode\": \"%s\", \"command\": [%.9g, %.9g, %.9g],\n\"qpos\": ["),
		UTF8_TO_TCHAR(mj_versionString()), m->opt.timestep, Mode == ERaceControlMode::Replay ? TEXT("replay") : TEXT("policy"),
		Command.X, Command.Y, Command.Z);
	for (int32 s = 0; s < Steps; ++s) Out += (s ? TEXT(",\n") : TEXT("\n")) + JsonRow(Recorded.GetData() + s * Nq, Nq);
	Out += TEXT("],\n\"obs\": [");
	for (int32 k = 0; k < RecordedObs.Num() / UniteContract_go2::kNObs; ++k) Out += (k ? TEXT(",\n") : TEXT("\n")) + JsonRow(RecordedObs.GetData() + k * UniteContract_go2::kNObs, UniteContract_go2::kNObs);
	Out += TEXT("],\n\"action\": [");
	for (int32 k = 0; k < RecordedAct.Num() / UniteContract_go2::kNAction; ++k) Out += (k ? TEXT(",\n") : TEXT("\n")) + JsonRow(RecordedAct.GetData() + k * UniteContract_go2::kNAction, UniteContract_go2::kNAction);
	Out += TEXT("]}\n");
	const FString Path = FPaths::IsRelative(DumpFile) ? FPaths::Combine(FPaths::ProjectDir(), DumpFile) : DumpFile;
	const bool bSaved = FFileHelper::SaveStringToFile(Out, *Path);
	UE_LOG(LogRace, Log, TEXT("parity dump: %d steps -> %s (%s)"), Steps, *Path, bSaved ? TEXT("saved") : TEXT("SAVE FAILED"));
	if (bQuitWhenDone) AsyncTask(ENamedThreads::GameThread, [] { FPlatformMisc::RequestExit(false); });
}
