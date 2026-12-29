#pragma once

// Loads shipped UNITE UE5 presets (ue_rendering_preset.json, ue_metasounds_preset.json, ue_pcg_arena.json)
// from unite/brains/<brain>/ and applies safe Lumen Lite / MegaLights CVars without touching frozen contracts.

#include "CoreMinimal.h"

struct FRaceRenderingPreset
{
	bool bLoaded = false;
	int32 DynamicGIMethod = 1;
	int32 LumenHardwareRT = 0;
	int32 LumenScreenTraces = 1;
	int32 LumenDiffuse = 1;
	int32 LumenReflections = 1;
	int32 MegaLightsEnable = 1;
	int32 MegaLightsMaxLightsPerPixel = 16;
	float RoughnessScalar = 0.58f;
	float MetallicScalar = 0.05f;
	float ContactAOIntensity = 0.85f;
	FName EmissiveStressParam = TEXT("TorqueStressRatio");
};

struct FRaceMetaSoundsPreset
{
	bool bLoaded = false;
	float BasePitchHz = 95.f;
	float GrainRateHz = 24.f;
	float GrainDurationMs = 42.f;
	float MinJointVelRadS = 0.2f;
	float MaxJointVelRadS = 10.f;
	float SemitoneSpan = 14.f;
	float TorqueGainThreshold = 0.15f;
	float MaxGainDb = -8.f;
	float FootstepImpulseThresholdN = 35.f;
	float AttenuationRadiusM = 18.f;
	bool bHrtf = true;
};

struct FRacePcgArenaPreset
{
	bool bLoaded = false;
	int32 Seed = 20261204;
	float HalfX = 8.f;
	float HalfY = 8.f;
	float MaxZ = 0.02f;
	float PointsPerM2 = 0.5f;
	FString LightingProfile = TEXT("track_stadium");
};

namespace RaceUnitePresets
{
	PORACEUNREAL_API FRaceRenderingPreset LoadRenderingPreset(const FString& BrainDir = TEXT("unite/brains/go2_hold_centre_v1"));
	PORACEUNREAL_API FRaceMetaSoundsPreset LoadMetaSoundsPreset(const FString& BrainDir = TEXT("unite/brains/go2_hold_centre_v1"));
	PORACEUNREAL_API FRacePcgArenaPreset LoadPcgArenaPreset(const FString& BrainDir = TEXT("unite/brains/go2_hold_centre_v1"));
	/** Applies Lumen Lite / MegaLights CVars safely if registered in the current UE build. */
	PORACEUNREAL_API void ApplyRenderingCVars(const FRaceRenderingPreset& Preset, bool bHighQuality = true);
}
