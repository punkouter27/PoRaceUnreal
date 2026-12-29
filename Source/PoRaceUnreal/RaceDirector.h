#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RaceCloudService.h"
#include "RaceRegistry.h"
#include "RaceReplayBuffer.h"
#include "RaceUnitePresets.h"
#include "RacerController.h"
#include "RaceDirector.generated.h"

class ACameraActor;
class URaceProceduralAudioComponent;
class URaceVisualFXComponent;

UENUM(BlueprintType)
enum class ERaceCameraMode : uint8
{
	Broadcast,
	Follow,
	Orbit,
	Free
};

/**
 * Game-thread broadcast director:
 *   - Chase / follow / orbit / free camera + ZMP pre-fall instability whip-pan & 0.25x incident replay
 *   - UNITE UE5 rendering & MetaSounds preset loader (Lumen Lite, MegaLights, Grain Player)
 *   - Chaos-free URaceVisualFXComponent (ribbons, dust/sparks, torque X-Ray, puddle ripples, scuffs)
 *   - Low-latency procedural & animal vocalization synth (URaceProceduralAudioComponent)
 *   - Azure-first commentary / telemetry / weather client (disabled under -RaceTest)
 *   - Mandatory marker & zero-Chaos checks (-RaceTest exits 3 on any failure)
 */
UCLASS()
class PORACEUNREAL_API ARaceDirector : public AActor
{
	GENERATED_BODY()

public:
	ARaceDirector();

	UPROPERTY(EditAnywhere, Category = "PoRace")
	TObjectPtr<ACameraActor> Camera;

	/** Chase offsets, metres: behind the pack, above it, and the height the camera looks at. */
	UPROPERTY(EditAnywhere, Category = "PoRace")
	FVector Chase = FVector(5.5, 1.2, 2.8);

	UPROPERTY(EditAnywhere, Category = "PoRace")
	float LookHeight = 0.12f;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	ERaceCameraMode CycleCameraMode();
	void SetCameraMode(ERaceCameraMode InMode);
	ERaceCameraMode GetCameraMode() const { return CameraMode; }

	void TriggerIncidentReplay();
	void ToggleAudioMute();
	bool IsAudioMuted() const;
	void ToggleRibbons();
	void ToggleTorqueXRay();
	bool AreRibbonsVisible() const;
	bool IsTorqueXRayVisible() const;
	void RefreshWeather();
	const FString& GetLatestCaption() const { return LatestCaption; }
	const FString& GetActiveBattleText() const { return ActiveBattleText; }
	const FString& GetStewardReport() const { return StewardReport; }
	bool IsReplayActive() const { return ReplayBuffer.IsPlaying(); }
	const FRaceWeatherState& GetWeatherState() const { return WeatherState; }

private:
	UPROPERTY(VisibleAnywhere, Category = "PoRace|FX")
	TObjectPtr<URaceVisualFXComponent> VisualFX;

	UPROPERTY(VisibleAnywhere, Category = "PoRace|Audio")
	TObjectPtr<URaceProceduralAudioComponent> ProceduralAudio;

	TWeakObjectPtr<URacerController> Controller;
	FRaceHud Race;
	FRaceReplayBuffer ReplayBuffer;
	FRaceCloudService CloudService;
	FRaceWeatherState WeatherState;
	TArray<FRaceRacerInfo> Roster;
	bool bChaosChecked = false, bMarkerChecked = false, bHaveCamera = false, bSawRace = false, bParkedHidden = false, bAudienceSpawned = false, bRgbdDisabled = false;
	bool bTelemetrySubmitted = false;
	bool bStartCaptionSent = false;
	int32 Ticks = 0, ShotsTaken = 0;
	int32 LastEventCount = 0;
	int32 LastBumpsReplay = 0;
	double LastReplayAt = -10.0;
	float ReplaySampleAccum = 0.f;
	float InstabilityCutCooldown = 0.f;
	float ShotTimer = 0.f;
	int32 ShotIndex = 0;
	float CurrentFov = 68.f;
	float ShakeEnergy = 0.f;
	double LastBattleCaptionAt = -20.0;
	double LastTumbleReplayAt = -20.0;
	double FinishOrbitAngle = 0.0;
	bool bFinalStretchSent = false;
	bool bLaunchConfettiSent = false;
	bool bFinishConfettiSent = false;
	FString ActiveBattleText;
	FString LatestCaption;
	FString StewardReport;
	FString ShotDir;
	double QuitAt = -1.0, WaitedSeconds = 0.0;
	bool bGaveUp = false;
	ERaceCameraMode CameraMode = ERaceCameraMode::Broadcast;
	float OrbitAngleRad = 0.f;
	FVector CamPos = FVector::ZeroVector, CamFwd = FVector::ForwardVector;
	FVector CamLook = FVector::ZeroVector;
	bool bHaveCamLook = false;
	int32 HeldBattleIdx = -1;
	float BattleHoldTimer = 0.f;
	FVector FreeCamPos = FVector::ZeroVector, FreeLookOffset = FVector(600.0, 0.0, -120.0);
	void CheckChaos();
	void DisableUnusedRgbdCameras();
	void EnhanceBroadcastLighting();
	void CheckMarkers(float DeltaSeconds);
	void SpawnAudienceWorm();
	void Fail(const FString& What);
};
