#include "RacerHumanoid.h"

#include "RaceNames.h"
#include <cmath>

namespace
{
	// Canonical 28-role mapping from unite/models/unitree_r1_a5/contract.json (toe slots 6 and 13 are unmasked/absent).
	const TCHAR* kR1RoleJoints[FHumanoidRacer::NRoles] = {
		TEXT("left_hip_pitch_joint"),      // 0: hip_pitch_l
		TEXT("left_hip_roll_joint"),       // 1: hip_roll_l
		TEXT("left_hip_yaw_joint"),        // 2: hip_yaw_l
		TEXT("left_knee_joint"),           // 3: knee_l
		TEXT("left_ankle_pitch_joint"),    // 4: ankle_pitch_l
		TEXT("left_ankle_roll_joint"),     // 5: ankle_roll_l
		nullptr,                           // 6: toe_l (masked 0)
		TEXT("right_hip_pitch_joint"),     // 7: hip_pitch_r
		TEXT("right_hip_roll_joint"),      // 8: hip_roll_r
		TEXT("right_hip_yaw_joint"),       // 9: hip_yaw_r
		TEXT("right_knee_joint"),          // 10: knee_r
		TEXT("right_ankle_pitch_joint"),   // 11: ankle_pitch_r
		TEXT("right_ankle_roll_joint"),    // 12: ankle_roll_r
		nullptr,                           // 13: toe_r (masked 0)
		TEXT("waist_roll_joint"),          // 14: waist_roll
		TEXT("waist_yaw_joint"),           // 15: waist_yaw
		TEXT("left_shoulder_pitch_joint"), // 16: shoulder_pitch_l
		TEXT("left_shoulder_roll_joint"),  // 17: shoulder_roll_l
		TEXT("left_shoulder_yaw_joint"),   // 18: shoulder_yaw_l
		TEXT("left_elbow_joint"),          // 19: elbow_l
		TEXT("left_wrist_roll_joint"),     // 20: wrist_l
		TEXT("right_shoulder_pitch_joint"),// 21: shoulder_pitch_r
		TEXT("right_shoulder_roll_joint"), // 22: shoulder_roll_r
		TEXT("right_shoulder_yaw_joint"),  // 23: shoulder_yaw_r
		TEXT("right_elbow_joint"),         // 24: elbow_r
		TEXT("right_wrist_roll_joint"),    // 25: wrist_r
		TEXT("head_pitch_joint"),          // 26: head_pitch
		TEXT("head_yaw_joint")             // 27: head_yaw
	};

	const TCHAR* kR1RoleActuators[FHumanoidRacer::NRoles] = {
		TEXT("left_hip_pitch"),
		TEXT("left_hip_roll"),
		TEXT("left_hip_yaw"),
		TEXT("left_knee"),
		TEXT("left_ankle_pitch"),
		TEXT("left_ankle_roll"),
		nullptr,
		TEXT("right_hip_pitch"),
		TEXT("right_hip_roll"),
		TEXT("right_hip_yaw"),
		TEXT("right_knee"),
		TEXT("right_ankle_pitch"),
		TEXT("right_ankle_roll"),
		nullptr,
		TEXT("waist_roll"),
		TEXT("waist_yaw"),
		TEXT("left_shoulder_pitch"),
		TEXT("left_shoulder_roll"),
		TEXT("left_shoulder_yaw"),
		TEXT("left_elbow"),
		TEXT("left_wrist_roll"),
		TEXT("right_shoulder_pitch"),
		TEXT("right_shoulder_roll"),
		TEXT("right_shoulder_yaw"),
		TEXT("right_elbow"),
		TEXT("right_wrist_roll"),
		TEXT("head_pitch"),
		TEXT("head_yaw")
	};
}

bool FHumanoidRacer::Bind(const mjModel* m, const FString& InPrefix, double InHomeHeight)
{
	Prefix = InPrefix;
	HomeHeight = InHomeHeight;
	JointDofs.Reset();
	bool bOk = true;
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (!UniteContract_unitree_r1_a5::kRoleMask[i] || !kR1RoleJoints[i] || !kR1RoleActuators[i])
		{
			RoleAct[i] = RoleQadr[i] = RoleVadr[i] = -1;
			continue;
		}
		const int32 A = Race::Find(m, mjOBJ_ACTUATOR, m->nu, Prefix + kR1RoleActuators[i]);
		const int32 J = Race::Find(m, mjOBJ_JOINT, m->njnt, Prefix + kR1RoleJoints[i]);
		bOk &= (A >= 0 && J >= 0);
		RoleAct[i] = A;
		RoleQadr[i] = J >= 0 ? m->jnt_qposadr[J] : -1;
		RoleVadr[i] = J >= 0 ? m->jnt_dofadr[J] : -1;
		if (RoleVadr[i] >= 0) JointDofs.Add(RoleVadr[i]);
	}
	bOk &= ResolveRoot(m, TEXT("pelvis"));
	UE_CLOG(!bOk, LogRace, Error, TEXT("Unitree R1 \"%s\": the model is missing contract names (base %d)"),
		*Prefix, Base);
	Spawn[2] = HomeHeight;
	Resets = 0;
	Clear();
	return bOk;
}

void FHumanoidRacer::Clear()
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

bool FHumanoidRacer::UpdateState(const mjModel* m, mjData* d)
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

void FHumanoidRacer::Control(const mjModel* m, mjData* d)
{
	bDecided = Phase % RaceDecimation == 0;
	if (bDecided) Decide(m, d);
	++Phase;
}

const FRaceBrain& FHumanoidRacer::SelectActiveBrain() const
{
	if (bRecoveringMode && Getup.IsValid()) return Getup;
	if (PostFinishMode != ERacePostFinishMode::None && HoldPose.IsValid()) return HoldPose;
	if (bPreferWalkGait && WalkBrain.IsValid()) return WalkBrain;
	return Loco;
}

void FHumanoidRacer::Decide(const mjModel* m, mjData* d)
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

	float RolePos[NRoles] = {};
	float RoleVel[NRoles] = {};
	for (int32 i = 0; i < NRoles; ++i)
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
	UniteContract_unitree_r1_a5::BuildObs(RolePos, RoleVel, Quat, AngVel, LastAction, Cmd, (float)GaitPhase, Obs);

	const FRaceBrain& Active = SelectActiveBrain();
	float Action[NRoles] = {};
	if (Active.IsValid() && !Active.Run(Obs, Action, NRoles))
	{
		UE_LOG(LogRace, Error, TEXT("%sbrain %s failed"), *Prefix, *Active.Label);
		for (float& A : Action) A = 0.f;
	}
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (!std::isfinite(Action[i])) Action[i] = 0.f;
		LastAction[i] = Action[i];
	}
	float Targets[NRoles] = {};
	UniteContract_unitree_r1_a5::MapAction(Action, Targets);
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (RoleAct[i] >= 0) d->ctrl[RoleAct[i]] = (double)Targets[i];
	}
	GaitPhase = std::fmod(GaitPhase + (double)UniteContract_unitree_r1_a5::kControlDt / GaitPeriodS, 1.0);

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

void FHumanoidRacer::ResetToSpawn(const mjModel* m, mjData* d)
{
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (RoleVadr[i] >= 0) d->qvel[RoleVadr[i]] = 0.0;
	}
	d->qpos[RootQ] = Spawn[0];
	d->qpos[RootQ + 1] = Spawn[1];
	d->qpos[RootQ + 2] = Spawn[2];
	d->qpos[RootQ + 3] = std::cos(SpawnYaw * 0.5);
	d->qpos[RootQ + 4] = 0.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = std::sin(SpawnYaw * 0.5);
	for (int32 i = 0; i < NRoles; ++i)
	{
		const double Def = (double)UniteContract_unitree_r1_a5::kRoleDefaults[i];
		if (RoleQadr[i] >= 0) d->qpos[RoleQadr[i]] = Def;
		if (RoleAct[i] >= 0) d->ctrl[RoleAct[i]] = Def;
	}
	Clear();
	mj_forward(m, d);
}

void FHumanoidRacer::KnockOver(const mjModel* m, mjData* d)
{
	d->qpos[RootQ + 2] = FMath::Min(HomeHeight, 0.45);
	d->qpos[RootQ + 3] = 0.0;
	d->qpos[RootQ + 4] = 1.0;
	d->qpos[RootQ + 5] = 0.0;
	d->qpos[RootQ + 6] = 0.0;
	for (int32 k = 0; k < 6; ++k) d->qvel[RootV + k] = 0.0;
	mj_forward(m, d);
}

float FHumanoidRacer::MeanJointVelocity(const mjData* d) const
{
	double Sum = 0.0;
	int32 Count = 0;
	for (int32 i = 0; i < NRoles; ++i)
	{
		if (RoleVadr[i] >= 0) { Sum += std::abs(d->qvel[RoleVadr[i]]); ++Count; }
	}
	return Count > 0 ? static_cast<float>(Sum / Count) : 0.f;
}

float FHumanoidRacer::TorqueStress(const mjModel* m, const mjData* d) const
{
	double MaxRatio = 0.0;
	for (int32 i = 0; i < NRoles; ++i)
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
