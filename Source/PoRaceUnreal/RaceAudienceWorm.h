#pragma once

// Sideline UNITE v4 audience_worm3 actor patrolling beside the race track (RULES.md R6-R14, R15, R19, R26, R41, R46).
// Runs its own MuJoCo 4.1.0 simulation at the contract physics (0.005 s, decimation 4, implicitfast, Newton) so the
// frozen track XMLs (0.004 s, Euler, 1 iteration) keep regression parity untouched. Renders Chaos-free static mesh
// primitives directly from d->geom_xpos / d->geom_xmat via URLab's MjUtils conversion.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RaceThirdParty.h"
#include "Unite/audience_worm3.gen.h"
RACE_MUJOCO_INCLUDES_START
#include <mujoco/mujoco.h>
RACE_MUJOCO_INCLUDES_END
#include "RaceAudienceWorm.generated.h"

class UNNEModelData;
class UStaticMeshComponent;
namespace UE::NNE { class IModelInstanceCPU; }

UCLASS()
class PORACEUNREAL_API ARaceAudienceWorm : public AActor
{
	GENERATED_BODY()

public:
	ARaceAudienceWorm();

	/** Relative to ProjectDir. */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FString CreatureXmlPath = TEXT("unite/models/audience_worm3/creature.xml");

	/** Relative to ProjectDir (overridden by -AudienceWormBrain=<path>). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FString BrainOnnxPath = TEXT("unite/brains/audience_worm3_crawl_patrol_v1/policy.onnx");

	/** Starting X/Y beside the track (MuJoCo metres). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FVector2D StartPosMj = FVector2D(6.0, 2.65);

	/** Starting heading along the track straight (radians, MuJoCo frame). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	double StartYawRad = 0.0;

	/** Desired crawl patrol speed (m/s, clamped to the training card's command_ranges.vx). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	float PatrolSpeed = 0.13f;

	/** Patrol distance on each side of StartPosMj along StartYawRad (m). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	double PatrolHalfSpanM = 1.5;

	/** Initial patrol direction along StartYawRad (+1 forward, -1 backward). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	float InitialPatrolDir = 1.0f;

	/** Set sideline spawn position, heading, and initial direction before FinishSpawning, or reset pose if already running. */
	void ConfigureForTrack(const FVector2D& InStartPosMj, double InStartYawRad, float InInitialPatrolDir = 1.0f);

	virtual void Tick(float DeltaSeconds) override;

	bool IsReady() const { return bReady; }
	bool IsPolicyLoaded() const { return Net.IsValid(); }
	const FString& GetStatusLine() const { return StatusLine; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FGeomVisual
	{
		int32 GeomId = -1;
		int32 GeomType = 0;
		double RadiusM = 0.0;
		double HalfLenM = 0.0;
		TObjectPtr<UStaticMeshComponent> BodyComp;
		TObjectPtr<UStaticMeshComponent> CapA;
		TObjectPtr<UStaticMeshComponent> CapB;
	};

	bool InitMuJoCo(FString& OutError);
	bool VerifyAndLoadPolicy(const FString& OnnxFullPath, FString& OutError);
	void ResetPoseToStart();
	void BuildVisuals();
	void StepOnePhysicsTick();
	void SyncVisuals();

	mjModel* Model = nullptr;
	mjData* Data = nullptr;

	int32 RootBodyId = -1;
	int32 RootQ = -1;
	int32 RootV = -1;
	int32 RoleQ[UniteContract_audience_worm3::kNRoles];
	int32 RoleV[UniteContract_audience_worm3::kNRoles];
	int32 RoleCtrl[UniteContract_audience_worm3::kNRoles];

	float Obs[UniteContract_audience_worm3::kNObs];
	float Action[UniteContract_audience_worm3::kNAction];
	float PrevAction[UniteContract_audience_worm3::kNAction];
	float Targets[UniteContract_audience_worm3::kNRoles];

	UPROPERTY(Transient)
	TObjectPtr<UNNEModelData> ModelData;

	TSharedPtr<UE::NNE::IModelInstanceCPU> Net;
	TArray<FGeomVisual> GeomVisuals;

	double AccumulatorS = 0.0;
	double GaitPhase = 0.0;
	uint64 PhysicsStepCount = 0;
	float PatrolDir = 1.0f;
	float CmdLoVx = -0.15f;
	float CmdHiVx = 0.15f;

	bool bReady = false;
	FString BrainName = TEXT("audience_worm3_crawl_patrol_v1");
	FString StatusLine;
};
