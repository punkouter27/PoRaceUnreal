#pragma once

// Visual-only VFX layer for PoRaceUnreal (ZERO Chaos physics; every component has NoCollision + SimulatePhysics=false).
// Drives:
//   - MPC_RaceTelemetry global shader parameters (time, wetness, puddle ripple XY/time, yellow caution strobe)
//   - Torque-stress emissive glow markers & pre-fall instability highlight
//   - GPU-instanced volumetric dust/smoke plumes & bump spark bursts
//   - 1.5 s forward-integrated tactical intent ribbons (cyan = cruise, amber = passing/avoid, magenta = block)
//   - Capture-point ground markers & persistent rubber scuff marks
//   - Incident replay 3D contact force arrows
//   - Cosmetic cloth wind phase & weather lighting modulation

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RacerController.h"
#include "RaceReplayBuffer.h"
#include "RaceVisualFX.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;

struct FRaceWeatherState
{
	FString Condition = TEXT("clear");
	float Wetness = 0.15f;
	float FogDensity = 0.0006f;
	float SunElevationDeg = 22.f;
};

UCLASS(ClassGroup = (PoRace), meta = (BlueprintSpawnableComponent))
class PORACEUNREAL_API URaceVisualFXComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	URaceVisualFXComponent();

	UPROPERTY(EditAnywhere, Category = "PoRace|FX")
	bool bShowRibbons = false;

	UPROPERTY(EditAnywhere, Category = "PoRace|FX")
	bool bShowTorqueXRay = false;

	UPROPERTY(EditAnywhere, Category = "PoRace|FX")
	bool bShowParticles = true;

	UPROPERTY(EditAnywhere, Category = "PoRace|FX")
	float TrackWetness = 0.2f;

	void UpdateFX(float DeltaSeconds, const FRaceHud& Hud, const FRaceReplayFrame* ReplayFrame = nullptr);
	void SpawnConfettiBurst(const FVector& OriginUE, int32 Count = 90);
	void ApplyWeather(const FRaceWeatherState& Weather);
	void ToggleRibbons() { bShowRibbons = !bShowRibbons; }
	void ToggleTorqueXRay() { bShowTorqueXRay = !bShowTorqueXRay; }
	bool AreRibbonsVisible() const { return bShowRibbons; }
	bool IsTorqueXRayVisible() const { return bShowTorqueXRay; }

protected:
	virtual void BeginPlay() override;

private:
	struct FParticleSlot
	{
		FVector Pos = FVector::ZeroVector;
		FVector Vel = FVector::ZeroVector;
		float Age = 0.f;
		float Life = 0.f;
		float BaseScale = 0.1f;
		bool bActive = false;
	};

	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> TelemetryMPC;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> DustISM;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> SparkISM;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> MarkerISM;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> ScuffISM;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> ConfettiISM;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> RibbonMesh;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DustMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SparkMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MarkerMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ScuffMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ConfettiMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> RibbonMat;

	static constexpr int32 MaxDust = 96;
	static constexpr int32 MaxSparks = 48;
	static constexpr int32 MaxScuffs = 64;
	static constexpr int32 MaxConfetti = 140;

	TArray<FParticleSlot> DustPool;
	TArray<FParticleSlot> SparkPool;
	TArray<FParticleSlot> ConfettiPool;
	TArray<FTransform> ScuffTransforms;
	int32 ScuffCursor = 0;
	int32 DustCursor = 0;
	int32 SparkCursor = 0;
	int32 ConfettiCursor = 0;
	float SimTime = 0.f;
	int32 LastBumps = 0;
	float LastRippleTime = 0.f;
	FVector LastRipplePosUE = FVector::ZeroVector;
	float ScuffAccum = 0.f;
	float RibbonAccum = 0.f;
	int32 LastRibbonVertCount = 0;

	void SpawnDust(const FVector& PosUE, const FVector& VelUE, float Scale, float Life);
	void SpawnSparkBurst(const FVector& PosUE, int32 Count);
	void RebuildRibbons(const FRaceHud& Hud);
	void UpdateParticles(float DeltaSeconds);
	void PushMPC(const FRaceHud& Hud);
};
