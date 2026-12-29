#pragma once

// Low-latency procedural & reactive audio engine (USynthComponent) driven by ue_metasounds_preset.json.
// Zero disk WAV dependencies, zero heap allocations inside OnGenerateAudio().
// Layers:
//   1. Hann-windowed Physics Grain Player (pitch from MeanJointVel, gain from TorqueStress)
//   2. Footstep impact synthesizer (surface-switched thud/brush/knock triggered by FootImpulseN > threshold)
//   3. Animal vocalizations: Go2 3-band formant barks/panting/stumble yelps + Worm3 FM chirps
//   4. Filtered crowd swell & broadcast cues (countdown tones, yellow-flag chime)

#include "CoreMinimal.h"
#include <atomic>
#include "Components/SynthComponent.h"
#include "RaceUnitePresets.h"
#include "RaceProceduralAudio.generated.h"

struct FRaceAudioTelemetry
{
	float MeanJointVel = 0.f;
	float TorqueStress = 0.f;
	float FootImpulseN = 0.f;
	float InstabilityScore = 0.f;
	float LeaderSpeed = 0.f;
	float ProgressRatio = 0.f;
	bool bRacing = false;
	bool bYellow = false;
	bool bRecovering = false;
	bool bCloseBattle = false;
	bool bSlowMo = false;
	bool bFinished = false;
	int32 CountdownInt = 0;
	int32 EventCount = 0;
	int32 SurfaceType = 0; // 0=track, 1=turf, 2=curb
};

UCLASS(ClassGroup = (PoRace), meta = (BlueprintSpawnableComponent))
class PORACEUNREAL_API URaceProceduralAudioComponent : public USynthComponent
{
	GENERATED_BODY()

public:
	URaceProceduralAudioComponent(const FObjectInitializer& ObjectInitializer);

	void ConfigurePreset(const FRaceMetaSoundsPreset& InPreset);
	void PushTelemetry(const FRaceAudioTelemetry& InTelemetry);
	void TriggerBark(float Intensity = 0.8f);
	void TriggerYelp(float Intensity = 0.9f);
	void TriggerChirp();
	void TriggerCue(int32 CueType); // 0=countdown tick, 1=GO, 2=yellow, 3=finish
	void SetMuted(bool bInMuted) { bMuted.store(bInMuted, std::memory_order_relaxed); }
	bool IsMuted() const { return bMuted.load(std::memory_order_relaxed); }
	void SetMasterGain(float Gain) { MasterGain.store(FMath::Clamp(Gain, 0.f, 1.f), std::memory_order_relaxed); }
	float GetMasterGain() const { return MasterGain.load(std::memory_order_relaxed); }

protected:
	virtual bool Init(int32& SampleRate) override;
	virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override;

private:
	FRaceMetaSoundsPreset Preset;
	float SR = 48000.f;

	// Lock-free atomic state written by game thread, read by audio render thread.
	std::atomic<bool> bMuted{ false };
	std::atomic<float> MasterGain{ 0.55f };
	std::atomic<float> AtomicJointVel{ 0.f };
	std::atomic<float> AtomicTorque{ 0.f };
	std::atomic<float> AtomicFootImpulse{ 0.f };
	std::atomic<float> AtomicSpeed{ 0.f };
	std::atomic<float> AtomicCrowdTarget{ 0.08f };
	std::atomic<int32> AtomicSurface{ 0 };
	std::atomic<bool> AtomicRacing{ false };
	std::atomic<uint32> PendingBark{ 0 };
	std::atomic<uint32> PendingYelp{ 0 };
	std::atomic<uint32> PendingChirp{ 0 };
	std::atomic<int32> PendingCue{ -1 };

	// Audio-thread DSP state (zero allocations).
	uint32 RngState = 0x9E3779B9u;
	float GrainPhase = 0.f;
	float GrainTriggerPhase = 0.f;
	float GrainEnv = 0.f;
	float FootEnv = 0.f;
	float FootPhase = 0.f;
	float LastFootTrigger = 0.f;
	float VocalEnv = 0.f;
	float VocalPhase = 0.f;
	float VocalFreq = 260.f;
	float VocalPitchSlide = 0.f;
	float ChirpEnv = 0.f;
	float ChirpPhase = 0.f;
	float CueEnv = 0.f;
	float CuePhase = 0.f;
	float CueFreq = 440.f;
	float CrowdEnv = 0.f;
	float CrowdLP = 0.f;
	float FormantState = 0.f;
	float PantPhase = 0.f;

	int32 PrevCountdown = 0;
	int32 PrevEventCount = 0;
	bool bPrevYellow = false;
	bool bPrevRecovering = false;
	bool bPrevSlowMo = false;
	bool bPrevFinished = false;

	inline float NextNoise()
	{
		RngState ^= RngState << 13;
		RngState ^= RngState >> 17;
		RngState ^= RngState << 5;
		return (static_cast<float>(RngState & 0xFFFFu) / 32768.f) - 1.f;
	}
};
