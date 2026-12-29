#pragma once

// Generic UNITE v4 racer in a shared race model: drives any locked UNITE v4 creature
// (racing_cheetah, racing_greyhound, robot_ostrich_racer, armored_racing_crab, racing_beetle_bot, ...).
// Zero per-tick heap allocations (UNITE R34). Mirrors tools/racesim/racelib/unite_racer.py.

#include "CoreMinimal.h"
#include "Racer.h"

struct FUniteContractDesc
{
	const char* Creature = nullptr;
	int32 ContractVersion = 0;
	const char* MujocoVersion = nullptr;
	int32 NObs = 0;
	int32 NAction = 0;
	int32 NRoles = 0;
	float ControlDt = 0.02f;
	const uint8* RoleMask = nullptr;
	const float* RoleDefaults = nullptr;
	void (*BuildObs)(const float*, const float*, const float*, const float*, const float*, const float*, float, float*) = nullptr;
	void (*MapAction)(const float*, float*) = nullptr;
	bool (*VerifySidecarHashes)(const char*, const char*, const char*) = nullptr;
};

class FUniteRacer : public FRacer
{
public:
	static constexpr int32 MaxRoles = 32;
	static constexpr int32 MaxObs = 160;
	static constexpr int32 MaxExtraJoints = 8;
	static constexpr int32 RaceDecimation = 5;	// 5 * 0.004 s = 0.02 s (50 Hz)
	static constexpr float CmdSlewStep = 0.04f;	// 2.0/s * 0.02 s
	static constexpr double GaitPeriodS = 0.8;
	static constexpr double FallenHeightFrac = 0.55;
	static constexpr double UprightRecoveryZ = 0.9;
	static constexpr double UprightRecoveryHeightFrac = 0.75;
	static constexpr int32 UprightRecoveryDecisions = 25;

	FRaceBrain Loco;
	FRaceBrain WalkBrain;	// optional adaptive downshift gait (yellow flag / sharp corners)
	FRaceBrain Getup;		// optional verified UNITE v4 fall-recovery brain
	FRaceBrain VictoryPose;	// optional verified UNITE v4 post-finish celebration brain (1st place)
	FRaceBrain HoldPose;	// optional verified UNITE v4 post-finish stand/hold brain
	float Cmd[3] = {};
	float LastAction[MaxRoles] = {};
	float Obs[MaxObs] = {};

	const FRaceBrain& SelectActiveBrain() const;

	/** Resolves role-indexed and unmapped model addresses from unite/models/<creature>/contract.json. */
	bool Bind(const mjModel* m, const FString& InPrefix, const FUniteContractDesc& InContract, double InHomeHeight);

	virtual bool UpdateState(const mjModel* m, mjData* d) override;
	virtual void Control(const mjModel* m, mjData* d) override;
	virtual void ResetToSpawn(const mjModel* m, mjData* d) override;
	virtual void KnockOver(const mjModel* m, mjData* d) override;
	virtual void RestartCommandRamp() override { Cmd[0] = Cmd[1] = Cmd[2] = 0.f; }
	virtual double CmdX() const override { return (double)Cmd[0]; }
	virtual bool Locomoting() const override { return !bRecoveringMode && PostFinishMode == ERacePostFinishMode::None; }
	virtual bool Recovering() const override { return bRecoveringMode || State == ERacerState::Fallen; }
	virtual float MeanJointVelocity(const mjData* d) const override;
	virtual float TorqueStress(const mjModel* m, const mjData* d) const override;

	double UpZ(const mjData* d) const
	{
		const double Qx = d->qpos[RootQ + 4];
		const double Qy = d->qpos[RootQ + 5];
		return 1.0 - 2.0 * (Qx * Qx + Qy * Qy);
	}

private:
	FUniteContractDesc Contract;
	int32 RoleAct[MaxRoles] = {};
	int32 RoleQadr[MaxRoles] = {};
	int32 RoleVadr[MaxRoles] = {};
	int32 NumExtra = 0;
	int32 ExtraAct[MaxExtraJoints] = {};
	int32 ExtraQadr[MaxExtraJoints] = {};
	int32 ExtraVadr[MaxExtraJoints] = {};
	double ExtraDefault[MaxExtraJoints] = {};
	int64 Phase = 0;
	double GaitPhase = 0.0;
	bool bRecoveringMode = false;
	int32 UprightDecisions = 0;

	void Clear();
	void Decide(const mjModel* m, mjData* d);
};
