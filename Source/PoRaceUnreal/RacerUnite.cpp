#include "RacerUnite.h"

#include "Dom/JsonObject.h"
#include "Misc/Paths.h"
#include "RaceNames.h"
#include <cmath>

bool FUniteRacer::Bind(const mjModel* m, const FString& InPrefix, const FUniteContractDesc& InContract, double InHomeHeight)
{
	Prefix = InPrefix;
	Contract = InContract;
	HomeHeight = InHomeHeight;
	JointDofs.Reset();
	NumExtra = 0;
	for (int32 i = 0; i < MaxRoles; ++i) RoleAct[i] = RoleQadr[i] = RoleVadr[i] = -1;
	for (int32 i = 0; i < MaxExtraJoints; ++i) { ExtraAct[i] = ExtraQadr[i] = ExtraVadr[i] = -1; ExtraDefault[i] = 0.0; }

	if (!Contract.Creature || Contract.NRoles <= 0 || Contract.NRoles > MaxRoles || Contract.NObs <= 0 || Contract.NObs > MaxObs)
	{
		UE_LOG(LogRace, Error, TEXT("UNITE racer \"%s\": invalid contract dimensions (%d roles, %d obs)"),
			*Prefix, Contract.NRoles, Contract.NObs);
		return false;
	}

	const FString CreatureStr = UTF8_TO_TCHAR(Contract.Creature);
	const TSharedPtr<FJsonObject> CJson = Race::ReadJson(
		FPaths::Combine(FPaths::ProjectDir(), TEXT("unite/models"), CreatureStr, TEXT("contract.json")));
	if (!CJson)
	{
		UE_LOG(LogRace, Error, TEXT("UNITE %s \"%s\": cannot read unite/models/%s/contract.json"), *CreatureStr, *Prefix, *CreatureStr);
		return false;
	}

	const TSharedPtr<FJsonObject>* RolesObj = nullptr;
	const TSharedPtr<FJsonObject>* MorphObj = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* RoleNames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Joints = nullptr;
	if (!CJson->TryGetObjectField(TEXT("roles"), RolesObj)
		|| (!(*RolesObj)->TryGetArrayField(TEXT("canonical_order"), RoleNames) && !(*RolesObj)->TryGetArrayField(TEXT("names"), RoleNames))
		|| !CJson->TryGetObjectField(TEXT("morphology"), MorphObj) || !(*MorphObj)->TryGetArrayField(TEXT("joints"), Joints))
	{
		UE_LOG(LogRace, Error, TEXT("UNITE %s \"%s\": malformed contract.json"), *CreatureStr, *Prefix);
		return false;
	}

	TMap<FString, int32> RoleIndexByName;
	for (int32 i = 0; i < RoleNames->Num() && i < Contract.NRoles; ++i)
	{
		RoleIndexByName.Add((*RoleNames)[i]->AsString(), i);
	}

	bool bOk = true;
	for (const TSharedPtr<FJsonValue>& JV : *Joints)
	{
		const TSharedPtr<FJsonObject> JO = JV->AsObject();
		if (!JO.IsValid()) continue;
		FString JName, AName, RoleName;
		JO->TryGetStringField(TEXT("name"), JName);
		JO->TryGetStringField(TEXT("actuator"), AName);
		JO->TryGetStringField(TEXT("role"), RoleName);
		double Def = 0.0;
		JO->TryGetNumberField(TEXT("default"), Def);

		const int32 J = Race::Find(m, mjOBJ_JOINT, m->njnt, Prefix + JName);
		const int32 A = Race::Find(m, mjOBJ_ACTUATOR, m->nu, Prefix + AName);
		const int32 Q = J >= 0 ? m->jnt_qposadr[J] : -1;
		const int32 V = J >= 0 ? m->jnt_dofadr[J] : -1;
		if (V >= 0) JointDofs.Add(V);

		if (const int32* RIdx = !RoleName.IsEmpty() ? RoleIndexByName.Find(RoleName) : nullptr)
		{
			if (*RIdx >= 0 && *RIdx < Contract.NRoles && Contract.RoleMask[*RIdx])
			{
				bOk &= (A >= 0 && J >= 0);
				RoleAct[*RIdx] = A;
				RoleQadr[*RIdx] = Q;
				RoleVadr[*RIdx] = V;
			}
		}
		else if (NumExtra < MaxExtraJoints)
		{
			bOk &= (A >= 0 && J >= 0);
			ExtraAct[NumExtra] = A;
			ExtraQadr[NumExtra] = Q;
			ExtraVadr[NumExtra] = V;
			ExtraDefault[NumExtra] = Def;
			++NumExtra;
		}
	}

	for (int32 i = 0; i < Contract.NRoles; ++i)
	{
		if (Contract.RoleMask[i] && (RoleAct[i] < 0 || RoleQadr[i] < 0 || RoleVadr[i] < 0))
		{
			bOk = false;
		}
	}

	FString RootBody;
	(*MorphObj)->TryGetStringField(TEXT("root_body"), RootBody);
	bOk &= ResolveRoot(m, RootBody);
	UE_CLOG(!bOk, LogRace, Error, TEXT("UNITE %s \"%s\": model is missing contract names (root %s -> base %d)"),
		*CreatureStr, *Prefix, *RootBody, Base);
	Spawn[2] = HomeHeight;
	Resets = 0;
	Clear();
	return bOk;
}

void FUniteRacer::Clear()
{
	State = ERacerState::Racing;
	PostFinishMode = ERacePostFinishMode::None;
	bPreferWalkGait = false;
	Cmd[0] = Cmd[1] = Cmd[2] = 0.f;
	for (float& A : LastAction) A = 0.f;
	for (float& O : Obs) O = 0.f;
	Phase = 0;
	GaitPhase = 0.0;
	bRecoveringMode = false;
	UprightDecisions = 0;
	FallenFor = StalledFor = 0;
	bDecided = false;
}

bool FUniteRacer::UpdateState(const mjModel* m, mjData* d)
{
	const double Up = UpZ(d);
	const double Z = d->qpos[RootQ + 2];
	const bool bIsFallen = Up <= 0.0 || Z < FallenHeightFrac * HomeHeight;
	if (bIsFallen)
	{
		State = ERacerState::Fallen;
		if (Getup.IsValid() && !bRecoveringMode)
		{
			bRecoveringMode = true;
			UprightDecisions = 0;
			Cmd[0] = Cmd[1] = Cmd[2] = 0.f;
		}
	}
	else if (Up < StumbleZ)
	{
		State = ERacerState::Stumble;
	}
	else
	{
		State = ERacerState::Racing;
	}
	if (bRecoveringMode)
	{
		++FallenFor;
		StalledFor = 0;
		const bool bNaN = std::isnan(Z) || std::isnan(d->qvel[RootV]);
		if (bNaN || FallenFor > FallenSteps)
		{
			ResetToSpawn(m, d);
			++Resets;
			return true;
		}
		return false;
	}
	return AutoReset(m, d, bIsFallen);
}

void FUniteRacer::Control(const mjModel* m, mjData* d)
{
	bDecided = Phase % RaceDecimation == 0;
	if (bDecided) Decide(m, d);
	++Phase;
}

const FRaceBrain& FUniteRacer::SelectActiveBrain() const
{
	if (bRecoveringMode && Getup.IsValid()) return Getup;
	if (PostFinishMode == ERacePostFinishMode::Celebrate && VictoryPose.IsValid()) return VictoryPose;
	if (PostFinishMode != ERacePostFinishMode::None && HoldPose.IsValid()) return HoldPose;
	if (bPreferWalkGait && WalkBrain.IsValid()) return WalkBrain;
	return Loco;
}

void FUniteRacer::Decide(const mjModel* m, mjData* d)
{
	if ((bRecoveringMode && Getup.IsValid()) || PostFinishMode != ERacePostFinishMode::None)
	{
		Cmd[0] = Cmd[1] = Cmd[2] = 0.f;
	}
	else
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const float Tgt = (float)Target[k];
			Cmd[k] = Cmd[k] + FMath::Clamp(Tgt - Cmd[k], -CmdSlewStep, CmdSlewStep);
		}
	}

	const int32 NR = Contract.NRoles;
	float RolePos[MaxRoles] = {};
	float RoleVel[MaxRoles] = {};
	for (int32 i = 0; i < NR; ++i)
	{
		if (RoleQadr[i] >= 0 && RoleVadr[i] >= 0)
		{
			RolePos[i] = (float)d->qpos[RoleQadr[i]];
			RoleVel[i] = (float)d->qvel[RoleVadr[i]];
		}
	}
	const float Quat[4] = {
		(float)d->qpos[RootQ + 3],
		(float)d->qpos[RootQ + 4],
		(float)d->qpos[RootQ + 5],
		(float)d->qpos[RootQ + 6]
	};
	const float AngVel[3] = {
		(float)d->qvel[RootV + 3],
		(float)d->qvel[RootV + 4],
		(float)d->qvel[RootV + 5]
	};
	Contract.BuildObs(RolePos, RoleVel, Quat, AngVel, LastAction, Cmd, (float)GaitPhase, Obs);

	const FRaceBrain& Active = SelectActiveBrain();
	float Action[MaxRoles] = {};
	if (Active.IsValid() && !Active.Run(Obs, Action, Contract.NAction))
	{
		UE_LOG(LogRace, Error, TEXT("%sbrain %s failed"), *Prefix, *Active.Label);
		for (int32 i = 0; i < NR; ++i) Action[i] = 0.f;
	}
	for (int32 i = 0; i < NR; ++i)
	{
		if (!std::isfinite(Action[i])) Action[i] = 0.f;
		LastAction[i] = Action[i];
	}
	float Targets[MaxRoles] = {};
	Contract.MapAction(Action, Targets);
	for (int32 i = 0; i < NR; ++i)
	{
		if (RoleAct[i] >= 0) d->ctrl[RoleAct[i]] = (double)Targets[i];
	}
	for (int32 e = 0; e < NumExtra; ++e)
	{
		if (ExtraAct[e] >= 0) d->ctrl[ExtraAct[e]] = ExtraDefault[e];
	}
	GaitPhase = std::fmod(GaitPhase + (double)Contract.ControlDt / GaitPeriodS, 1.0);

	if (bRecoveringMode && Getup.IsValid())
	{
		if (UpZ(d) > UprightRecoveryZ && d->qpos[RootQ + 2] >= UprightRecoveryHeightFrac * HomeHeight)
		{
			++UprightDecisions;
			if (UprightDecisions >= UprightRecoveryDecisions)
			{
				bRecoveringMode = false;
				UprightDecisions = 0;
				Cmd[0] = Cmd[1] = Cmd[2] = 0.f;
				FallenFor = 0;
			}
		}
		else
		{
			UprightDecisions = 0;
		}
	}
}

void FUniteRacer::ResetToSpawn(const mjModel* m, mjData* d)
{
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	for (int32 i = 0; i < Contract.NRoles; ++i)
	{
		if (RoleVadr[i] >= 0) d->qvel[RoleVadr[i]] = 0.0;
	}
	for (int32 e = 0; e < NumExtra; ++e)
	{
		if (ExtraVadr[e] >= 0) d->qvel[ExtraVadr[e]] = 0.0;
	}
	d->qpos[RootQ] = Spawn[0];
	d->qpos[RootQ + 1] = Spawn[1];
	d->qpos[RootQ + 2] = Spawn[2];
	d->qpos[RootQ + 3] = std::cos(SpawnYaw * 0.5);
	d->qpos[RootQ + 4] = 0.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = std::sin(SpawnYaw * 0.5);
	for (int32 i = 0; i < Contract.NRoles; ++i)
	{
		const double Def = (double)Contract.RoleDefaults[i];
		if (RoleQadr[i] >= 0) d->qpos[RoleQadr[i]] = Def;
		if (RoleAct[i] >= 0) d->ctrl[RoleAct[i]] = Def;
	}
	for (int32 e = 0; e < NumExtra; ++e)
	{
		if (ExtraQadr[e] >= 0) d->qpos[ExtraQadr[e]] = ExtraDefault[e];
		if (ExtraAct[e] >= 0) d->ctrl[ExtraAct[e]] = ExtraDefault[e];
	}
	Clear();
	mj_forward(m, d);
}

void FUniteRacer::KnockOver(const mjModel* m, mjData* d)
{
	d->qpos[RootQ + 2] = FMath::Min(HomeHeight, 0.45);
	d->qpos[RootQ + 3] = 0.0;
	d->qpos[RootQ + 4] = 1.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = 0.0;
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	mj_forward(m, d);
}

float FUniteRacer::MeanJointVelocity(const mjData* d) const
{
	double Sum = 0.0;
	int32 Count = 0;
	for (int32 i = 0; i < Contract.NRoles; ++i)
	{
		if (RoleVadr[i] >= 0) { Sum += std::abs(d->qvel[RoleVadr[i]]); ++Count; }
	}
	return Count > 0 ? static_cast<float>(Sum / Count) : 0.f;
}

float FUniteRacer::TorqueStress(const mjModel* m, const mjData* d) const
{
	double MaxRatio = 0.0;
	for (int32 i = 0; i < Contract.NRoles; ++i)
	{
		const int32 V = RoleVadr[i];
		const int32 A = RoleAct[i];
		if (V < 0 || A < 0) continue;
		const double Tau = std::abs(d->qfrc_actuator[V]);
		const double Limit = (m->actuator_forcelimited[A] && m->actuator_forcerange[2 * A + 1] > 1e-3)
			? std::max(std::abs(m->actuator_forcerange[2 * A]), std::abs(m->actuator_forcerange[2 * A + 1]))
			: 45.0;
		MaxRatio = std::max(MaxRatio, Tau / Limit);
	}
	return FMath::Clamp(static_cast<float>(MaxRatio), 0.f, 1.f);
}
