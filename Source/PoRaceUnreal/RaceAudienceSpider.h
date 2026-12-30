#pragma once

// Sideline UNITE v4 audience_spider8 actor cheering beside the race track (RULES.md R6-R14, R15, R19, R26, R41, R46).
// Runs its own MuJoCo 4.2.0 simulation at the contract physics (0.005 s, decimation 4, implicitfast, Newton) so the
// frozen track XMLs keep regression parity untouched. Renders Chaos-free static mesh primitives directly from
// d->geom_xpos / d->geom_xmat via URLab's MjUtils conversion.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Racer.h"
#include "RaceThirdParty.h"
#include "Unite/audience_spider8.gen.h"
RACE_MUJOCO_INCLUDES_START
#include <mujoco/mujoco.h>
RACE_MUJOCO_INCLUDES_END
#include "RaceAudienceSpider.generated.h"

class UNNEModelData;
class UStaticMeshComponent;

UCLASS()
class PORACEUNREAL_API ARaceAudienceSpider : public AActor
{
	GENERATED_BODY()

public:
	ARaceAudienceSpider();

	/** Relative to ProjectDir. */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FString CreatureXmlPath = TEXT("unite/models/audience_spider8/creature.xml");

	/** Relative to ProjectDir (overridden by -AudienceSpiderBrain=<path>). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FString BrainOnnxPath = TEXT("unite/brains/audience_spider8_bob_dance_v2/policy.onnx");

	/** Starting X/Y beside the track (MuJoCo metres). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	FVector2D StartPosMj = FVector2D(10.0, 2.75);

	/** Starting heading facing the track (radians, MuJoCo frame). */
	UPROPERTY(EditAnywhere, Category = "PoRace|Audience")
	double StartYawRad = 0.0;

	/** Set sideline spawn position, heading, and optional brain path before FinishSpawning, or reset pose if already running. */
	void ConfigureForTrack(const FVector2D& InStartPosMj, double InStartYawRad, const FString& InBrainOnnxPath = FString());

	virtual void Tick(float DeltaSeconds) override;

	bool IsReady() const { return bReady; }
	bool IsPolicyLoaded() const { return Brain.IsValid(); }
	const FString& GetStatusLine() const { return StatusLine; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FGeomVisual
	{
		int32 GeomId = -1;
		int32 GeomType = 0;
		double SizeX = 0.0;
		double SizeY = 0.0;
		double SizeZ = 0.0;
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
	int32 RoleQ[UniteContract_audience_spider8::kNRoles];
	int32 RoleV[UniteContract_audience_spider8::kNRoles];
	int32 RoleCtrl[UniteContract_audience_spider8::kNRoles];

	float Obs[UniteContract_audience_spider8::kNObs];
	float Action[UniteContract_audience_spider8::kNAction];
	float PrevAction[UniteContract_audience_spider8::kNAction];
	float Targets[UniteContract_audience_spider8::kNRoles];

	UPROPERTY(Transient)
	TObjectPtr<UNNEModelData> ModelData;

	FRaceBrain Brain;
	TArray<FGeomVisual> GeomVisuals;

	double AccumulatorS = 0.0;
	double GaitPhase = 0.0;
	uint64 PhysicsStepCount = 0;

	bool bReady = false;
	FString BrainName = TEXT("audience_spider8_bob_dance_v2");
	FString StatusLine;
};
