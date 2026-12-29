#include "RacerGo2.h"

#include "RaceNames.h"
#include <cmath>

using namespace RaceContract;

bool FGo2Racer::Bind(const mjModel* m, const FString& InPrefix, double InHomeHeight)
{
	Prefix = InPrefix;
	HomeHeight = InHomeHeight;
	static const TCHAR* Legs[] = { TEXT("FL"), TEXT("FR"), TEXT("RL"), TEXT("RR") };
	static const TCHAR* Parts[] = { TEXT("hip"), TEXT("thigh"), TEXT("calf") };
	bool bOk = true;
	for (int32 i = 0; i < Nu; ++i)
	{
		const FString Leg = Legs[i / 3], Part = Parts[i % 3];
		Act[i] = Race::Find(m, mjOBJ_ACTUATOR, m->nu, Prefix + Leg + TEXT("_") + Part);
		const int32 J = Race::Find(m, mjOBJ_JOINT, m->njnt, Prefix + Leg + TEXT("_") + Part + TEXT("_joint"));
		bOk &= Act[i] >= 0 && J >= 0;
		Qadr[i] = J >= 0 ? m->jnt_qposadr[J] : -1;
		Vadr[i] = J >= 0 ? m->jnt_dofadr[J] : -1;
	}
	bOk &= ResolveRoot(m, TEXT("base"));
	JointDofs.Reset();
	for (int32 i = 0; i < Nu; ++i) JointDofs.Add(Vadr[i]);
	UE_CLOG(!bOk, LogRace, Error, TEXT("Go2 \"%s\": the model is missing some of its contract names (base %d)"),
		*Prefix, Base);
	Spawn[2] = HomeHeight;
	Resets = 0;
	Clear();
	return bOk;
}

void FGo2Racer::Clear()
{
	State = ERacerState::Racing;
	PostFinishMode = ERacePostFinishMode::None;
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

bool FGo2Racer::UpdateState(const mjModel* m, mjData* d)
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
		const bool bWants = Target[0] * Target[0] + Target[1] * Target[1] + Target[2] * Target[2] > 0.01;
		StalledFor = 0;
		(void)bWants;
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

void FGo2Racer::Control(const mjModel* m, mjData* d)
{
	bDecided = Phase % UniteContract_go2::kDecimation == 0;
	if (bDecided) Decide(m, d);
	++Phase;
}

const FRaceBrain& FGo2Racer::SelectActiveBrain() const
{
	if (bRecoveringMode && Getup.IsValid()) return Getup;
	if (PostFinishMode == ERacePostFinishMode::Celebrate && VictoryHop.IsValid()) return VictoryHop;
	if (PostFinishMode == ERacePostFinishMode::Hold && HoldPose.IsValid()) return HoldPose;
	if (bPreferWalkGait && WalkBrain.IsValid()) return WalkBrain;
	return Loco;
}

void FGo2Racer::Decide(const mjModel* m, mjData* d)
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
			Cmd[k] = Cmd[k] + FMath::Clamp(Tgt - Cmd[k], -Go2::CmdSlewStep, Go2::CmdSlewStep);
		}
	}

	float RolePos[UniteContract_go2::kNRoles] = {};
	float RoleVel[UniteContract_go2::kNRoles] = {};
	for (int32 j = 0; j < Nu; ++j)
	{
		RolePos[j] = (float)d->qpos[Qadr[j]];
		RoleVel[j] = (float)d->qvel[Vadr[j]];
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
	UniteContract_go2::BuildObs(RolePos, RoleVel, Quat, AngVel, LastAction, Cmd, (float)GaitPhase, Obs);

	const FRaceBrain& Active = SelectActiveBrain();
	float Action[Nu] = {};
	if (Active.IsValid() && !Active.Run(Obs, Action, Nu))
	{
		UE_LOG(LogRace, Error, TEXT("%sbrain %s failed"), *Prefix, *Active.Label);
		for (float& A : Action) A = 0.f;
	}
	for (int32 j = 0; j < Nu; ++j)
	{
		if (!std::isfinite(Action[j])) Action[j] = 0.f;
		LastAction[j] = Action[j];
	}
	float Targets[UniteContract_go2::kNRoles] = {};
	UniteContract_go2::MapAction(Action, Targets);
	for (int32 j = 0; j < Nu; ++j)
	{
		d->ctrl[Act[j]] = (double)Targets[j];
	}
	GaitPhase = std::fmod(GaitPhase + (double)UniteContract_go2::kControlDt / GaitPeriodS, 1.0);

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

void FGo2Racer::ResetToSpawn(const mjModel* m, mjData* d)
{
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	for (int32 j = 0; j < Nu; ++j) d->qvel[Vadr[j]] = 0.0;
	d->qpos[RootQ] = Spawn[0];
	d->qpos[RootQ + 1] = Spawn[1];
	d->qpos[RootQ + 2] = Spawn[2];
	d->qpos[RootQ + 3] = std::cos(SpawnYaw * 0.5);
	d->qpos[RootQ + 4] = 0.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = std::sin(SpawnYaw * 0.5);
	for (int32 j = 0; j < Nu; ++j)
	{
		d->qpos[Qadr[j]] = (double)UniteContract_go2::kRoleDefaults[j];
		d->ctrl[Act[j]] = (double)UniteContract_go2::kRoleDefaults[j];
	}
	Clear();
	mj_forward(m, d);
}

void FGo2Racer::KnockOver(const mjModel* m, mjData* d)
{
	d->qpos[RootQ + 2] = 0.45;
	d->qpos[RootQ + 3] = 0.0;
	d->qpos[RootQ + 4] = 1.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = 0.0;
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	mj_forward(m, d);
}

float FGo2Racer::MeanJointVelocity(const mjData* d) const
{
	double Sum = 0.0;
	for (int32 j = 0; j < Nu; ++j) if (Vadr[j] >= 0) Sum += std::abs(d->qvel[Vadr[j]]);
	return static_cast<float>(Sum / Nu);
}

float FGo2Racer::TorqueStress(const mjModel* m, const mjData* d) const
{
	double MaxRatio = 0.0;
	for (int32 j = 0; j < Nu; ++j)
	{
		const int32 V = Vadr[j];
		const int32 A = Act[j];
		if (V < 0 || A < 0) continue;
		const double Tau = std::abs(d->qfrc_actuator[V]);
		const double Limit = (m->actuator_forcelimited[A] && m->actuator_forcerange[2 * A + 1] > 1e-3)
			? std::max(std::abs(m->actuator_forcerange[2 * A]), std::abs(m->actuator_forcerange[2 * A + 1]))
			: 24.0;
		MaxRatio = std::max(MaxRatio, Tau / Limit);
	}
	return FMath::Clamp(static_cast<float>(MaxRatio), 0.f, 1.f);
}
