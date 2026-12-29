#include "RaceDirector.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RaceAudienceWorm.h"
#include "RaceNames.h"
#include "RaceProceduralAudio.h"
#include "RaceRegistry.h"
#include "RaceThirdParty.h"
#include "RaceTrack.h"
#include "RaceVisualFX.h"
#include "UnrealClient.h"
RACE_MUJOCO_INCLUDES_START
#include "MuJoCo/Components/Bodies/MjBody.h"
#include "MuJoCo/Components/Sensors/MjCamera.h"
#include "MuJoCo/Core/AMjManager.h"
#include "MuJoCo/Core/MjPhysicsEngine.h"
#include "MuJoCo/Utils/MjUtils.h"
RACE_MUJOCO_INCLUDES_END
#include <cmath>

ARaceDirector::ARaceDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	VisualFX = CreateDefaultSubobject<URaceVisualFXComponent>(TEXT("VisualFX"));
	ProceduralAudio = CreateDefaultSubobject<URaceProceduralAudioComponent>(TEXT("ProceduralAudio"));
	ProceduralAudio->SetupAttachment(RootComponent);
}

void ARaceDirector::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogRace, Log, TEXT("director: BeginPlay (camera %s, tick %s)"), Camera ? *Camera->GetName() : TEXT("none"),
		IsActorTickEnabled() ? TEXT("on") : TEXT("off"));

	const FRaceRenderingPreset RenderPreset = RaceUnitePresets::LoadRenderingPreset();
	RaceUnitePresets::ApplyRenderingCVars(RenderPreset, true);
	const FRaceMetaSoundsPreset AudioPreset = RaceUnitePresets::LoadMetaSoundsPreset();
	if (ProceduralAudio)
	{
		ProceduralAudio->ConfigurePreset(AudioPreset);
		if (FParse::Param(FCommandLine::Get(), TEXT("nosound")) || FParse::Param(FCommandLine::Get(), TEXT("RaceTest")))
		{
			ProceduralAudio->SetMuted(true);
		}
	}

	if (FParse::Value(FCommandLine::Get(), TEXT("RaceShots="), ShotDir)) ShotDir = FPaths::ConvertRelativePathToFull(ShotDir);
	FParse::Value(FCommandLine::Get(), TEXT("RaceQuitAt="), QuitAt);
	if (Camera)
	{
		UCameraComponent* Cam = Camera->GetCameraComponent();
		FPostProcessSettings& PP = Cam->PostProcessSettings;
		PP.bOverride_MotionBlurAmount = true;
		PP.MotionBlurAmount = 0.f;
		Cam->SetConstraintAspectRatio(false);
		Cam->bOverrideAspectRatioAxisConstraint = true;
		Cam->AspectRatioAxisConstraint = EAspectRatioAxisConstraint::AspectRatio_MaintainYFOV;
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->SetViewTarget(Camera);
	}
	EnhanceBroadcastLighting();
	RefreshWeather();
}

void ARaceDirector::EnhanceBroadcastLighting()
{
	UWorld* World = GetWorld();
	if (!World) return;

	// 1. Elevate & brighten key Sun so robots aren't backlit into silhouette; check for existing FillSun.
	bool bHasFill = false;
	for (TActorIterator<ADirectionalLight> It(World); It; ++It)
	{
		ADirectionalLight* DL = *It;
		if (!DL) continue;
		if (DL->ActorHasTag(TEXT("PoRaceFillSun")) || DL->GetName().Contains(TEXT("FillSun")))
		{
			bHasFill = true;
			if (UDirectionalLightComponent* FC = Cast<UDirectionalLightComponent>(DL->GetLightComponent()))
			{
				FC->SetMobility(EComponentMobility::Movable);
				DL->SetActorRotation(FRotator(-32.f, -138.f, 0.f));
				FC->SetIntensity(2.4f);
				FC->SetLightColor(FColor(200, 224, 255));
				FC->SetCastShadows(false);
				FC->SetAtmosphereSunLight(false);
				FC->ForwardShadingPriority = 0;
				FC->bAffectTranslucentLighting = false;
				FC->MarkRenderStateDirty();
			}
		}
		else if (UDirectionalLightComponent* SC = Cast<UDirectionalLightComponent>(DL->GetLightComponent()))
		{
			SC->SetMobility(EComponentMobility::Movable);
			DL->SetActorRotation(FRotator(-48.f, 42.f, 0.f));
			SC->SetIntensity(9.0f);
			SC->SetLightColor(FColor(255, 246, 230));
			SC->ForwardShadingPriority = 1;
			SC->MarkRenderStateDirty();
		}
	}

	// 2. Shadowless opposite-azimuth fill light lifts dark robot undersides/faces without extra shadow cost.
	if (!bHasFill)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ADirectionalLight* Fill = World->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FVector::ZeroVector, FRotator(-32.f, -138.f, 0.f), Params))
		{
			Fill->Tags.Add(TEXT("PoRaceFillSun"));
			if (UDirectionalLightComponent* FC = Cast<UDirectionalLightComponent>(Fill->GetLightComponent()))
			{
				FC->SetMobility(EComponentMobility::Movable);
				FC->SetIntensity(2.4f);
				FC->SetLightColor(FColor(200, 224, 255));
				FC->SetCastShadows(false);
				FC->SetAtmosphereSunLight(false);
				FC->ForwardShadingPriority = 0;
				FC->bAffectTranslucentLighting = false;
				FC->MarkRenderStateDirty();
			}
		}
	}

	// 3. Upgrade SkyLight with bright ground-bounce lower hemisphere (prevents crushed black silhouettes).
	for (TActorIterator<ASkyLight> It(World); It; ++It)
	{
		if (USkyLightComponent* SLC = It->GetLightComponent())
		{
			SLC->SetMobility(EComponentMobility::Movable);
			SLC->SetRealTimeCapture(true);
			SLC->SetIntensity(2.2f);
			SLC->bLowerHemisphereIsBlack = false;
			SLC->LowerHemisphereColor = FLinearColor(0.28f, 0.31f, 0.36f, 1.f);
			SLC->MarkRenderStateDirty();
			SLC->RecaptureSky();
		}
	}

	// 4. Lift exposure & shadow gain so dark Go2/Unitree R1 armor reads clearly against bright sky.
	auto ApplyExposure = [](FPostProcessSettings& PP)
	{
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = 0.45f;
		PP.bOverride_AutoExposureMinBrightness = true;
		PP.AutoExposureMinBrightness = 0.40f;
		PP.bOverride_AutoExposureMaxBrightness = true;
		PP.AutoExposureMaxBrightness = 1.25f;
		PP.bOverride_VignetteIntensity = true;
		PP.VignetteIntensity = 0.14f;
		PP.bOverride_ColorGainShadows = true;
		PP.ColorGainShadows = FVector4(1.16, 1.16, 1.20, 1.0);
	};

	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (It->bUnbound) ApplyExposure(It->Settings);
	}
	if (Camera && Camera->GetCameraComponent())
	{
		ApplyExposure(Camera->GetCameraComponent()->PostProcessSettings);
	}
	UE_LOG(LogRace, Display, TEXT("[Director] applied broadcast 3-point stadium lighting (key=9.0, fill=2.4, sky=2.2, EV+0.45)"));
}

void ARaceDirector::RefreshWeather()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("RaceTest"))) return;
	TWeakObjectPtr<ARaceDirector> WeakThis(this);
	CloudService.FetchWeather(FOnRaceWeatherReady::CreateLambda([WeakThis](const FRaceWeatherState& W)
	{
		if (!WeakThis.IsValid()) return;
		WeakThis->WeatherState = W;
		if (WeakThis->VisualFX) WeakThis->VisualFX->ApplyWeather(W);
		for (TActorIterator<AExponentialHeightFog> It(WeakThis->GetWorld()); It; ++It)
		{
			if (UExponentialHeightFogComponent* Fog = It->GetComponent()) Fog->SetFogDensity(W.FogDensity);
		}
	}));
}

void ARaceDirector::TriggerIncidentReplay()
{
	ReplayBuffer.TriggerReplay(4.0);
}

void ARaceDirector::ToggleAudioMute()
{
	if (ProceduralAudio) ProceduralAudio->SetMuted(!ProceduralAudio->IsMuted());
}

bool ARaceDirector::IsAudioMuted() const
{
	return !ProceduralAudio || ProceduralAudio->IsMuted();
}

void ARaceDirector::ToggleRibbons()
{
	if (VisualFX) VisualFX->ToggleRibbons();
}

void ARaceDirector::ToggleTorqueXRay()
{
	if (VisualFX) VisualFX->ToggleTorqueXRay();
}

bool ARaceDirector::AreRibbonsVisible() const
{
	return VisualFX && VisualFX->AreRibbonsVisible();
}

bool ARaceDirector::IsTorqueXRayVisible() const
{
	return VisualFX && VisualFX->IsTorqueXRayVisible();
}

void ARaceDirector::DisableUnusedRgbdCameras()
{
	bRgbdDisabled = true;
	if (FParse::Param(FCommandLine::Get(), TEXT("KeepRgbdCameras"))) return;
	int32 Disabled = 0;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		TInlineComponentArray<UMjCamera*> MjCams(*It);
		for (UMjCamera* Cam : MjCams)
		{
			if (!Cam) continue;
			const FString Name = Cam->GetName();
			if (Name.Contains(TEXT("rgbd"), ESearchCase::IgnoreCase) || Cam->MjName.Contains(TEXT("rgbd"), ESearchCase::IgnoreCase))
			{
				Cam->bEnableZmqBroadcast = false;
				Cam->bEnableShmBroadcast = false;
				Cam->SetStreamingEnabled(false);
				if (Cam->CaptureComponent)
				{
					Cam->CaptureComponent->bCaptureEveryFrame = false;
					Cam->CaptureComponent->bCaptureOnMovement = false;
					Cam->CaptureComponent->SetComponentTickEnabled(false);
				}
				++Disabled;
			}
		}
		TInlineComponentArray<USceneCaptureComponent2D*> Caps(*It);
		for (USceneCaptureComponent2D* Cap : Caps)
		{
			if (!Cap) continue;
			if (Cap->GetName().Contains(TEXT("rgbd"), ESearchCase::IgnoreCase))
			{
				Cap->bCaptureEveryFrame = false;
				Cap->bCaptureOnMovement = false;
				Cap->SetComponentTickEnabled(false);
				++Disabled;
			}
		}
	}
	UE_LOG(LogRace, Display, TEXT("[Director] disabled %d unused RGBD cameras (pass -KeepRgbdCameras to retain)"), Disabled);
}

void ARaceDirector::Fail(const FString& What)
{
	UE_LOG(LogRace, Error, TEXT("[Check] %s FAIL"), *What);
	URacerController::CheckFailures.fetch_add(1);
}

void ARaceDirector::SpawnAudienceWorm()
{
	bAudienceSpawned = true;
	if (FParse::Param(FCommandLine::Get(), TEXT("NoAudienceWorm"))) return;
	if (TActorIterator<ARaceAudienceWorm>(GetWorld())) return;
	if (Race.TrackId.IsEmpty()) return;
	const TSharedPtr<FJsonObject> TrackJson = Race::LoadJson(FString::Printf(TEXT("data/tracks/%s.json"), *Race.TrackId));
	FRaceTrack Track;
	if (!TrackJson || !Track.Load(*TrackJson) || Track.Length <= 0.0) return;

	struct FSidelineSlot { double S; double Side; float Dir; };
	const double L = Track.Length;
	const double Clearance = Track.HalfWidth + 0.65;
	const FSidelineSlot ClosedSlots[4] = {
		{ FMath::Min(6.0, L * 0.12),  1.0,  1.0f },
		{ FMath::Min(14.0, L * 0.22), -1.0, -1.0f },
		{ L * 0.56,  1.0,  1.0f },
		{ L * 0.64, -1.0, -1.0f },
	};
	const FSidelineSlot OpenSlots[4] = {
		{ FMath::Min(6.0, L * 0.10),  1.0,  1.0f },
		{ FMath::Min(14.0, L * 0.20), -1.0, -1.0f },
		{ L * 0.45,  1.0,  1.0f },
		{ L * 0.75, -1.0, -1.0f },
	};
	const FSidelineSlot* Slots = Track.bClosed ? ClosedSlots : OpenSlots;

	int32 Spawned = 0;
	for (int32 i = 0; i < 4; ++i)
	{
		FVector2D Tan;
		const FVector2D Pt = Track.PointAt(Slots[i].S, Tan);
		const FVector2D PosMj = Pt + FRaceTrack::Left(Tan) * (Slots[i].Side * Clearance);
		const double YawRad = std::atan2(Tan.Y, Tan.X);
		if (ARaceAudienceWorm* Worm = GetWorld()->SpawnActorDeferred<ARaceAudienceWorm>(ARaceAudienceWorm::StaticClass(), FTransform::Identity))
		{
			Worm->ConfigureForTrack(PosMj, YawRad, Slots[i].Dir);
			UGameplayStatics::FinishSpawningActor(Worm, FTransform::Identity);
			++Spawned;
		}
	}
	UE_LOG(LogRace, Display, TEXT("[AudienceWorm] spawned %d sideline spectators beside %s"), Spawned, *Race.TrackId);
}

void ARaceDirector::CheckChaos()
{
	bChaosChecked = true;
	int32 Components = 0, Simulating = 0, Colliding = 0;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		TInlineComponentArray<UPrimitiveComponent*> Prims(*It);
		for (UPrimitiveComponent* P : Prims)
		{
			++Components;
			if (P->IsSimulatingPhysics()) { ++Simulating; UE_LOG(LogRace, Error, TEXT("[Check] Chaos simulates %s.%s"), *It->GetName(), *P->GetName()); }
			if (P->GetCollisionEnabled() == ECollisionEnabled::PhysicsOnly || P->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics) ++Colliding;
		}
	}
	if (Simulating) Fail(FString::Printf(TEXT("no Chaos: %d of %d primitive components simulate"), Simulating, Components));
	else UE_LOG(LogRace, Display, TEXT("[Check] no Chaos: 0 of %d primitive components simulate (%d have physics collision, never stepped) OK"), Components, Colliding);
}

void ARaceDirector::CheckMarkers(float DeltaSeconds)
{
	bMarkerChecked = true;
	const double P0[3] = { 0, 0, 0 }, PX[3] = { 1, 0, 0 }, PY[3] = { 0, 1, 0 }, PZ[3] = { 0, 0, 1 };
	const FVector U0 = MjUtils::MjToUEPosition(P0), UX = MjUtils::MjToUEPosition(PX), UY = MjUtils::MjToUEPosition(PY), UZ = MjUtils::MjToUEPosition(PZ);
	const bool bPts = U0.Equals(FVector(0, 0, 0), 1e-6) && UX.Equals(FVector(100, 0, 0), 1e-6) && UY.Equals(FVector(0, -100, 0), 1e-6) && UZ.Equals(FVector(0, 0, 100), 1e-6);
	if (!bPts) Fail(FString::Printf(TEXT("marker points: (1,0,0)->%s (0,1,0)->%s (0,0,1)->%s, want (100,0,0) (0,-100,0) (0,0,100)"), *UX.ToString(), *UY.ToString(), *UZ.ToString()));
	else UE_LOG(LogRace, Display, TEXT("[Check] marker points: origin, 1 m along x, y, z land at (0,0,0) (100,0,0) (0,-100,0) (0,0,100) cm OK"));

	AAMjManager* Mgr = AAMjManager::Instance;
	if (!Mgr || !Mgr->PhysicsEngine) { Fail(TEXT("marker bodies: no MuJoCo manager")); return; }
	TMap<int32, UMjBody*> Bodies;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		TInlineComponentArray<UMjBody*> Found(*It);
		for (UMjBody* B : Found) if (B->GetMj().id >= 0) Bodies.Add(B->GetMj().id, B);
	}
	Mgr->PhysicsEngine->WithRenderState([&](const FMjRenderSnapshot& Snap)
	{
		for (const FRaceHudRow& R : Race.Rows)
		{
			UMjBody* const* Body = Bodies.Find(R.BaseBody);
			if (!Body || Snap.XPos.Num() < 3 * R.BaseBody + 3) { Fail(FString::Printf(TEXT("marker body %s: no drawn base body (id %d)"), *R.Name, R.BaseBody)); continue; }
			const FVector Want = MjUtils::MjToUEPosition(&Snap.XPos[3 * R.BaseBody]);
			const FVector Drawn = (*Body)->GetComponentLocation();
			const double Gap = FVector::Dist(Want, Drawn);
			const double Allowed = Race.Phase == ERacePhase::Countdown ? 0.5 : 0.5 + 2.0 * R.Speed * 100.0 * FMath::Max(DeltaSeconds, 1.f / 250.f);
			if (Gap > Allowed) Fail(FString::Printf(TEXT("marker body %s: drawn at %s, MuJoCo says %s (%.2f cm apart, %.2f allowed)"), *R.Name, *Drawn.ToString(), *Want.ToString(), Gap, Allowed));
			else UE_LOG(LogRace, Display, TEXT("[Check] marker body %s: drawn %.3f cm from MuJoCo's base position %s (%s, %.2f cm allowed) OK"),
				*R.Name, Gap, *Want.ToString(), Race.Phase == ERacePhase::Countdown ? TEXT("on the grid") : TEXT("running"), Allowed);
		}
	});
}

void ARaceDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	++Ticks;
	if (!Controller.IsValid())
	{
		Controller = URacerController::Find(GetWorld());
		if (Controller.IsValid()) UE_LOG(LogRace, Log, TEXT("director: tick %d found the race controller %s"), Ticks, *Controller->GetPathName());
	}
	if (!Controller.IsValid()) return;
	Controller->MarkGameReady();
	Controller->GetHud(Race);
	if (!Race.bRace || Race.Rows.Num() == 0)
	{
		WaitedSeconds += DeltaSeconds;
		if (!bGaveUp && WaitedSeconds > 240.0 && FParse::Param(FCommandLine::Get(), TEXT("RaceTest")))
		{
			bGaveUp = true;
			Fail(TEXT("race start: no race 240 s after the first drawn frame (model compile or bind failed: see LogURLab / LogRace above)"));
			FPlatformMisc::RequestExitWithStatus(false, 2);
		}
		return;
	}
	if (!bSawRace)
	{
		bSawRace = true;
		CloudService.ResetRaceBudget();
		ReplayBuffer.Reset();
		UE_LOG(LogRace, Log, TEXT("director: tick %d sees the race (%s, %.2f s of countdown left, step %lld)"),
			Ticks, Race.Phase == ERacePhase::Countdown ? TEXT("countdown") : TEXT("racing"), Race.CountdownLeft, Race.Steps);
	}

	if (!bAudienceSpawned) SpawnAudienceWorm();
	if (!bRgbdDisabled) DisableUnusedRgbdCameras();
	if (!bChaosChecked) CheckChaos();
	if (!bParkedHidden)
	{
		bParkedHidden = true;
		const mjModel* m = AAMjManager::Instance && AAMjManager::Instance->PhysicsEngine ? AAMjManager::Instance->PhysicsEngine->GetModel() : nullptr;
		int32 Hidden = 0;
		if (m && Controller->ParkedRoots().Num())
			for (TActorIterator<AActor> It(GetWorld()); It; ++It)
			{
				TInlineComponentArray<UMjBody*> Bodies(*It);
				for (UMjBody* B : Bodies)
				{
					const int32 Id = B->GetMj().id;
					if (Id > 0 && Id < m->nbody && Controller->ParkedRoots().Contains(m->body_rootid[Id])) { B->SetVisibility(false, true); ++Hidden; }
				}
			}
		UE_LOG(LogRace, Log, TEXT("director: %d parked racers, %d drawn bodies hidden"), Controller->ParkedRoots().Num(), Hidden);
	}
	if (!bMarkerChecked && (Race.Phase != ERacePhase::Countdown || Race.CountdownLeft < 2.0)) CheckMarkers(DeltaSeconds);

	// Record 30 Hz ring buffer for 0.25x incident replay
	ReplaySampleAccum += DeltaSeconds;
	if (ReplaySampleAccum >= 1.f / 30.f && Race.Phase == ERacePhase::Racing)
	{
		ReplaySampleAccum = 0.f;
		FRaceReplayFrame RF;
		RF.RaceTime = Race.RaceTime;
		RF.BumpPosUE = Race.LastBumpPosUE;
		RF.BumpImpulseN = Race.LastBumpImpulseN;
		RF.Racers.Reserve(Race.Rows.Num());
		for (int32 i = 0; i < Race.Rows.Num(); ++i)
		{
			const FRaceHudRow& R = Race.Rows[i];
			FRaceReplayRacerSample S;
			S.PosUE = R.PosUE;
			S.CapturePointUE = R.CapturePointUE;
			S.Color = R.Color;
			S.TorqueStress = R.TorqueStress;
			S.InstabilityScore = R.InstabilityScore;
			S.FootImpulseN = R.FootImpulseN;
			S.bRecovering = R.bGettingUp;
			if (R.InstabilityScore > RF.PeakInstability) { RF.PeakInstability = R.InstabilityScore; RF.FocusRacerIdx = i; }
			RF.Racers.Add(S);
		}
		ReplayBuffer.Record(RF);
	}

	// Auto-trigger brief 0.25x incident replay on heavy collision (interactive races only)
	if (!FParse::Param(FCommandLine::Get(), TEXT("RaceTest")) && Race.Bumps > LastBumpsReplay && Race.LastBumpImpulseN > 85.f && (Race.RaceTime - LastReplayAt) > 12.0)
	{
		LastBumpsReplay = Race.Bumps;
		LastReplayAt = Race.RaceTime;
		ReplayBuffer.TriggerReplay(2.5);
	}
	const FRaceReplayFrame* ActiveReplay = ReplayBuffer.AdvanceReplay(DeltaSeconds);

	// Push live telemetry to procedural audio synth
	if (ProceduralAudio && Race.Rows.Num() > 0)
	{
		const FRaceHudRow& Lead = Race.Rows[0];
		bool bAnyRecovering = false;
		float MaxFoot = 0.f;
		for (const FRaceHudRow& R : Race.Rows) { bAnyRecovering |= R.bGettingUp; MaxFoot = FMath::Max(MaxFoot, R.FootImpulseN); }
		FRaceAudioTelemetry AT;
		AT.MeanJointVel = Lead.MeanJointVel;
		AT.TorqueStress = Lead.TorqueStress;
		AT.FootImpulseN = MaxFoot;
		AT.InstabilityScore = Lead.InstabilityScore;
		AT.LeaderSpeed = static_cast<float>(Lead.Speed);
		AT.bRacing = Race.Phase == ERacePhase::Racing;
		AT.bYellow = Race.bYellow;
		AT.bRecovering = bAnyRecovering;
		AT.CountdownInt = Race.Phase == ERacePhase::Countdown ? FMath::Max(1, FMath::CeilToInt(Race.CountdownLeft)) : 0;
		AT.EventCount = Race.RecentEvents.Num();
		ProceduralAudio->PushTelemetry(AT);
	}

	// Event-gated Azure-first commentary & post-race Steward's Report
	if (Race.Phase == ERacePhase::Racing && !bStartCaptionSent)
	{
		bStartCaptionSent = true;
		TWeakObjectPtr<ARaceDirector> WeakThis(this);
		CloudService.RequestCommentary(TEXT("start"), Race.Rows[0].Name, Race.Track,
			FOnRaceCommentaryReady::CreateLambda([WeakThis](const FString& Cap) { if (WeakThis.IsValid()) WeakThis->LatestCaption = Cap; }));
	}
	if (Race.RecentEvents.Num() > 0 && Race.RecentEvents.Num() != LastEventCount)
	{
		LastEventCount = Race.RecentEvents.Num();
		const FString& LatestEv = Race.RecentEvents.Last();
		TWeakObjectPtr<ARaceDirector> WeakThis(this);
		const FString EvType = LatestEv.Contains(TEXT("yellow")) ? TEXT("yellow") : LatestEv.Contains(TEXT("green")) ? TEXT("green") : TEXT("pass");
		CloudService.RequestCommentary(EvType, Race.Rows[0].Name, LatestEv,
			FOnRaceCommentaryReady::CreateLambda([WeakThis](const FString& Cap) { if (WeakThis.IsValid()) WeakThis->LatestCaption = Cap; }));
	}
	if (Race.Phase == ERacePhase::Finished && !bTelemetrySubmitted)
	{
		bTelemetrySubmitted = true;
		TWeakObjectPtr<ARaceDirector> WeakThis(this);
		CloudService.SubmitPostRaceTelemetry(Race.TrackId, Race.Seed, Race.Result, Race.ContactAuditLine, Race.AvgInferMs, Race.NanInfCount,
			FOnRaceCommentaryReady::CreateLambda([WeakThis](const FString& Report) { if (WeakThis.IsValid()) WeakThis->StewardReport = Report; }));
		CloudService.RequestCommentary(TEXT("finish"), Race.Rows.Num() ? Race.Rows[0].Name : TEXT("Leader"), Race.Track,
			FOnRaceCommentaryReady::CreateLambda([WeakThis](const FString& Cap) { if (WeakThis.IsValid()) WeakThis->LatestCaption = Cap; }));
	}

	if (VisualFX)
	{
		VisualFX->UpdateFX(DeltaSeconds, Race, ActiveReplay);
	}

	if (QuitAt >= 0.0 && Race.Phase != ERacePhase::Countdown && Race.RaceTime >= QuitAt)
	{
		QuitAt = -1.0;
		UE_LOG(LogRace, Display, TEXT("[RaceQuitAt] %.2f s: leaving"), Race.RaceTime);
		FPlatformMisc::RequestExit(false);
	}

	if (!ShotDir.IsEmpty())
	{
		auto Shot = [&](int32 Bit, const TCHAR* Name)
		{
			if (ShotsTaken & Bit) return;
			ShotsTaken |= Bit;
			FVector2D Size(0, 0);
			if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
			const FString File = FPaths::Combine(ShotDir, FString::Printf(TEXT("%s_%s_%.0fx%.0f.png"), *Race.Track.Replace(TEXT(" "), TEXT("")), Name, Size.X, Size.Y));
			FScreenshotRequest::RequestScreenshot(File, true, false);
			UE_LOG(LogRace, Display, TEXT("[Shot] %s"), *File);
		};
		if (Race.Phase == ERacePhase::Countdown && Race.CountdownLeft < 1.5) Shot(1, TEXT("1_grid"));
		if (Race.Phase == ERacePhase::Racing && Race.RaceTime > 12.0) Shot(2, TEXT("2_racing"));
		for (const FRaceHudRow& R : Race.Rows) if (R.bGettingUp && Race.Phase == ERacePhase::Racing) Shot(4, TEXT("3_getup"));
		if (Race.Phase == ERacePhase::Racing && Race.Rows.Num() && Race.Rows[0].Distance > Race.Total - 3.0) Shot(8, TEXT("4_finish"));
	}

	// Intro camera
	if (Race.IntroLeft > 0.0 && Race.Rows.Num())
	{
		if (Roster.Num() == 0) Roster = RaceRegistry::Racers();
		const int32 N = Race.Rows.Num();
		const int32 k = FMath::Clamp(FMath::FloorToInt((Race.IntroSeconds - Race.IntroLeft) / FMath::Max(Race.IntroSeconds / N, 1e-3)), 0, N - 1);
		const FRaceHudRow& R = Race.Rows[k];
		const FRaceRacerInfo* Info = RaceRegistry::FindRacer(Roster, R.Name);
		const double Height = Info ? Info->Height * 100.0 : 50.0;
		const FVector Fwd = Race.TangentUE.GetSafeNormal();
		const FVector Ground(R.PosUE.X, R.PosUE.Y, 0.0);
		const FVector Look = Ground + FVector::UpVector * Height * 0.55;
		const FVector Want = Ground + Fwd * FMath::Max(140.0, Height * 1.6) + FVector::CrossProduct(FVector::UpVector, Fwd) * Height * 0.35 + FVector::UpVector * Height * 0.7;
		const float A = 1.f - FMath::Exp(-4.f * DeltaSeconds);
		CamPos = bHaveCamera ? FMath::Lerp(CamPos, Want, A) : Want;
		bHaveCamera = true;
		CamFwd = Fwd;
		if (Camera) Camera->SetActorLocationAndRotation(CamPos, (Look - CamPos).Rotation());
		return;
	}

	// Pre-fall ZMP instability whip-pan in Broadcast mode
	InstabilityCutCooldown = FMath::Max(0.f, InstabilityCutCooldown - DeltaSeconds);
	int32 FocusIdx = -1;
	float BestInstab = 0.68f;
	if (CameraMode == ERaceCameraMode::Broadcast && Race.Phase == ERacePhase::Racing && !ActiveReplay)
	{
		for (int32 i = 0; i < Race.Rows.Num(); ++i)
		{
			if (Race.Rows[i].FinishTime < 0.0 && Race.Rows[i].InstabilityScore > BestInstab)
			{
				BestInstab = Race.Rows[i].InstabilityScore;
				FocusIdx = i;
			}
		}
	}

	FVector Target = FVector::ZeroVector;
	if (ActiveReplay && ActiveReplay->Racers.IsValidIndex(ActiveReplay->FocusRacerIdx))
	{
		Target = ActiveReplay->Racers[ActiveReplay->FocusRacerIdx].PosUE;
	}
	else if (FocusIdx >= 0 && InstabilityCutCooldown <= 0.f)
	{
		Target = Race.Rows[FocusIdx].PosUE;
	}
	else
	{
		int32 N = 0;
		for (const FRaceHudRow& R : Race.Rows) if (R.FinishTime < 0.0) { Target += R.PosUE; ++N; }
		if (!N) { for (const FRaceHudRow& R : Race.Rows) Target += R.PosUE; N = Race.Rows.Num(); }
		Target /= N;
	}

	const float A = bHaveCamera ? 1.f - FMath::Exp((ActiveReplay || FocusIdx >= 0 ? -5.0f : -2.5f) * DeltaSeconds) : 1.f;
	CamFwd = FMath::Lerp(CamFwd, Race.TangentUE.GetSafeNormal(), A).GetSafeNormal();
	const FVector Side = FVector::CrossProduct(FVector::UpVector, CamFwd);

	if (CameraMode == ERaceCameraMode::Free)
	{
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
		{
			const float Speed = 500.f * DeltaSeconds;
			const FVector FwdXY = FVector(CamFwd.X, CamFwd.Y, 0.0).GetSafeNormal();
			const FVector SideXY = FVector::CrossProduct(FVector::UpVector, FwdXY);
			if (PC->IsInputKeyDown(EKeys::W) || PC->IsInputKeyDown(EKeys::Up)) FreeCamPos += FwdXY * Speed;
			if (PC->IsInputKeyDown(EKeys::S) || PC->IsInputKeyDown(EKeys::Down)) FreeCamPos -= FwdXY * Speed;
			if (PC->IsInputKeyDown(EKeys::D) || PC->IsInputKeyDown(EKeys::Right)) FreeCamPos += SideXY * Speed;
			if (PC->IsInputKeyDown(EKeys::A) || PC->IsInputKeyDown(EKeys::Left)) FreeCamPos -= SideXY * Speed;
		}
		CamPos = FreeCamPos;
		bHaveCamera = true;
		if (Camera) Camera->SetActorLocationAndRotation(CamPos, (Target - CamPos).Rotation());
		return;
	}

	FVector Want;
	if (CameraMode == ERaceCameraMode::Orbit || ActiveReplay)
	{
		OrbitAngleRad += DeltaSeconds * (ActiveReplay ? 0.35f : 0.55f);
		const double Radius = (ActiveReplay ? 3.2 : Chase.X) * 100.0;
		Want = Target + FVector(FMath::Cos(OrbitAngleRad) * Radius, FMath::Sin(OrbitAngleRad) * Radius, (ActiveReplay ? 1.8 : Chase.Z) * 100.0);
	}
	else if (CameraMode == ERaceCameraMode::Follow || FocusIdx >= 0)
	{
		Want = Target - CamFwd * (Chase.X * 0.72 * 100.0) + FVector::UpVector * (Chase.Z * 0.85 * 100.0);
	}
	else
	{
		Want = Target - CamFwd * Chase.X * 100.0 + Side * Chase.Y * 100.0 + FVector::UpVector * Chase.Z * 100.0;
	}

	CamPos = bHaveCamera ? FMath::Lerp(CamPos, Want, A) : Want;
	bHaveCamera = true;
	if (Camera)
	{
		const FVector Look = Target + FVector::UpVector * LookHeight * 100.0;
		Camera->SetActorLocationAndRotation(CamPos, (Look - CamPos).Rotation());
	}
}

ERaceCameraMode ARaceDirector::CycleCameraMode()
{
	const int32 Next = (static_cast<int32>(CameraMode) + 1) % 4;
	SetCameraMode(static_cast<ERaceCameraMode>(Next));
	return CameraMode;
}

void ARaceDirector::SetCameraMode(ERaceCameraMode InMode)
{
	if (CameraMode == InMode) return;
	CameraMode = InMode;
	if (InMode == ERaceCameraMode::Free)
	{
		FreeCamPos = bHaveCamera ? CamPos : (Camera ? Camera->GetActorLocation() : FVector::ZeroVector);
	}
}
