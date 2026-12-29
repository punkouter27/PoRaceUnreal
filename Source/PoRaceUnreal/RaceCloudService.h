#pragma once

// Azure-first cloud AI service client for PoRaceUnreal:
//   1. Event-gated Race Commentary (Azure OpenAI gpt-4o-mini -> Google Gemini Flash fallback -> local template)
//   2. Post-race Telemetry & Steward's Report (Azure App Insights -> local summary)
//   3. Live Weather Lighting Profile (Azure Maps Weather -> Open-Meteo -> golden-hour preset)
// Strictly disabled under -RaceTest so regression runs never make HTTP calls or stall.

#include "CoreMinimal.h"
#include "RaceVisualFX.h"

DECLARE_DELEGATE_OneParam(FOnRaceCommentaryReady, const FString& /*Caption*/);
DECLARE_DELEGATE_OneParam(FOnRaceWeatherReady, const FRaceWeatherState& /*Weather*/);

class PORACEUNREAL_API FRaceCloudService
{
public:
	FRaceCloudService();

	void ConfigureBaseUrl(const FString& InBaseUrl);
	void SetEnabled(bool bInEnabled) { bEnabled = bInEnabled; }
	bool IsEnabled() const { return bEnabled; }
	void ResetRaceBudget();

	/** Event-gated, cost-capped (max 12 calls/race) commentary request with SHA-like cache and instant local fallback. */
	void RequestCommentary(const FString& EventType, const FString& Actor, const FString& Context, FOnRaceCommentaryReady OnDone);
	/** Batched post-race telemetry + Steward's Report submission. */
	void SubmitPostRaceTelemetry(const FString& TrackId, uint64 Seed, const FString& ResultLine, const FString& AuditLine, float AvgInferMs, int32 NanInfCount, FOnRaceCommentaryReady OnReport);
	/** Optional live weather fetch for visual sky/fog/wetness (never alters MuJoCo physics). */
	void FetchWeather(FOnRaceWeatherReady OnDone);

	static FString LocalFallbackCommentary(const FString& EventType, const FString& Actor, const FString& Context);

private:
	bool bEnabled = true;
	FString BaseUrl;
	int32 CommentaryCallsUsed = 0;
	static constexpr int32 MaxCommentaryCallsPerRace = 12;
	TMap<FString, FString> CaptionCache;
};
