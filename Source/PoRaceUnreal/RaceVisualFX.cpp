#include "RaceVisualFX.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "ProceduralMeshComponent.h"
#include "RaceNames.h"
#include <cmath>

URaceVisualFXComponent::URaceVisualFXComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	DustPool.SetNum(MaxDust);
	SparkPool.SetNum(MaxSparks);
	ConfettiPool.SetNum(MaxConfetti);
	ScuffTransforms.Reserve(MaxScuffs);
}

void URaceVisualFXComponent::BeginPlay()
{
	Super::BeginPlay();
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->GetRootComponent())
	{
		if (Owner)
		{
			USceneComponent* Root = NewObject<USceneComponent>(Owner, TEXT("FXRoot"));
			Owner->SetRootComponent(Root);
			Root->RegisterComponent();
		}
		else return;
	}

	TelemetryMPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Project/Environments/Stadium/MPC_RaceTelemetry.MPC_RaceTelemetry"));

	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* BaseMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	auto MakeISM = [&](const TCHAR* Name, UStaticMesh* Mesh, const FLinearColor& Color, TObjectPtr<UMaterialInstanceDynamic>& OutMat) -> UInstancedStaticMeshComponent*
	{
		UInstancedStaticMeshComponent* Comp = NewObject<UInstancedStaticMeshComponent>(Owner, Name);
		Comp->SetupAttachment(Owner->GetRootComponent());
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision); // Chaos strictly disabled
		Comp->SetSimulatePhysics(false);
		Comp->SetCastShadow(false);
		if (BaseMat)
		{
			OutMat = UMaterialInstanceDynamic::Create(BaseMat, this);
			OutMat->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, OutMat);
		}
		Comp->RegisterComponent();
		return Comp;
	};

	DustISM = MakeISM(TEXT("FX_DustPlumes"), Sphere, FLinearColor(0.46f, 0.43f, 0.45f, 0.55f), DustMat);
	SparkISM = MakeISM(TEXT("FX_CollisionSparks"), Cube, FLinearColor(1.0f, 0.72f, 0.16f, 1.0f), SparkMat);
	MarkerISM = MakeISM(TEXT("FX_TelemetryMarkers"), Sphere, FLinearColor(0.08f, 0.85f, 1.0f, 0.9f), MarkerMat);
	ScuffISM = MakeISM(TEXT("FX_ScuffDecals"), Cube, FLinearColor(0.07f, 0.06f, 0.07f, 0.7f), ScuffMat);
	ConfettiISM = MakeISM(TEXT("FX_Confetti"), Cube, FLinearColor(1.0f, 0.84f, 0.22f, 1.0f), ConfettiMat);

	RibbonMesh = NewObject<UProceduralMeshComponent>(Owner, TEXT("FX_IntentRibbons"));
	RibbonMesh->SetupAttachment(Owner->GetRootComponent());
	RibbonMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); // Chaos strictly disabled
	RibbonMesh->SetSimulatePhysics(false);
	RibbonMesh->SetCastShadow(false);
	RibbonMesh->bUseComplexAsSimpleCollision = false;
	if (BaseMat)
	{
		RibbonMat = UMaterialInstanceDynamic::Create(BaseMat, this);
		RibbonMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.10f, 0.82f, 1.0f, 0.85f));
		RibbonMesh->SetMaterial(0, RibbonMat);
	}
	RibbonMesh->RegisterComponent();
}

void URaceVisualFXComponent::ApplyWeather(const FRaceWeatherState& Weather)
{
	TrackWetness = FMath::Clamp(Weather.Wetness, 0.f, 1.f);
	UE_LOG(LogRace, Display, TEXT("[VisualFX] weather=%s wetness=%.2f fog=%.4f sun=%.1f deg"),
		*Weather.Condition, TrackWetness, Weather.FogDensity, Weather.SunElevationDeg);
}

void URaceVisualFXComponent::SpawnDust(const FVector& PosUE, const FVector& VelUE, float Scale, float Life)
{
	FParticleSlot& P = DustPool[DustCursor];
	DustCursor = (DustCursor + 1) % MaxDust;
	P.Pos = PosUE;
	P.Vel = VelUE;
	P.Age = 0.f;
	P.Life = Life;
	P.BaseScale = Scale;
	P.bActive = true;
}

void URaceVisualFXComponent::SpawnSparkBurst(const FVector& PosUE, int32 Count)
{
	for (int32 i = 0; i < Count; ++i)
	{
		FParticleSlot& P = SparkPool[SparkCursor];
		SparkCursor = (SparkCursor + 1) % MaxSparks;
		const float Ang = FMath::FRandRange(0.f, UE_TWO_PI);
		const float Spd = FMath::FRandRange(120.f, 360.f);
		P.Pos = PosUE;
		P.Vel = FVector(FMath::Cos(Ang) * Spd, FMath::Sin(Ang) * Spd, FMath::FRandRange(120.f, 280.f));
		P.Age = 0.f;
		P.Life = FMath::FRandRange(0.18f, 0.42f);
		P.BaseScale = 0.045f;
		P.bActive = true;
	}
}

void URaceVisualFXComponent::SpawnConfettiBurst(const FVector& OriginUE, int32 Count)
{
	const int32 N = FMath::Min(Count, MaxConfetti);
	for (int32 i = 0; i < N; ++i)
	{
		FParticleSlot& P = ConfettiPool[ConfettiCursor];
		ConfettiCursor = (ConfettiCursor + 1) % MaxConfetti;
		const float Ang = FMath::FRandRange(0.f, UE_TWO_PI);
		const float Spd = FMath::FRandRange(90.f, 340.f);
		P.Pos = OriginUE + FVector(FMath::FRandRange(-60.f, 60.f), FMath::FRandRange(-60.f, 60.f), FMath::FRandRange(120.f, 260.f));
		P.Vel = FVector(FMath::Cos(Ang) * Spd, FMath::Sin(Ang) * Spd, FMath::FRandRange(160.f, 420.f));
		P.Age = 0.f;
		P.Life = FMath::FRandRange(1.8f, 3.6f);
		P.BaseScale = FMath::FRandRange(0.07f, 0.13f);
		P.bActive = true;
	}
}

void URaceVisualFXComponent::UpdateParticles(float DeltaSeconds)
{
	if (!DustISM || !SparkISM) return;
	DustISM->ClearInstances();
	SparkISM->ClearInstances();
	if (ConfettiISM) ConfettiISM->ClearInstances();
	if (!bShowParticles) return;

	for (FParticleSlot& P : DustPool)
	{
		if (!P.bActive) continue;
		P.Age += DeltaSeconds;
		if (P.Age >= P.Life) { P.bActive = false; continue; }
		P.Pos += P.Vel * DeltaSeconds;
		P.Vel *= FMath::Max(0.f, 1.f - 2.2f * DeltaSeconds);
		P.Pos.Z += 14.f * DeltaSeconds;
		const float U = P.Age / P.Life;
		const float S = P.BaseScale * (0.6f + 1.8f * U) * (1.f - U * 0.6f);
		DustISM->AddInstance(FTransform(FRotator::ZeroRotator, P.Pos, FVector(S, S, S * 0.45f)), true);
	}
	for (FParticleSlot& P : SparkPool)
	{
		if (!P.bActive) continue;
		P.Age += DeltaSeconds;
		if (P.Age >= P.Life) { P.bActive = false; continue; }
		P.Vel.Z -= 981.f * DeltaSeconds;
		P.Pos += P.Vel * DeltaSeconds;
		const float U = P.Age / P.Life;
		const float S = P.BaseScale * (1.f - U);
		SparkISM->AddInstance(FTransform(P.Vel.Rotation(), P.Pos, FVector(S * 2.5f, S * 0.5f, S * 0.5f)), true);
	}
	if (ConfettiISM)
	{
		for (int32 i = 0; i < ConfettiPool.Num(); ++i)
		{
			FParticleSlot& P = ConfettiPool[i];
			if (!P.bActive) continue;
			P.Age += DeltaSeconds;
			if (P.Age >= P.Life || P.Pos.Z < 1.f) { P.bActive = false; continue; }
			P.Vel.Z = FMath::Max(-140.f, P.Vel.Z - 260.f * DeltaSeconds);
			P.Vel.X *= FMath::Max(0.f, 1.f - 1.1f * DeltaSeconds);
			P.Vel.Y *= FMath::Max(0.f, 1.f - 1.1f * DeltaSeconds);
			P.Pos += P.Vel * DeltaSeconds;
			P.Pos.X += std::sin(SimTime * 6.f + i) * 18.f * DeltaSeconds;
			const FRotator Spin(SimTime * 220.f + i * 31.f, SimTime * 180.f + i * 17.f, i * 43.f);
			ConfettiISM->AddInstance(FTransform(Spin, P.Pos, FVector(P.BaseScale, P.BaseScale * 0.55f, 0.01f)), true);
		}
	}
}

void URaceVisualFXComponent::RebuildRibbons(const FRaceHud& Hud)
{
	if (!RibbonMesh) return;
	if (!bShowRibbons || Hud.Phase != ERacePhase::Racing || Hud.Rows.Num() == 0)
	{
		if (LastRibbonVertCount > 0)
		{
			RibbonMesh->ClearAllMeshSections();
			LastRibbonVertCount = 0;
		}
		return;
	}

	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FColor> Colors;
	const int32 Steps = 8;
	const float DtStep = 1.5f / Steps;
	const float HalfW = 7.f;

	for (int32 ri = 0; ri < Hud.Rows.Num(); ++ri)
	{
		const FRaceHudRow& R = Hud.Rows[ri];
		if (R.FinishTime >= 0.0) continue;
		const bool bTactical = R.Intent.Contains(TEXT("PASS")) || R.Intent.Contains(TEXT("AVOID")) || R.Intent.Contains(TEXT("DRAFT")) || R.Intent.Contains(TEXT("BLOCK"));
		const bool bDuel = ri < 2 && Hud.Rows.Num() >= 2 && FMath::Abs(Hud.Rows[0].Distance - Hud.Rows[1].Distance) < 1.6;
		if (!bTactical && !bDuel && R.TorqueStress <= 0.85f) continue;
		FColor Col(26, 210, 255, 220); // cyan slipstream/draft
		if (R.Intent.Contains(TEXT("PASS")) || R.Intent.Contains(TEXT("AVOID"))) Col = FColor(255, 185, 24, 230);
		else if (R.Intent.Contains(TEXT("BLOCK"))) Col = FColor(240, 64, 210, 230);
		else if (R.TorqueStress > 0.85f) Col = FColor(255, 68, 48, 240);

		const float Vx = static_cast<float>(R.TargetCmd.X) * 100.f;
		const float Vy = static_cast<float>(-R.TargetCmd.Y) * 100.f;
		const float Wz = static_cast<float>(-R.TargetCmd.Z);
		float X = static_cast<float>(R.PosUE.X);
		float Y = static_cast<float>(R.PosUE.Y);
		float Yaw = -R.YawRad;
		const int32 BaseVert = Verts.Num();

		for (int32 s = 0; s <= Steps; ++s)
		{
			const FVector Fwd(std::cos(Yaw), std::sin(Yaw), 0.f);
			const FVector Side(-Fwd.Y, Fwd.X, 0.f);
			const float W = HalfW * (1.f - 0.55f * (static_cast<float>(s) / Steps));
			Verts.Add(FVector(X, Y, 2.5f) - Side * W);
			Verts.Add(FVector(X, Y, 2.5f) + Side * W);
			Normals.Add(FVector::UpVector);
			Normals.Add(FVector::UpVector);
			UVs.Add(FVector2D(0.f, static_cast<float>(s) / Steps));
			UVs.Add(FVector2D(1.f, static_cast<float>(s) / Steps));
			Colors.Add(Col);
			Colors.Add(Col);
			if (s < Steps)
			{
				const int32 i0 = BaseVert + s * 2;
				Tris.Append({ i0, i0 + 2, i0 + 1, i0 + 1, i0 + 2, i0 + 3 });
			}
			X += (Fwd.X * Vx - Fwd.Y * Vy) * DtStep;
			Y += (Fwd.Y * Vx + Fwd.X * Vy) * DtStep;
			Yaw += Wz * DtStep;
		}
	}
	if (Verts.Num() > 0 && Verts.Num() == LastRibbonVertCount)
	{
		RibbonMesh->UpdateMeshSection(0, Verts, Normals, UVs, Colors, TArray<FProcMeshTangent>());
	}
	else
	{
		RibbonMesh->CreateMeshSection(0, Verts, Tris, Normals, UVs, Colors, TArray<FProcMeshTangent>(), false);
		LastRibbonVertCount = Verts.Num();
	}
}

void URaceVisualFXComponent::PushMPC(const FRaceHud& Hud)
{
	if (!TelemetryMPC || !GetWorld()) return;
	if (UMaterialParameterCollectionInstance* Inst = GetWorld()->GetParameterCollectionInstance(TelemetryMPC))
	{
		Inst->SetScalarParameterValue(TEXT("RaceTime"), SimTime);
		Inst->SetScalarParameterValue(TEXT("Wetness"), TrackWetness);
		Inst->SetScalarParameterValue(TEXT("YellowFlag"), Hud.bYellow ? 1.f : 0.f);
		Inst->SetScalarParameterValue(TEXT("RippleTime"), SimTime - LastRippleTime);
		Inst->SetVectorParameterValue(TEXT("RipplePos"), FLinearColor(LastRipplePosUE.X, LastRipplePosUE.Y, LastRipplePosUE.Z, 1.f));
		const float MaxStress = Hud.Rows.Num() > 0 ? Hud.Rows[0].TorqueStress : 0.f;
		Inst->SetScalarParameterValue(TEXT("TorqueStressRatio"), MaxStress);
	}
}

void URaceVisualFXComponent::UpdateFX(float DeltaSeconds, const FRaceHud& Hud, const FRaceReplayFrame* ReplayFrame)
{
	SimTime += DeltaSeconds;
	ScuffAccum += DeltaSeconds;

	if (Hud.Bumps > LastBumps && Hud.LastBumpImpulseN > 5.f)
	{
		LastBumps = Hud.Bumps;
		SpawnSparkBurst(Hud.LastBumpPosUE + FVector(0, 0, 20), 10);
	}

	if (MarkerISM)
	{
		MarkerISM->ClearInstances();
		if (ReplayFrame)
		{
			// 0.25x incident replay: draw 3D contact force arrows above impact & featured racer
			const float ArrowH = FMath::Clamp(ReplayFrame->BumpImpulseN * 0.4f, 35.f, 180.f);
			MarkerISM->AddInstance(FTransform(FRotator::ZeroRotator, ReplayFrame->BumpPosUE + FVector(0, 0, ArrowH * 0.5f), FVector(0.18f, 0.18f, ArrowH / 100.f)), true);
			for (const FRaceReplayRacerSample& S : ReplayFrame->Racers)
			{
				MarkerISM->AddInstance(FTransform(FRotator::ZeroRotator, S.CapturePointUE, FVector(0.16f, 0.16f, 0.03f)), true);
			}
		}
		else if (Hud.Rows.Num() > 0)
		{
			for (int32 i = 0; i < Hud.Rows.Num(); ++i)
			{
				const FRaceHudRow& R = Hud.Rows[i];
				// Capture-point ground marker for featured leader
				if (i == 0 && bShowRibbons)
				{
					MarkerISM->AddInstance(FTransform(FRotator::ZeroRotator, R.CapturePointUE, FVector(0.22f, 0.22f, 0.025f)), true);
				}
				// Torque-stress / pre-fall X-Ray rim orb above stressed joints + amber ground balance ring for stumbles
				if (bShowTorqueXRay && (R.TorqueStress > 0.72f || R.InstabilityScore > 0.60f || R.bGettingUp))
				{
					const float Pulse = 0.055f + 0.025f * std::sin(SimTime * 12.f);
					const float Scale = R.bGettingUp ? 0.10f : FMath::Min(0.095f, Pulse + R.TorqueStress * 0.03f);
					MarkerISM->AddInstance(FTransform(FRotator::ZeroRotator, R.PosUE + FVector(0, 0, 72.f), FVector(Scale)), true);
				}
				if (R.State == ERacerState::Stumble || R.bGettingUp)
				{
					const float RingS = 0.36f + 0.08f * std::sin(SimTime * 16.f);
					MarkerISM->AddInstance(FTransform(FRotator::ZeroRotator, FVector(R.PosUE.X, R.PosUE.Y, 2.f), FVector(RingS, RingS, 0.015f)), true);
				}
				// Footstep dust/smoke + fluid puddle ripple injection + scuff decals
				if (Hud.Phase == ERacePhase::Racing && R.FootImpulseN > 35.f)
				{
					LastRipplePosUE = FVector(R.PosUE.X, R.PosUE.Y, 0.f);
					LastRippleTime = SimTime;
					if (R.Speed > 0.45f && R.FootSlipSpeed > 0.8f && FMath::FRand() < 0.20f)
					{
						SpawnDust(FVector(R.PosUE.X, R.PosUE.Y, 2.5f), FVector(FMath::FRandRange(-35.f, 35.f), FMath::FRandRange(-35.f, 35.f), 10.f),
							0.025f + TrackWetness * 0.015f, FMath::FRandRange(0.25f, 0.48f));
					}
					if (ScuffAccum > 0.18f && ScuffISM)
					{
						const FTransform T(FRotator(0.f, -FMath::RadiansToDegrees(R.YawRad), 0.f),
							FVector(R.PosUE.X, R.PosUE.Y, 0.6f), FVector(0.24f, 0.11f, 0.008f));
						if (ScuffTransforms.Num() < MaxScuffs) ScuffTransforms.Add(T);
						else ScuffTransforms[ScuffCursor] = T;
						ScuffCursor = (ScuffCursor + 1) % MaxScuffs;
						ScuffAccum = 0.f;
					}
				}
			}
		}
	}

	if (ScuffISM)
	{
		ScuffISM->ClearInstances();
		for (const FTransform& T : ScuffTransforms) ScuffISM->AddInstance(T, true);
	}

	UpdateParticles(DeltaSeconds);
	RibbonAccum += DeltaSeconds;
	if (RibbonAccum >= 0.05f || Hud.Phase != ERacePhase::Racing)
	{
		RibbonAccum = 0.f;
		RebuildRibbons(Hud);
	}
	PushMPC(Hud);
}
