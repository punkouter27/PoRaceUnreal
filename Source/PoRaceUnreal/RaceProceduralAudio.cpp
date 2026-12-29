#include "RaceProceduralAudio.h"

#include <cmath>

URaceProceduralAudioComponent::URaceProceduralAudioComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bAutoActivate = true;
}

bool URaceProceduralAudioComponent::Init(int32& SampleRate)
{
	NumChannels = 2;
	SR = static_cast<float>(FMath::Max(SampleRate, 16000));
	return true;
}

void URaceProceduralAudioComponent::ConfigurePreset(const FRaceMetaSoundsPreset& InPreset)
{
	Preset = InPreset;
}

void URaceProceduralAudioComponent::TriggerBark(float Intensity)
{
	(void)Intensity;
	PendingBark.fetch_add(1, std::memory_order_relaxed);
}

void URaceProceduralAudioComponent::TriggerYelp(float Intensity)
{
	(void)Intensity;
	PendingYelp.fetch_add(1, std::memory_order_relaxed);
}

void URaceProceduralAudioComponent::TriggerChirp()
{
	PendingChirp.fetch_add(1, std::memory_order_relaxed);
}

void URaceProceduralAudioComponent::TriggerCue(int32 CueType)
{
	PendingCue.store(CueType, std::memory_order_relaxed);
}

void URaceProceduralAudioComponent::PushTelemetry(const FRaceAudioTelemetry& InTelemetry)
{
	AtomicJointVel.store(InTelemetry.MeanJointVel, std::memory_order_relaxed);
	AtomicTorque.store(InTelemetry.TorqueStress, std::memory_order_relaxed);
	AtomicFootImpulse.store(InTelemetry.FootImpulseN, std::memory_order_relaxed);
	AtomicSpeed.store(InTelemetry.LeaderSpeed, std::memory_order_relaxed);
	AtomicSurface.store(InTelemetry.SurfaceType, std::memory_order_relaxed);
	AtomicRacing.store(InTelemetry.bRacing, std::memory_order_relaxed);

	const float CrowdBase = InTelemetry.bRacing ? 0.10f + InTelemetry.LeaderSpeed * 0.08f : 0.05f;
	const float FinishSwell = InTelemetry.bRacing && InTelemetry.ProgressRatio > 0.78f ? (InTelemetry.ProgressRatio - 0.78f) * 1.1f : 0.f;
	const float Crowd = FMath::Clamp(
		CrowdBase + FinishSwell + (InTelemetry.bYellow ? 0.12f : 0.f) + (InTelemetry.bCloseBattle ? 0.18f : 0.f) + (InTelemetry.bFinished ? 0.32f : 0.f),
		0.04f, 0.65f);
	AtomicCrowdTarget.store(Crowd, std::memory_order_relaxed);

	if (InTelemetry.CountdownInt > 0 && InTelemetry.CountdownInt != PrevCountdown)
	{
		// F1 rising countdown beep (higher pitch closer to lights out)
		TriggerCue(10 + FMath::Clamp(5 - InTelemetry.CountdownInt, 0, 5));
	}
	else if (PrevCountdown >= 1 && InTelemetry.CountdownInt == 0 && InTelemetry.bRacing)
	{
		TriggerCue(1);
		TriggerBark(1.f);
	}
	PrevCountdown = InTelemetry.CountdownInt;

	if (InTelemetry.bSlowMo && !bPrevSlowMo) TriggerCue(4);
	bPrevSlowMo = InTelemetry.bSlowMo;

	if (InTelemetry.bFinished && !bPrevFinished)
	{
		TriggerCue(3);
		TriggerBark(1.f);
		TriggerChirp();
	}
	bPrevFinished = InTelemetry.bFinished;

	if (InTelemetry.bYellow && !bPrevYellow)
	{
		TriggerCue(2);
		TriggerChirp();
	}
	bPrevYellow = InTelemetry.bYellow;

	if (InTelemetry.bRecovering && !bPrevRecovering)
	{
		TriggerYelp(0.9f);
	}
	bPrevRecovering = InTelemetry.bRecovering;

	if (InTelemetry.EventCount > PrevEventCount)
	{
		TriggerChirp();
		TriggerBark(0.6f);
	}
	PrevEventCount = InTelemetry.EventCount;
}

int32 URaceProceduralAudioComponent::OnGenerateAudio(float* OutAudio, int32 NumSamples)
{
	const bool bIsMuted = bMuted.load(std::memory_order_relaxed);
	const float Gain = bIsMuted ? 0.f : MasterGain.load(std::memory_order_relaxed);
	if (Gain <= 1e-4f)
	{
		FMemory::Memzero(OutAudio, sizeof(float) * NumSamples);
		return NumSamples;
	}

	const float JointVel = AtomicJointVel.load(std::memory_order_relaxed);
	const float Torque = AtomicTorque.load(std::memory_order_relaxed);
	const float FootN = AtomicFootImpulse.load(std::memory_order_relaxed);
	const float Speed = AtomicSpeed.load(std::memory_order_relaxed);
	const float CrowdTarget = AtomicCrowdTarget.load(std::memory_order_relaxed);
	const int32 Surface = AtomicSurface.load(std::memory_order_relaxed);
	const bool bIsRacing = AtomicRacing.load(std::memory_order_relaxed);

	// Consume one-shot triggers.
	if (PendingBark.exchange(0, std::memory_order_relaxed) > 0)
	{
		VocalEnv = 0.85f;
		VocalFreq = 320.f;
		VocalPitchSlide = -110.f;
	}
	if (PendingYelp.exchange(0, std::memory_order_relaxed) > 0)
	{
		VocalEnv = 0.95f;
		VocalFreq = 760.f;
		VocalPitchSlide = -460.f;
	}
	if (PendingChirp.exchange(0, std::memory_order_relaxed) > 0)
	{
		ChirpEnv = 0.70f;
	}
	const int32 Cue = PendingCue.exchange(-1, std::memory_order_relaxed);
	if (Cue >= 0)
	{
		CueEnv = (Cue == 1 || Cue == 3) ? 0.95f : (Cue == 4) ? 0.78f : 0.75f;
		if (Cue >= 10) CueFreq = 440.f + (Cue - 10) * 75.f; // F1 rising pitch ticks
		else CueFreq = (Cue == 1) ? 960.f : (Cue == 2) ? 620.f : (Cue == 3) ? 1046.f : (Cue == 4) ? 240.f : 520.f;
	}

	// Trigger footstep impact when crossing threshold.
	if (FootN > Preset.FootstepImpulseThresholdN && LastFootTrigger <= Preset.FootstepImpulseThresholdN)
	{
		FootEnv = FMath::Clamp(FootN / 180.f, 0.25f, 0.95f);
	}
	LastFootTrigger = FootN;

	// Compute grain player parameters from ue_metasounds_preset.json.
	const float VelAlpha = FMath::Clamp((JointVel - Preset.MinJointVelRadS) / FMath::Max(Preset.MaxJointVelRadS - Preset.MinJointVelRadS, 0.1f), 0.f, 1.f);
	const float GrainPitch = Preset.BasePitchHz * std::pow(2.f, (VelAlpha * Preset.SemitoneSpan) / 12.f);
	const float GrainRate = FMath::Max(4.f, Preset.GrainRateHz * (0.6f + 0.8f * VelAlpha));
	const float GrainGain = bIsRacing && Torque > Preset.TorqueGainThreshold
		? FMath::Clamp((Torque - Preset.TorqueGainThreshold) * 0.45f, 0.f, 0.22f)
		: 0.f;

	const float FootBaseFreq = Surface == 2 ? 210.f : Surface == 1 ? 85.f : 125.f;
	const float InvSR = 1.f / SR;
	const int32 Frames = NumSamples / NumChannels;

	for (int32 f = 0; f < Frames; ++f)
	{
		// 1. Physics Grain Player (Hann-windowed servo/stride pulse)
		GrainTriggerPhase += GrainRate * InvSR;
		if (GrainTriggerPhase >= 1.f) { GrainTriggerPhase -= 1.f; GrainEnv = 1.f; }
		GrainPhase += GrainPitch * InvSR;
		if (GrainPhase >= 1.f) GrainPhase -= 1.f;
		const float Hann = 0.5f * (1.f - std::cos(UE_TWO_PI * (1.f - GrainEnv)));
		const float GrainSample = std::sin(UE_TWO_PI * GrainPhase) * Hann * GrainGain;
		GrainEnv = FMath::Max(0.f, GrainEnv - (1000.f / FMath::Max(Preset.GrainDurationMs, 10.f)) * InvSR);

		// 2. Footstep impact burst
		FootPhase += FootBaseFreq * InvSR;
		if (FootPhase >= 1.f) FootPhase -= 1.f;
		const float FootSample = (std::sin(UE_TWO_PI * FootPhase) * 0.65f + NextNoise() * 0.35f) * FootEnv * 0.26f;
		FootEnv *= 0.9965f;

		// 3. Go2 formant bark / yelp + rhythmic exertion panting
		float VocalSample = 0.f;
		if (VocalEnv > 0.002f)
		{
			const float CurFreq = FMath::Max(120.f, VocalFreq + VocalPitchSlide * (1.f - VocalEnv));
			VocalPhase += CurFreq * InvSR;
			if (VocalPhase >= 1.f) VocalPhase -= 1.f;
			const float Raw = std::sin(UE_TWO_PI * VocalPhase) * 0.6f + std::sin(UE_TWO_PI * VocalPhase * 2.1f) * 0.25f + NextNoise() * 0.15f;
			FormantState += 0.18f * (Raw - FormantState);
			VocalSample = FormantState * VocalEnv * 0.34f;
			VocalEnv *= 0.99935f;
		}
		float PantSample = 0.f;
		if (bIsRacing && Speed > 0.6f)
		{
			PantPhase += (2.2f + Speed * 0.8f) * InvSR;
			if (PantPhase >= 1.f) PantPhase -= 1.f;
			const float PantGate = FMath::Max(0.f, std::sin(UE_TWO_PI * PantPhase));
			PantSample = NextNoise() * PantGate * FMath::Clamp(Torque * 0.045f, 0.f, 0.03f);
		}

		// 4. Audience Worm3 FM chirp
		float ChirpSample = 0.f;
		if (ChirpEnv > 0.002f)
		{
			const float Mod = std::sin(UE_TWO_PI * ChirpPhase * 0.18f) * 280.f;
			ChirpPhase += (1180.f + Mod) * InvSR;
			if (ChirpPhase >= 1.f) ChirpPhase -= 1.f;
			ChirpSample = std::sin(UE_TWO_PI * ChirpPhase) * ChirpEnv * 0.11f;
			ChirpEnv *= 0.9991f;
		}

		// 5. Filtered crowd ambience bed
		CrowdEnv += 0.0004f * (CrowdTarget - CrowdEnv);
		CrowdLP += 0.055f * (NextNoise() - CrowdLP);
		const float CrowdSample = CrowdLP * CrowdEnv;

		// 6. Broadcast cue tone
		float CueSample = 0.f;
		if (CueEnv > 0.002f)
		{
			CuePhase += CueFreq * InvSR;
			if (CuePhase >= 1.f) CuePhase -= 1.f;
			CueSample = std::sin(UE_TWO_PI * CuePhase) * CueEnv * 0.22f;
			CueEnv *= 0.9992f;
		}

		const float Mono = FMath::Clamp((GrainSample + FootSample + VocalSample + PantSample + ChirpSample + CrowdSample + CueSample) * Gain, -0.95f, 0.95f);
		const float Pan = 0.12f * std::sin(ChirpPhase * UE_TWO_PI);
		OutAudio[f * NumChannels + 0] = Mono * (1.f - Pan);
		OutAudio[f * NumChannels + 1] = Mono * (1.f + Pan);
	}
	return NumSamples;
}
