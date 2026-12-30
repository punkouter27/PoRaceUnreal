#include "RaceRegistry.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RaceNames.h"
#include "RaceSha256.h"

namespace
{
	constexpr int32 kContractMajor = 4;

	TArray<FString> JsonFiles(const FString& RelDir)
	{
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(FPaths::ProjectDir(), RelDir, TEXT("*.json")), true, false);
		Names.Sort();
		return Names;
	}

	FString RegJsonStr(const FJsonObject& O, const TCHAR* Key)
	{
		FString V;
		return O.TryGetStringField(Key, V) ? V : FString();
	}

	FString CreatureDisplayName(const FString& Creature)
	{
		if (Creature == TEXT("go2")) return TEXT("Go2");
		if (Creature == TEXT("unitree_r1_a5")) return TEXT("Unitree R1");
		if (Creature == TEXT("audience_worm3")) return TEXT("Audience Worm3");
		if (Creature == TEXT("audience_spider8")) return TEXT("Audience Spider8");
		if (Creature == TEXT("racing_cheetah")) return TEXT("Racing Cheetah");
		if (Creature == TEXT("racing_greyhound")) return TEXT("Racing Greyhound");
		if (Creature == TEXT("robot_ostrich_racer")) return TEXT("Robot Ostrich");
		if (Creature == TEXT("armored_racing_crab")) return TEXT("Racing Crab");
		if (Creature == TEXT("racing_beetle_bot")) return TEXT("Racing Beetle");
		if (Creature == TEXT("racing_panther")) return TEXT("Racing Panther");
		FString Out = Creature;
		Out.ReplaceInline(TEXT("_"), TEXT(" "));
		return Out;
	}

	int32 RacerSkillRank(const FString& Skill)
	{
		const FString Sk = Skill.TrimStartAndEnd().ToLower();
		if (Sk == TEXT("run") || Sk == TEXT("sprint")) return 0;
		if (Sk == TEXT("walk")) return 1;
		if (Sk == TEXT("trotting_pace") || Sk == TEXT("trot") || Sk == TEXT("jog")) return 2;
		if (Sk == TEXT("walk_slow")) return 3;
		return 4;
	}

	int32 CreatureOrderRank(const FString& Creature)
	{
		if (Creature == TEXT("go2")) return 0;
		if (Creature == TEXT("unitree_r1_a5")) return 1;
		return 2;
	}

	int32 TrailingVersionNumber(const FString& Name)
	{
		TArray<FString> Parts;
		Name.ParseIntoArray(Parts, TEXT("_"));
		for (int32 i = Parts.Num() - 1; i >= 0; --i)
		{
			if (Parts[i].StartsWith(TEXT("v")) && Parts[i].Len() > 1)
			{
				const FString Digits = Parts[i].Mid(1);
				if (Digits.IsNumeric()) return FCString::Atoi(*Digits);
			}
		}
		return 0;
	}

	/** A creature fingerprint's mass: its own bodies (not the "optional" scene around it). */
	double FingerprintMass(const FString& RelPath)
	{
		if (RelPath.IsEmpty()) return 0.0;
		const TSharedPtr<FJsonObject> Fp = Race::ReadJson(FPaths::Combine(FPaths::ProjectDir(), RelPath));
		if (!Fp) return 0.0;
		double Mass = 0.0;
		if (Fp->TryGetNumberField(TEXT("mass"), Mass)) return Mass;
		const TSharedPtr<FJsonObject>* Model;
		const TSharedPtr<FJsonObject>* Bodies;
		if (!Fp->TryGetObjectField(TEXT("model"), Model) || !(*Model)->TryGetObjectField(TEXT("bodies"), Bodies)) return 0.0;
		for (const TPair<FString, TSharedPtr<FJsonValue>> B : (*Bodies)->Values)
		{
			bool bOptional = false;
			B.Value->AsObject()->TryGetBoolField(TEXT("optional"), bOptional);
			if (!bOptional) Mass += B.Value->AsObject()->GetNumberField(TEXT("mass"));
		}
		return Mass;
	}
}

ERacePackageRole RaceRegistry::ClassifySkill(const FString& Skill, const FString& Creature)
{
	const FString Sk = Skill.TrimStartAndEnd().ToLower();
	const FString Cid = Creature.TrimStartAndEnd().ToLower();
	if (Cid.StartsWith(TEXT("audience_")) || Sk == TEXT("crawl_patrol"))
	{
		return ERacePackageRole::Spectator;
	}
	if (Sk == TEXT("getup") || Sk == TEXT("get_up") || Sk == TEXT("stand_up") || Sk == TEXT("recover")
		|| Sk.StartsWith(TEXT("self_right")))
	{
		return ERacePackageRole::Getup;
	}
	if (Sk == TEXT("walk") || Sk == TEXT("run") || Sk == TEXT("sprint") || Sk == TEXT("walk_slow")
		|| Sk == TEXT("loco") || Sk == TEXT("jog") || Sk == TEXT("trot") || Sk == TEXT("trotting_pace"))
	{
		return ERacePackageRole::Racer;
	}
	return ERacePackageRole::Other;
}

FLinearColor RaceRegistry::SlotColor(int32 SlotIndex)
{
	static const FLinearColor Palette[8] = {
		FLinearColor(0.00f, 0.45f, 0.70f, 1.f),	// blue
		FLinearColor(0.90f, 0.62f, 0.00f, 1.f),	// orange
		FLinearColor(0.00f, 0.62f, 0.45f, 1.f),	// bluish green
		FLinearColor(0.84f, 0.37f, 0.00f, 1.f),	// vermillion
		FLinearColor(0.80f, 0.47f, 0.65f, 1.f),	// reddish purple
		FLinearColor(0.34f, 0.71f, 0.91f, 1.f),	// sky blue
		FLinearColor(0.94f, 0.89f, 0.26f, 1.f),	// yellow
		FLinearColor(0.95f, 0.95f, 0.95f, 1.f),	// bright neutral
	};
	const int32 Idx = ((SlotIndex % 8) + 8) % 8;
	return Palette[Idx];
}

bool RaceRegistry::QuickStartLineup(const TArray<FRaceRacerInfo>& All, int32 NumSlots, TArray<FRaceQuickStartSlot>& OutSlots, FString* Why)
{
	OutSlots.Reset();
	TArray<const FRaceRacerInfo*> Eligible;
	for (const FRaceRacerInfo& R : All)
	{
		if (R.bReady && R.Role == ERacePackageRole::Racer) Eligible.Add(&R);
	}
	if (Eligible.Num() == 0)
	{
		if (Why) *Why = TEXT("no eligible UNITE locomotion agents deployed");
		return false;
	}
	TMap<FString, const FRaceRacerInfo*> BestByCreature;
	for (const FRaceRacerInfo* R : Eligible)
	{
		const FRaceRacerInfo** Cur = BestByCreature.Find(R->Creature);
		if (!Cur)
		{
			BestByCreature.Add(R->Creature, R);
		}
		else
		{
			const int32 RankNew = RacerSkillRank(R->Skill);
			const int32 RankCur = RacerSkillRank((*Cur)->Skill);
			if (RankNew < RankCur
				|| (RankNew == RankCur && (R->BrainVersion > (*Cur)->BrainVersion
					|| (R->BrainVersion == (*Cur)->BrainVersion && R->Brain < (*Cur)->Brain))))
			{
				*Cur = R;
			}
		}
	}
	TArray<const FRaceRacerInfo*> Ordered;
	TSet<FString> ChosenBrains;
	TArray<FString> CreatureKeys;
	BestByCreature.GetKeys(CreatureKeys);
	CreatureKeys.Sort([](const FString& A, const FString& B)
	{
		const int32 RA = CreatureOrderRank(A), RB = CreatureOrderRank(B);
		return RA != RB ? RA < RB : A < B;
	});
	for (const FString& Cid : CreatureKeys)
	{
		const FRaceRacerInfo* Best = BestByCreature[Cid];
		Ordered.Add(Best);
		ChosenBrains.Add(Best->Brain);
	}
	for (const FRaceRacerInfo* R : Eligible)
	{
		if (!ChosenBrains.Contains(R->Brain)) Ordered.Add(R);
	}
	for (int32 i = 0; i < NumSlots; ++i)
	{
		const FRaceRacerInfo& R = *Ordered[i % Ordered.Num()];
		FRaceQuickStartSlot& S = OutSlots.AddDefaulted_GetRef();
		S.Slot = i;
		const FString Base = R.Name.IsEmpty() ? CreatureDisplayName(R.Creature) : R.Name;
		S.Label = FString::Printf(TEXT("%s #%d"), *Base, i + 1);
		S.Color = SlotColor(i);
		S.Brain = R.Brain;
		S.Creature = R.Creature;
		S.Skill = R.Skill;
		S.GetupBrain = R.GetupBrain;
		S.BrainVersion = R.BrainVersion;
		S.ModelVersion = R.ModelVersion;
	}
	if (Why) Why->Reset();
	return true;
}

FString RaceRegistry::LevelOf(const FString& TrackId)
{
	TArray<FString> Words;
	TrackId.ParseIntoArray(Words, TEXT("_"));
	FString Pascal;
	for (const FString& W : Words) Pascal += W.Left(1).ToUpper() + W.Mid(1);
	return TEXT("/Game/Project/Environments/Levels/L_") + Pascal;
}

TArray<FRaceTrackInfo> RaceRegistry::Tracks()
{
	TArray<FRaceTrackInfo> Out;
	for (const FString& File : JsonFiles(TEXT("data/tracks")))
	{
		const TSharedPtr<FJsonObject> J = Race::ReadJson(FPaths::Combine(FPaths::ProjectDir(), TEXT("data/tracks"), File));
		if (!J) continue;
		FRaceTrackInfo& T = Out.AddDefaulted_GetRef();
		T.Id = J->GetStringField(TEXT("id"));
		T.Name = J->GetStringField(TEXT("displayName"));
		T.Terrain = J->GetStringField(TEXT("terrain"));
		T.bClosed = J->GetNumberField(TEXT("closed")) != 0.0;
		T.DefaultLaps = (int32)J->GetNumberField(TEXT("defaultLaps"));
		const TArray<TSharedPtr<FJsonValue>>& P = J->GetArrayField(TEXT("centerline"));
		for (int32 i = 0; i + 1 < P.Num() + (T.bClosed ? 1 : 0); ++i)
		{
			const TSharedPtr<FJsonObject> A = P[i]->AsObject(), B = P[(i + 1) % P.Num()]->AsObject();
			const double Dx = B->GetNumberField(TEXT("x")) - A->GetNumberField(TEXT("x")), Dy = B->GetNumberField(TEXT("y")) - A->GetNumberField(TEXT("y"));
			T.Length += FMath::Sqrt(Dx * Dx + Dy * Dy);
		}
		T.Level = LevelOf(T.Id);
		T.bBuilt = FPackageName::DoesPackageExist(T.Level);
		if (const TSharedPtr<FJsonObject> Fp = Race::ReadJson(FPaths::Combine(FPaths::ProjectDir(), TEXT("data/models/tracks"), T.Id + TEXT("_fingerprint.json"))))
			for (const TSharedPtr<FJsonValue>& R : Fp->GetArrayField(TEXT("racers")))
			{
				const TSharedPtr<FJsonObject> RO = R->AsObject();
				if (!RO.IsValid()) continue;
				const FString RName = RegJsonStr(*RO, TEXT("name")).ToLower();
				const FString RCreature = RegJsonStr(*RO, TEXT("creature")).ToLower();
				if (!RName.IsEmpty()) T.Racers.AddUnique(RName);
				if (!RCreature.IsEmpty()) T.Racers.AddUnique(RCreature);
			}
		T.bBuilt &= T.Racers.Num() > 0;
	}
	return Out;
}

TArray<FRaceRacerInfo> RaceRegistry::Racers()
{
	TArray<FRaceRacerInfo> Out;
	const FString ProjDir = FPaths::ProjectDir();
	TMap<FString, int32> ModelVersions;
	if (const TSharedPtr<FJsonObject> Dep = Race::ReadJson(FPaths::Combine(ProjDir, TEXT("unite/deployed.json"))))
	{
		const TSharedPtr<FJsonObject>* ModelsObj = nullptr;
		if (Dep->TryGetObjectField(TEXT("models"), ModelsObj) && ModelsObj && (*ModelsObj).IsValid())
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*ModelsObj)->Values)
			{
				const TSharedPtr<FJsonObject> MO = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
				if (!MO.IsValid()) continue;
				int32 MVer = 0, SkinLv = 0;
				MO->TryGetNumberField(TEXT("model_version"), MVer);
				MO->TryGetNumberField(TEXT("skin_detail_level"), SkinLv);
				ModelVersions.Add(Pair.Key, FMath::Max(1, FMath::Max(MVer, 1 + SkinLv)));
			}
		}
	}
	TMap<FString, int32> RegistryVersions;
	if (const TSharedPtr<FJsonObject> Reg = Race::ReadJson(FPaths::Combine(ProjDir, TEXT("agents/registry.json"))))
	{
		const TArray<TSharedPtr<FJsonValue>>* Pols = nullptr;
		if (Reg->TryGetArrayField(TEXT("policies"), Pols) && Pols)
		{
			for (const TSharedPtr<FJsonValue>& V : *Pols)
			{
				const TSharedPtr<FJsonObject> PO = V.IsValid() ? V->AsObject() : nullptr;
				if (!PO.IsValid()) continue;
				const FString PName = RegJsonStr(*PO, TEXT("name"));
				int32 PVer = 0;
				if (!PName.IsEmpty() && PO->TryGetNumberField(TEXT("version"), PVer) && PVer > 0)
					RegistryVersions.Add(PName, PVer);
			}
		}
	}
	TMap<FString, TSharedPtr<FJsonObject>> LockedHashes;
	if (const TSharedPtr<FJsonObject> Lock = Race::ReadJson(FPaths::Combine(ProjDir, TEXT("contracts.lock.json"))))
	{
		const TArray<TSharedPtr<FJsonValue>>* Creatures = nullptr;
		if (Lock->TryGetArrayField(TEXT("creatures"), Creatures))
		{
			for (const TSharedPtr<FJsonValue>& V : *Creatures)
			{
				const TSharedPtr<FJsonObject> E = V->AsObject();
				const TSharedPtr<FJsonObject>* H = nullptr;
				if (E.IsValid() && E->TryGetObjectField(TEXT("hashes"), H) && H && (*H).IsValid())
				{
					LockedHashes.Add(RegJsonStr(*E, TEXT("id")), *H);
				}
			}
		}
	}

	const FString BrainsDir = FPaths::Combine(ProjDir, TEXT("unite/brains"));
	TArray<FString> PkgDirs;
	IFileManager::Get().FindFiles(PkgDirs, *FPaths::Combine(BrainsDir, TEXT("*")), false, true);
	PkgDirs.Sort();

	TMap<FString, TPair<FString, FString>> GetupByCreature;
	for (const FString& BrainName : PkgDirs)
	{
		const FString PkgDir = FPaths::Combine(BrainsDir, BrainName);
		const FString OnnxPath = FPaths::Combine(PkgDir, TEXT("policy.onnx"));
		const FString SidecarPath = FPaths::Combine(PkgDir, TEXT("policy.json"));
		if (!FPaths::FileExists(OnnxPath) && !FPaths::FileExists(SidecarPath)) continue;

		FRaceRacerInfo& R = Out.AddDefaulted_GetRef();
		R.Brain = BrainName;
		const int32* RegV = RegistryVersions.Find(BrainName);
		const int32 ParsedV = TrailingVersionNumber(BrainName);
		R.BrainVersion = (RegV && *RegV > 0) ? *RegV : (ParsedV > 0 ? ParsedV : 1);

		TArray<FString> Problems;
		for (const TCHAR* Req : { TEXT("policy.onnx"), TEXT("policy.json"), TEXT("policy.training.json") })
		{
			if (!FPaths::FileExists(FPaths::Combine(PkgDir, Req))) Problems.Add(FString::Printf(TEXT("missing %s"), Req));
		}

		const TSharedPtr<FJsonObject> Sc = Race::ReadJson(SidecarPath);
		if (!Sc) Problems.Add(TEXT("invalid policy.json"));
		if (Sc)
		{
			R.Creature = RegJsonStr(*Sc, TEXT("creature")).TrimStartAndEnd();
			if (const int32* MV = ModelVersions.Find(R.Creature)) R.ModelVersion = *MV;
			R.Skill = RegJsonStr(*Sc, TEXT("skill")).TrimStartAndEnd();
			R.Role = ClassifySkill(R.Skill, R.Creature);
			R.Card = R.Creature;
			R.Name = CreatureDisplayName(R.Creature);
			R.Kind = R.Creature;

			if (Problems.Num() == 0)
			{
				int32 Version = -1;
				Sc->TryGetNumberField(TEXT("contract_version"), Version);
				if (Version != kContractMajor) Problems.Add(FString::Printf(TEXT("contract_version %d != %d"), Version, kContractMajor));
				if (RegJsonStr(*Sc, TEXT("scope")) != TEXT("portable")) Problems.Add(TEXT("scope is not portable"));
				bool bReady = false, bPortable = false;
				Sc->TryGetBoolField(TEXT("ready"), bReady);
				Sc->TryGetBoolField(TEXT("portable"), bPortable);
				if (!bReady || !bPortable) Problems.Add(TEXT("brain is not ready/portable"));
				const FString DeclaredSha = RegJsonStr(*Sc, TEXT("policy_sha256"));
				if (DeclaredSha.IsEmpty() || DeclaredSha != RaceSha256::HexFile(OnnxPath)) Problems.Add(TEXT("policy_sha256 mismatch"));
				const TSharedPtr<FJsonObject>* LockH = LockedHashes.Find(R.Creature);
				if (!LockH || !(*LockH).IsValid())
				{
					Problems.Add(FString::Printf(TEXT("creature %s not in contracts.lock.json"), *R.Creature));
				}
				else
				{
					for (const TCHAR* Key : { TEXT("interface_sha256"), TEXT("morphology_sha256"), TEXT("physics_sha256") })
					{
						if (RegJsonStr(*Sc, Key) != RegJsonStr(**LockH, Key)) Problems.Add(FString::Printf(TEXT("%s mismatch"), Key));
					}
				}
			}

			// Optional presentation overrides from data/characters/<creature>.json (fallback to contract defaults).
			const FString ModelXml = FPaths::Combine(ProjDir, TEXT("unite/models"), R.Creature, TEXT("creature.xml"));
			const FString ModelContract = FPaths::Combine(ProjDir, TEXT("unite/models"), R.Creature, TEXT("contract.json"));
			const bool bHasModel = FPaths::FileExists(ModelXml) && FPaths::FileExists(ModelContract);
			if (bHasModel) R.ModelPath = FString::Printf(TEXT("unite/models/%s/creature.xml"), *R.Creature);
			else if (Problems.Num() == 0) Problems.Add(FString::Printf(TEXT("missing deployed model unite/models/%s/"), *R.Creature));

			R.Terrains.Add(TEXT("flat"));
			R.Color = SlotColor(Out.Num() - 1);
			if (const TSharedPtr<FJsonObject> Card = Race::ReadJson(FPaths::Combine(ProjDir, TEXT("data/characters"), R.Creature + TEXT(".json"))))
			{
				FString OverrideName;
				if (Card->TryGetStringField(TEXT("racerName"), OverrideName) && !OverrideName.IsEmpty()) R.Name = OverrideName;
				Card->TryGetStringField(TEXT("kind"), R.Kind);
				Card->TryGetNumberField(TEXT("height"), R.Height);
				const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
				if (Card->TryGetArrayField(TEXT("racerColor"), Arr) && Arr->Num() >= 3)
					R.Color = FLinearColor((float)(*Arr)[0]->AsNumber(), (float)(*Arr)[1]->AsNumber(), (float)(*Arr)[2]->AsNumber());
				if (Card->TryGetArrayField(TEXT("terrains"), Arr))
				{
					R.Terrains.Reset();
					for (const TSharedPtr<FJsonValue>& V : *Arr) R.Terrains.Add(V->AsString());
				}
				FString Fp;
				Card->TryGetStringField(TEXT("fingerprint"), Fp);
				R.Mass = FingerprintMass(Fp);
			}
		}

		if (Problems.Num() > 0)
		{
			R.bReady = false;
			R.Blocked = FString::Join(Problems, TEXT("; "));
		}
		else if (R.Role == ERacePackageRole::Racer)
		{
			R.bReady = true;
			R.Blocked.Reset();
		}
		else if (R.Role == ERacePackageRole::Getup)
		{
			R.bReady = false;
			R.Blocked = TEXT("fall-recovery brain (paired automatically)");
			const FString SkLow = R.Skill.TrimStartAndEnd().ToLower();
			const int32 NewPrio = (SkLow == TEXT("getup") || SkLow.StartsWith(TEXT("self_right"))) ? 0 : 1;
			const int32 NewVer = TrailingVersionNumber(R.Brain);
			if (TPair<FString, FString>* Cur = GetupByCreature.Find(R.Creature))
			{
				const FString CurSk = Cur->Key.TrimStartAndEnd().ToLower();
				const int32 CurPrio = (CurSk == TEXT("getup") || CurSk.StartsWith(TEXT("self_right"))) ? 0 : 1;
				const int32 CurVer = TrailingVersionNumber(Cur->Value);
				if (NewPrio < CurPrio || (NewPrio == CurPrio && (NewVer > CurVer || (NewVer == CurVer && R.Brain < Cur->Value))))
				{
					*Cur = TPair<FString, FString>(R.Skill, R.Brain);
				}
			}
			else
			{
				GetupByCreature.Add(R.Creature, TPair<FString, FString>(R.Skill, R.Brain));
			}
		}
		else if (R.Role == ERacePackageRole::Spectator)
		{
			R.bReady = false;
			R.Blocked = TEXT("sideline spectator only");
		}
		else
		{
			R.bReady = false;
			R.Blocked = FString::Printf(TEXT("non-racing skill '%s'"), *R.Skill);
		}
	}

	for (FRaceRacerInfo& R : Out)
	{
		if (R.Role == ERacePackageRole::Racer)
		{
			if (const TPair<FString, FString>* G = GetupByCreature.Find(R.Creature)) R.GetupBrain = G->Value;
		}
	}

	Out.StableSort([](const FRaceRacerInfo& A, const FRaceRacerInfo& B)
	{
		if (A.bReady != B.bReady) return A.bReady;
		if (A.Role != B.Role) return (int32)A.Role < (int32)B.Role;
		if (A.Creature != B.Creature) return A.Creature < B.Creature;
		return A.Brain < B.Brain;
	});
	return Out;
}

bool RaceRegistry::CanRace(const FRaceRacerInfo& R, const FRaceTrackInfo& T, FString* Why)
{
	auto No = [Why](const FString& S) { if (Why) *Why = S; return false; };
	if (!R.bReady || R.Role != ERacePackageRole::Racer) return No(R.Blocked.IsEmpty() ? TEXT("not ready yet") : R.Blocked);
	if (!R.Terrains.Contains(T.Terrain)) return No(R.Terrains.Num() == 1 ? R.Terrains[0] + TEXT(" tracks only") : TEXT("not trained for ") + T.Terrain);
	if (T.Racers.Num() > 0 && !T.Racers.Contains(R.Name.ToLower()) && !T.Racers.Contains(R.Creature.ToLower()))
		return No(TEXT("not in this track's build"));
	if (Why) Why->Reset();
	return true;
}

const FRaceRacerInfo* RaceRegistry::FindRacer(const TArray<FRaceRacerInfo>& All, const FString& Name)
{
	return All.FindByPredicate([&](const FRaceRacerInfo& R)
	{
		return R.Name.Equals(Name, ESearchCase::IgnoreCase)
			|| R.Creature.Equals(Name, ESearchCase::IgnoreCase)
			|| R.Brain.Equals(Name, ESearchCase::IgnoreCase);
	});
}

int32 RaceRegistry::DeployedModelVersion(const FString& Creature)
{
	const TSharedPtr<FJsonObject> Dep = Race::ReadJson(FPaths::Combine(FPaths::ProjectDir(), TEXT("unite/deployed.json")));
	const TSharedPtr<FJsonObject>* ModelsObj = nullptr;
	const TSharedPtr<FJsonObject>* EntryObj = nullptr;
	if (Dep && Dep->TryGetObjectField(TEXT("models"), ModelsObj) && ModelsObj && (*ModelsObj).IsValid()
		&& (*ModelsObj)->TryGetObjectField(Creature, EntryObj) && EntryObj && (*EntryObj).IsValid())
	{
		int32 MVer = 0, SkinLv = 0;
		(*EntryObj)->TryGetNumberField(TEXT("model_version"), MVer);
		(*EntryObj)->TryGetNumberField(TEXT("skin_detail_level"), SkinLv);
		return FMath::Max(1, FMath::Max(MVer, 1 + SkinLv));
	}
	return 1;
}

FString RaceRegistry::LatestBrainForSkills(const FString& Creature, const TArray<FString>& Skills)
{
	if (Creature.IsEmpty() || Skills.Num() == 0) return FString();
	const TArray<FRaceRacerInfo> All = Racers();
	FString BestBrain;
	int32 BestSkillIdx = MAX_int32;
	int32 BestVer = -1;
	for (const FRaceRacerInfo& R : All)
	{
		if (!R.Creature.Equals(Creature, ESearchCase::IgnoreCase)) continue;
		// Accept any verified brain (including Stand / Victory / Spectator / Getup roles).
		if (!R.Blocked.IsEmpty() && R.Blocked.Contains(TEXT("mismatch"))) continue;
		if (!R.Blocked.IsEmpty() && R.Blocked.Contains(TEXT("missing"))) continue;
		int32 MatchIdx = INDEX_NONE;
		for (int32 s = 0; s < Skills.Num(); ++s)
		{
			if (R.Skill.Equals(Skills[s], ESearchCase::IgnoreCase)) { MatchIdx = s; break; }
		}
		if (MatchIdx == INDEX_NONE) continue;
		if (MatchIdx < BestSkillIdx
			|| (MatchIdx == BestSkillIdx && (R.BrainVersion > BestVer || (R.BrainVersion == BestVer && R.Brain > BestBrain))))
		{
			BestSkillIdx = MatchIdx;
			BestVer = R.BrainVersion;
			BestBrain = R.Brain;
		}
	}
	return BestBrain;
}
