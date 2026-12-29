#include "RaceUnitePresets.h"

#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "RaceNames.h"

namespace
{
	void SetCVarInt(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Var->Set(Value, ECVF_SetByCode);
		}
	}

	TSharedPtr<FJsonObject> ReadPreset(const FString& BrainDir, const TCHAR* FileName)
	{
		const FString Full = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), BrainDir, FileName));
		return Race::ReadJson(Full);
	}
}

FRaceRenderingPreset RaceUnitePresets::LoadRenderingPreset(const FString& BrainDir)
{
	FRaceRenderingPreset P;
	const TSharedPtr<FJsonObject> Root = ReadPreset(BrainDir, TEXT("ue_rendering_preset.json"));
	if (!Root) return P;
	P.bLoaded = true;

	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (Root->TryGetObjectField(TEXT("lumen_lite"), Obj) && Obj && (*Obj).IsValid())
	{
		(*Obj)->TryGetNumberField(TEXT("r.DynamicGlobalIlluminationMethod"), P.DynamicGIMethod);
		(*Obj)->TryGetNumberField(TEXT("r.Lumen.HardwareRayTracing"), P.LumenHardwareRT);
		(*Obj)->TryGetNumberField(TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"), P.LumenScreenTraces);
		(*Obj)->TryGetNumberField(TEXT("r.Lumen.DiffuseIndirect.Allow"), P.LumenDiffuse);
		(*Obj)->TryGetNumberField(TEXT("r.Lumen.Reflections.Allow"), P.LumenReflections);
	}
	if (Root->TryGetObjectField(TEXT("megalights"), Obj) && Obj && (*Obj).IsValid())
	{
		(*Obj)->TryGetNumberField(TEXT("r.MegaLights.Enable"), P.MegaLightsEnable);
		(*Obj)->TryGetNumberField(TEXT("r.MegaLights.MaxLightsPerPixel"), P.MegaLightsMaxLightsPerPixel);
	}
	if (Root->TryGetObjectField(TEXT("material_instance"), Obj) && Obj && (*Obj).IsValid())
	{
		double Tmp = 0.0;
		if ((*Obj)->TryGetNumberField(TEXT("roughness_scalar"), Tmp)) P.RoughnessScalar = static_cast<float>(Tmp);
		if ((*Obj)->TryGetNumberField(TEXT("metallic_scalar"), Tmp)) P.MetallicScalar = static_cast<float>(Tmp);
		if ((*Obj)->TryGetNumberField(TEXT("contact_ao_intensity"), Tmp)) P.ContactAOIntensity = static_cast<float>(Tmp);
		FString Param;
		if ((*Obj)->TryGetStringField(TEXT("emissive_stress_param"), Param) && !Param.IsEmpty()) P.EmissiveStressParam = FName(*Param);
	}
	return P;
}

FRaceMetaSoundsPreset RaceUnitePresets::LoadMetaSoundsPreset(const FString& BrainDir)
{
	FRaceMetaSoundsPreset P;
	const TSharedPtr<FJsonObject> Root = ReadPreset(BrainDir, TEXT("ue_metasounds_preset.json"));
	if (!Root) return P;
	P.bLoaded = true;

	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (Root->TryGetObjectField(TEXT("grain_player"), Obj) && Obj && (*Obj).IsValid())
	{
		double Tmp = 0.0;
		if ((*Obj)->TryGetNumberField(TEXT("base_pitch_hz"), Tmp)) P.BasePitchHz = static_cast<float>(Tmp);
		if ((*Obj)->TryGetNumberField(TEXT("grain_rate_hz"), Tmp)) P.GrainRateHz = static_cast<float>(Tmp);
		if ((*Obj)->TryGetNumberField(TEXT("grain_duration_ms"), Tmp)) P.GrainDurationMs = static_cast<float>(Tmp);
		const TSharedPtr<FJsonObject>* Sub = nullptr;
		if ((*Obj)->TryGetObjectField(TEXT("pitch_from_mean_joint_vel"), Sub) && Sub && (*Sub).IsValid())
		{
			if ((*Sub)->TryGetNumberField(TEXT("min_rad_s"), Tmp)) P.MinJointVelRadS = static_cast<float>(Tmp);
			if ((*Sub)->TryGetNumberField(TEXT("max_rad_s"), Tmp)) P.MaxJointVelRadS = static_cast<float>(Tmp);
			if ((*Sub)->TryGetNumberField(TEXT("semitone_span"), Tmp)) P.SemitoneSpan = static_cast<float>(Tmp);
		}
		if ((*Obj)->TryGetObjectField(TEXT("gain_from_torque_ratio"), Sub) && Sub && (*Sub).IsValid())
		{
			if ((*Sub)->TryGetNumberField(TEXT("threshold"), Tmp)) P.TorqueGainThreshold = static_cast<float>(Tmp);
			if ((*Sub)->TryGetNumberField(TEXT("max_db"), Tmp)) P.MaxGainDb = static_cast<float>(Tmp);
		}
	}
	if (Root->TryGetObjectField(TEXT("footsteps"), Obj) && Obj && (*Obj).IsValid())
	{
		double Tmp = 0.0;
		if ((*Obj)->TryGetNumberField(TEXT("impact_impulse_threshold_n"), Tmp)) P.FootstepImpulseThresholdN = static_cast<float>(Tmp);
		const TSharedPtr<FJsonObject>* Sub = nullptr;
		if ((*Obj)->TryGetObjectField(TEXT("spatialization"), Sub) && Sub && (*Sub).IsValid())
		{
			(*Sub)->TryGetBoolField(TEXT("hrtf"), P.bHrtf);
			if ((*Sub)->TryGetNumberField(TEXT("attenuation_radius_m"), Tmp)) P.AttenuationRadiusM = static_cast<float>(Tmp);
		}
	}
	return P;
}

FRacePcgArenaPreset RaceUnitePresets::LoadPcgArenaPreset(const FString& BrainDir)
{
	FRacePcgArenaPreset P;
	const TSharedPtr<FJsonObject> Root = ReadPreset(BrainDir, TEXT("ue_pcg_arena.json"));
	if (!Root) return P;
	P.bLoaded = true;
	Root->TryGetNumberField(TEXT("seed"), P.Seed);
	Root->TryGetStringField(TEXT("lighting_profile"), P.LightingProfile);
	const TSharedPtr<FJsonObject>* Bounds = nullptr;
	if (Root->TryGetObjectField(TEXT("bounds_m"), Bounds) && Bounds && (*Bounds).IsValid())
	{
		double Tmp = 0.0;
		if ((*Bounds)->TryGetNumberField(TEXT("half_x"), Tmp)) P.HalfX = static_cast<float>(Tmp);
		if ((*Bounds)->TryGetNumberField(TEXT("half_y"), Tmp)) P.HalfY = static_cast<float>(Tmp);
		if ((*Bounds)->TryGetNumberField(TEXT("max_z"), Tmp)) P.MaxZ = static_cast<float>(Tmp);
	}
	const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
	if (Root->TryGetArrayField(TEXT("pcg_nodes"), Nodes) && Nodes)
	{
		for (const TSharedPtr<FJsonValue>& V : *Nodes)
		{
			const TSharedPtr<FJsonObject> N = V->AsObject();
			if (!N.IsValid()) continue;
			FString Type;
			if (N->TryGetStringField(TEXT("type"), Type) && Type == TEXT("SurfaceSampler"))
			{
				double Tmp = 0.0;
				if (N->TryGetNumberField(TEXT("points_per_m2"), Tmp)) P.PointsPerM2 = static_cast<float>(Tmp);
			}
		}
	}
	return P;
}

void RaceUnitePresets::ApplyRenderingCVars(const FRaceRenderingPreset& Preset, bool bHighQuality)
{
	if (!Preset.bLoaded) return;
	SetCVarInt(TEXT("r.DynamicGlobalIlluminationMethod"), Preset.DynamicGIMethod);
	SetCVarInt(TEXT("r.Lumen.HardwareRayTracing"), Preset.LumenHardwareRT);
	SetCVarInt(TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"), Preset.LumenScreenTraces);
	SetCVarInt(TEXT("r.Lumen.DiffuseIndirect.Allow"), bHighQuality ? Preset.LumenDiffuse : 0);
	SetCVarInt(TEXT("r.Lumen.Reflections.Allow"), bHighQuality ? Preset.LumenReflections : 0);
	SetCVarInt(TEXT("r.MegaLights.Enable"), bHighQuality ? Preset.MegaLightsEnable : 0);
	SetCVarInt(TEXT("r.MegaLights.MaxLightsPerPixel"), Preset.MegaLightsMaxLightsPerPixel);
	UE_LOG(LogRace, Display, TEXT("[Presets] applied Lumen Lite + MegaLights (HQ=%d, MaxLights=%d)"),
		bHighQuality ? 1 : 0, Preset.MegaLightsMaxLightsPerPixel);
}
