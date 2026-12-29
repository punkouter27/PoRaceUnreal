#pragma once

// One UNITE v4 Go2 in a shared race model: its portable locomotion brain and auto-reset.
// tools/racesim/racelib/go2racer.py is the same class line for line.

#include "CoreMinimal.h"
#include "RaceContract.gen.h"
#include "Racer.h"
#include "Unite/go2.gen.h"

class FGo2Racer : public FRacer
{
public:
	static constexpr int32 Nu = UniteContract_go2::kNAction;
	static constexpr double GaitPeriodS = 0.8;
	static constexpr double FallenHeightFrac = 0.55;
	static constexpr double UprightRecoveryZ = 0.9;
	static constexpr double UprightRecoveryHeightFrac = 0.75;
	static constexpr int32 UprightRecoveryDecisions = 25;

	FRaceBrain Loco;
	FRaceBrain WalkBrain;	// optional downshift gait (e.g. go2_walk_v2 when racing with go2_trotting_pace_v1)
	FRaceBrain Getup;	// optional verified UNITE v4 fall-recovery brain
	FRaceBrain VictoryHop;	// optional verified UNITE v4 post-finish victory hop (1st place)
	FRaceBrain HoldPose;	// optional verified UNITE v4 post-finish hold pose
	float Cmd[3] = {};
	float LastAction[Nu] = {};
	float Obs[UniteContract_go2::kNObs] = {};	// the last decision's UNITE v4 observation (67 floats)

	const FRaceBrain& SelectActiveBrain() const;
	bool IsRecoveringMode() const { return bRecoveringMode; }
	void SetRecoveringModeForTest(bool bInRecovering) { bRecoveringMode = bInRecovering; }

	/** Resolves this racer's model addresses (Prefix + contract names). False when any is missing. */
	bool Bind(const mjModel* m, const FString& InPrefix, double InHomeHeight);

	virtual bool UpdateState(const mjModel* m, mjData* d) override;
	virtual void Control(const mjModel* m, mjData* d) override;
	virtual void ResetToSpawn(const mjModel* m, mjData* d) override;
	virtual void KnockOver(const mjModel* m, mjData* d) override;
	virtual void RestartCommandRamp() override { Cmd[0] = Cmd[1] = Cmd[2] = 0.f; }
	virtual double CmdX() const override { return (double)Cmd[0]; }
	virtual bool Locomoting() const override { return !bRecoveringMode; }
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
	int32 Act[Nu] = {}, Qadr[Nu] = {}, Vadr[Nu] = {};
	int64 Phase = 0;			// physics steps since the last reset
	double GaitPhase = 0.0;
	bool bRecoveringMode = false;
	int32 UprightDecisions = 0;

	void Clear();
	void Decide(const mjModel* m, mjData* d);
};
