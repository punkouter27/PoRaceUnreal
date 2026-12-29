#pragma once

// Zero-allocation 6-second circular ring buffer for broadcast slow-motion incident replays (0.25x)
// and 3D contact-force arrow inspection. Runs purely on the game thread from published FRaceHud snapshots.

#include "CoreMinimal.h"

struct FRaceReplayRacerSample
{
	FVector PosUE = FVector::ZeroVector;
	FVector CapturePointUE = FVector::ZeroVector;
	FLinearColor Color = FLinearColor::White;
	float TorqueStress = 0.f;
	float InstabilityScore = 0.f;
	float FootImpulseN = 0.f;
	bool bRecovering = false;
};

struct FRaceReplayFrame
{
	double RaceTime = 0.0;
	FVector BumpPosUE = FVector::ZeroVector;
	float BumpImpulseN = 0.f;
	float PeakInstability = 0.f;
	int32 FocusRacerIdx = 0;
	TArray<FRaceReplayRacerSample> Racers;
};

class FRaceReplayBuffer
{
public:
	static constexpr int32 MaxFrames = 180; // ~6 s at 30 Hz capture rate

	FRaceReplayBuffer()
	{
		Frames.SetNum(MaxFrames);
	}

	void Reset()
	{
		WriteIdx = 0;
		Count = 0;
		bPlayingReplay = false;
		ReplayCursor = 0.0;
	}

	void Record(const FRaceReplayFrame& Frame)
	{
		if (bPlayingReplay) return;
		Frames[WriteIdx] = Frame;
		WriteIdx = (WriteIdx + 1) % MaxFrames;
		Count = FMath::Min(Count + 1, MaxFrames);
	}

	void TriggerReplay(double DurationS = 4.0)
	{
		if (Count < 15) return;
		bPlayingReplay = true;
		ReplayStartCount = Count;
		ReplayStartWrite = WriteIdx;
		ReplayCursor = FMath::Max(0.0, static_cast<double>(Count) - DurationS * 30.0);
	}

	void StopReplay()
	{
		bPlayingReplay = false;
	}

	bool IsPlaying() const { return bPlayingReplay; }

	/** Advance replay at 0.25x real time and return current frame pointer (nullptr when finished). */
	const FRaceReplayFrame* AdvanceReplay(float DeltaSeconds)
	{
		if (!bPlayingReplay || ReplayStartCount == 0) return nullptr;
		ReplayCursor += static_cast<double>(DeltaSeconds) * 30.0 * 0.25;
		if (ReplayCursor >= static_cast<double>(ReplayStartCount - 1))
		{
			bPlayingReplay = false;
			return nullptr;
		}
		const int32 Offset = FMath::Clamp(FMath::FloorToInt(ReplayCursor), 0, ReplayStartCount - 1);
		const int32 OldestIdx = (ReplayStartWrite - ReplayStartCount + MaxFrames) % MaxFrames;
		const int32 Slot = (OldestIdx + Offset) % MaxFrames;
		return &Frames[Slot];
	}

private:
	TArray<FRaceReplayFrame> Frames;
	int32 WriteIdx = 0;
	int32 Count = 0;
	bool bPlayingReplay = false;
	int32 ReplayStartCount = 0;
	int32 ReplayStartWrite = 0;
	double ReplayCursor = 0.0;
};
