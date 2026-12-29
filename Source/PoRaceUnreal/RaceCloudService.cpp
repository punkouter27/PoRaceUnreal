#include "RaceCloudService.h"

#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

FRaceCloudService::FRaceCloudService()
{
	// Keep cloud calls strictly off during unattended tests.
	bEnabled = !FParse::Param(FCommandLine::Get(), TEXT("RaceTest"));
	BaseUrl = FPlatformMisc::GetEnvironmentVariable(TEXT("PORACE_API_BASE"));
	if (BaseUrl.IsEmpty()) BaseUrl = TEXT("https://poraceunreal.azurestaticapps.net/api");
}

void FRaceCloudService::ConfigureBaseUrl(const FString& InBaseUrl)
{
	BaseUrl = InBaseUrl;
}

void FRaceCloudService::ResetRaceBudget()
{
	CommentaryCallsUsed = 0;
}

FString FRaceCloudService::LocalFallbackCommentary(const FString& EventType, const FString& Actor, const FString& Context)
{
	if (EventType == TEXT("start")) return TEXT("Lights out! Eight autonomous racers launch off the grid.");
	if (EventType == TEXT("pass")) return FString::Printf(TEXT("%s dives past into clean air!"), *Actor);
	if (EventType == TEXT("battle")) return FString::Printf(TEXT("Wheel-to-wheel battle! %s right on the tail!"), *Actor);
	if (EventType == TEXT("final_stretch")) return FString::Printf(TEXT("Final stretch! %s leads as the stadium roars!"), *Actor);
	if (EventType == TEXT("photo_finish")) return FString::Printf(TEXT("PHOTO FINISH! %s takes it at the line!"), *Actor);
	if (EventType == TEXT("replay")) return TEXT("0.25x Broadcast Replay — look at that move!");
	if (EventType == TEXT("fall")) return FString::Printf(TEXT("Drama! %s tumbles — stand-up recovery engaged!"), *Actor);
	if (EventType == TEXT("yellow")) return TEXT("Yellow flag waved! Field compresses to 80% pace.");
	if (EventType == TEXT("green")) return TEXT("Green flag! Full throttle resumes down the straight.");
	if (EventType == TEXT("finish")) return FString::Printf(TEXT("Checkered flag! %s takes the victory!"), *Actor);
	return FString::Printf(TEXT("%s %s"), *Actor, *Context);
}

void FRaceCloudService::RequestCommentary(const FString& EventType, const FString& Actor, const FString& Context, FOnRaceCommentaryReady OnDone)
{
	const FString Key = EventType + TEXT("|") + Actor;
	if (const FString* Cached = CaptionCache.Find(Key))
	{
		OnDone.ExecuteIfBound(*Cached);
		return;
	}
	if (!bEnabled || CommentaryCallsUsed >= MaxCommentaryCallsPerRace || BaseUrl.IsEmpty())
	{
		const FString Local = LocalFallbackCommentary(EventType, Actor, Context);
		CaptionCache.Add(Key, Local);
		OnDone.ExecuteIfBound(Local);
		return;
	}

	++CommentaryCallsUsed;
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(BaseUrl + TEXT("/commentary"));
	Req->SetVerb(TEXT("POST"));
	Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Req->SetTimeout(4.f);

	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("event"), EventType);
	Body->SetStringField(TEXT("actor"), Actor);
	Body->SetStringField(TEXT("context"), Context);
	FString Payload;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Payload);
	FJsonSerializer::Serialize(Body, Writer);
	Req->SetContentAsString(Payload);

	Req->OnProcessRequestComplete().BindLambda([Key, EventType, Actor, Context, OnDone](FHttpRequestPtr, FHttpResponsePtr Resp, bool bOk)
	{
		if (bOk && Resp.IsValid() && Resp->GetResponseCode() == 200)
		{
			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
			if (FJsonSerializer::Deserialize(Reader, Json) && Json.IsValid())
			{
				FString Caption;
				if (Json->TryGetStringField(TEXT("caption"), Caption) && !Caption.IsEmpty())
				{
					OnDone.ExecuteIfBound(Caption);
					return;
				}
			}
		}
		OnDone.ExecuteIfBound(LocalFallbackCommentary(EventType, Actor, Context));
	});
	Req->ProcessRequest();
}

void FRaceCloudService::SubmitPostRaceTelemetry(const FString& TrackId, uint64 Seed, const FString& ResultLine, const FString& AuditLine, float AvgInferMs, int32 NanInfCount, FOnRaceCommentaryReady OnReport)
{
	if (!bEnabled || BaseUrl.IsEmpty())
	{
		OnReport.ExecuteIfBound(FString::Printf(TEXT("Local Steward: %s | Infer %.2f ms | NaN=%d"), *TrackId, AvgInferMs, NanInfCount));
		return;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(BaseUrl + TEXT("/telemetry"));
	Req->SetVerb(TEXT("POST"));
	Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Req->SetTimeout(5.f);

	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("trackId"), TrackId);
	Body->SetNumberField(TEXT("seed"), static_cast<double>(Seed));
	Body->SetStringField(TEXT("result"), ResultLine);
	Body->SetStringField(TEXT("contactAudit"), AuditLine);
	Body->SetNumberField(TEXT("avgInferMs"), AvgInferMs);
	Body->SetNumberField(TEXT("nanInfCount"), NanInfCount);
	FString Payload;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Payload);
	FJsonSerializer::Serialize(Body, Writer);
	Req->SetContentAsString(Payload);

	Req->OnProcessRequestComplete().BindLambda([TrackId, AvgInferMs, NanInfCount, OnReport](FHttpRequestPtr, FHttpResponsePtr Resp, bool bOk)
	{
		if (bOk && Resp.IsValid() && Resp->GetResponseCode() == 200)
		{
			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
			if (FJsonSerializer::Deserialize(Reader, Json) && Json.IsValid())
			{
				FString Report;
				if (Json->TryGetStringField(TEXT("report"), Report) && !Report.IsEmpty())
				{
					OnReport.ExecuteIfBound(Report);
					return;
				}
			}
		}
		OnReport.ExecuteIfBound(FString::Printf(TEXT("Steward: %s complete (infer %.2f ms, NaN=%d)."), *TrackId, AvgInferMs, NanInfCount));
	});
	Req->ProcessRequest();
}

void FRaceCloudService::FetchWeather(FOnRaceWeatherReady OnDone)
{
	if (!bEnabled || BaseUrl.IsEmpty())
	{
		OnDone.ExecuteIfBound(FRaceWeatherState{});
		return;
	}
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(BaseUrl + TEXT("/weather"));
	Req->SetVerb(TEXT("GET"));
	Req->SetTimeout(4.f);
	Req->OnProcessRequestComplete().BindLambda([OnDone](FHttpRequestPtr, FHttpResponsePtr Resp, bool bOk)
	{
		FRaceWeatherState W;
		if (bOk && Resp.IsValid() && Resp->GetResponseCode() == 200)
		{
			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
			if (FJsonSerializer::Deserialize(Reader, Json) && Json.IsValid())
			{
				Json->TryGetStringField(TEXT("condition"), W.Condition);
				double Tmp = 0.0;
				if (Json->TryGetNumberField(TEXT("wetness"), Tmp)) W.Wetness = static_cast<float>(Tmp);
				if (Json->TryGetNumberField(TEXT("fogDensity"), Tmp)) W.FogDensity = static_cast<float>(Tmp);
				if (Json->TryGetNumberField(TEXT("sunElevation"), Tmp)) W.SunElevationDeg = static_cast<float>(Tmp);
			}
		}
		OnDone.ExecuteIfBound(W);
	});
	Req->ProcessRequest();
}
