#pragma once

// One UNITE v4 Unitree R1 A5 humanoid in a shared race model: portable 131->28 brain and optional getup hook.
// Zero per-tick heap allocations (UNITE R34). Mirrors tools/racesim/racelib/unite_racer.py.

#include "CoreMinimal.h"
#include "Racer.h"
#include "Unite/unitree_r1_a5.gen.h"

class FHumanoidRacer : public FRacer
{
public:
	static constexpr int32 NRoles = UniteContract_unitree_r1_a5::kNRoles;
	static constexpr int32 NObs = UniteContract_unitree_r1_a5::kNObs;
	static constexpr int32 RaceDecimation = 5;	// 5 * 0.004 s = 0.02 s (50 Hz)
	static constexpr float CmdSlewStep = 0.04f;	// 2.0/s * 0.02 s
	static constexpr double GaitPeriodS = 0.8;
	static constexpr double FallenHeightFrac = 0.55;
	static constexpr double UprightRecoveryZ = 0.9;
	static constexpr double UprightRecoveryHeightFrac = 0.75;
	static constexpr int32 UprightRecoveryDecisions = 25;

	FRaceBrain Loco;
	FRaceBrain WalkBrain;	// optional adaptive downshift gait (yellow flag / sharp corners)
	FRaceBrain HoldPose;	// optional post-finish stand pose (r1_stand_v5_portable)
	FRaceBrain Getup;	// optional verified UNITE v4 fall-recovery brain
	float Cmd[3] = {};
	float LastAction[NRoles] = {};
	float Obs[NObs] = {};

	const FRaceBrain& SelectActiveBrain() const;

	/** Resolves this humanoid's role-indexed model addresses (Prefix + contract names). False when any active role is missing. */
	bool Bind(const mjModel* m, const FString& InPrefix, double InHomeHeight);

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
	int32 RoleAct[NRoles] = {};
	int32 RoleQadr[NRoles] = {};
	int32 RoleVadr[NRoles] = {};
	int64 Phase = 0;
	double GaitPhase = 0.0;
	bool bRecoveringMode = false;
	int32 UprightDecisions = 0;

	void Clear();
	void Decide(const mjModel* m, mjData* d);
};
