// ARaceHUD: Canvas drawing, the screen flow (menu -> intro -> countdown -> race -> results -> menu) and the
// unattended hooks. The Slate widgets are built in RaceHUDUi.cpp.

#include "RaceHUD.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameViewportClient.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "UnrealClient.h"
#include "HAL/PlatformMemory.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "RaceThirdParty.h"
RACE_MUJOCO_INCLUDES_START
#include "MuJoCo/Core/AMjManager.h"
#include "MuJoCo/Core/MjPhysicsEngine.h"
RACE_MUJOCO_INCLUDES_END
#include "RaceGameInstance.h"
#include "RaceDirector.h"
#include "RaceNames.h"
#include "RaceProbe.h"
#include "RaceRewardConfig.h"
#include "RaceShowcase.h"
#include "Racer.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/SOverlay.h"

ARacePlayerController::ARacePlayerController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	bEnableTouchEvents = true;
}

FString ARaceHUD::BuildStamp()
{
	FString Version;
	GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), Version, GGameIni);
	return FString::Printf(TEXT("v%s %s"), Version.IsEmpty() ? TEXT("0.1.0") : *Version, TEXT(PORACE_BUILD_VERSION));
}

void ARaceHUD::Fail(const FString& What) const
{
	UE_LOG(LogRace, Error, TEXT("[Check] %s FAIL"), *What);
	URacerController::CheckFailures.fetch_add(1);
}

void ARaceHUD::Pass(const FString& What) const
{
	UE_LOG(LogRace, Display, TEXT("[Check] %s OK"), *What);
}

void ARaceHUD::BeginPlay()
{
	Super::BeginPlay();
	const TCHAR* Cmd = FCommandLine::Get();
	bUiTest = FParse::Param(Cmd, TEXT("RaceUiTest"));
	FParse::Value(Cmd, TEXT("AutoStart="), AutoStart);
	FParse::Value(Cmd, TEXT("AutoOk="), AutoOk);
	FParse::Value(Cmd, TEXT("AutoLoops="), AutoLoops);
	if (FParse::Value(Cmd, TEXT("RaceShots="), ShotDir)) ShotDir = FPaths::ConvertRelativePathToFull(ShotDir);
	OpenedAt = FPlatformTime::Seconds();
	Tracks = RaceRegistry::Tracks();
	Roster = RaceRegistry::Racers();
	Controller = URacerController::Find(GetWorld());
	bMenu = !Controller.IsValid();
	if (APlayerController* PC = GetOwningPlayerController())
	{
		PC->SetShowMouseCursor(true);
		PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
	}
	if (bMenu) BuildMenu();
	else BuildRace();
	if (URaceShowcaseSubsystem* Showcase = URaceShowcaseSubsystem::Get(this))
	{
		Showcase->OnDemoModeChanged.AddUObject(this, &ARaceHUD::HandleDemoMode);
		Showcase->OnDemoCamera.AddUObject(this, &ARaceHUD::HandleDemoCamera);
		Showcase->SetRewardNote(TEXT("proxy: leader's distance, m"));
		// a race that demo / attract mode started keeps showing it (any input ends it)
		const URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
		const bool bUrlAttract = GetWorld() && GetWorld()->URL.HasOption(TEXT("Attract"));
		bAttract = bUrlAttract || (GI && GI->bAttract);
		if (!bMenu && (bAttract || (GI && GI->bDemo))) Showcase->StartDemo();
	}
	UE_LOG(LogRace, Log, TEXT("hud: %s, %d tracks (%d built), %d racers (%d ready)"), bMenu ? TEXT("menu") : TEXT("race"),
		Tracks.Num(), Tracks.FilterByPredicate([](const FRaceTrackInfo& T) { return T.bBuilt; }).Num(),
		Roster.Num(), Roster.FilterByPredicate([](const FRaceRacerInfo& R) { return R.bReady; }).Num());
}

void ARaceHUD::EndPlay(const EEndPlayReason::Type Reason)
{
	if (GEngine && GEngine->GameViewport && Ui.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(Ui.ToSharedRef());
	Ui.Reset();
	Super::EndPlay(Reason);
}

FVector2D ARaceHUD::Text(const FString& S, float X, float Y, const FLinearColor& Color, float Size, bool bCentre, bool bRight, FName Group)
{
	const FSlateFontInfo Font(GEngine->GetMediumFont(), FMath::Max(1, FMath::RoundToInt(Size)));
	const FVector2D Extent = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(S, Font) : FVector2D(0.6f * Size * S.Len(), Size);
	if (bCentre) X -= 0.5f * Extent.X;
	if (bRight) X -= Extent.X;
	FCanvasTextItem Shadow(FVector2D(X + 2.f, Y + 2.f), FText::FromString(S), Font, FLinearColor(0.f, 0.f, 0.f, 0.6f));
	Canvas->DrawItem(Shadow);
	FCanvasTextItem Item(FVector2D(X, Y), FText::FromString(S), Font, Color);
	Canvas->DrawItem(Item);
	if (!Group.IsNone())
	{
		const FBox2D B(FVector2D(X, Y), FVector2D(X, Y) + Extent);
		FBox2D* G = Drawn.Find(Group);
		if (G) *G += B; else Drawn.Add(Group, B);
	}
	return Extent;
}

void ARaceHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) return;
	Drawn.Reset();
	const float W = Canvas->ClipX, H = Canvas->ClipY, Pad = 0.025f * FMath::Min(W, H);
	const float S = FMath::Clamp(FMath::Min(W, H) / 720.f, 0.75f, 3.f);	// point sizes follow the short side (1.0 at 720 p)
	const double Now = FPlatformTime::Seconds();
	APlayerController* PC = GetOwningPlayerController();
	// timers count from the first DRAWN frame (the editor binary can take a minute between BeginPlay and its first
	// frame), and the checks wait for Slate to have painted the widgets too
	if (FirstDrawAt < 0.0) FirstDrawAt = Now;
	++Frames;
	// ... and for the screen to keep its size (a window resized after it opened: -ForceRes, a phone rotating)
	const FVector2D CanvasSize(W, H);
	if (!CanvasSize.Equals(LastCanvas, 0.5)) { LastCanvas = CanvasSize; SameSizeFrames = 0; }
	++SameSizeFrames;
	const bool bSettled = Frames > 30 && SameSizeFrames > 30 && Now - FirstDrawAt > 1.5;

	// build stamp, always (the menu draws its own in Slate, above its backdrop)
	if (!bMenu) Text(BuildStamp(), W - Pad, H - Pad - 20.f * S, FLinearColor(1.f, 1.f, 1.f, 0.7f), 12.f * S, false, true, TEXT("BR"));

	if (bMenu)
	{
		if (!ShotDir.IsEmpty() && !bMenuShot && bSettled)	// -RaceShots=<dir>: the menu, once
		{
			bMenuShot = true;
			FVector2D Size(0, 0);
			if (GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(ShotDir, FString::Printf(TEXT("Menu_%.0fx%.0f.png"), Size.X, Size.Y)), true, false);
		}
		if (PC && PC->WasInputKeyJustPressed(EKeys::Enter)) Start();
		if (bUiTest && !bUiChecked && bSettled) { bUiChecked = true; MenuChecks(); }
		if (AutoStart >= 0.0 && bSettled && Now - FirstDrawAt > AutoStart && (!bUiTest || bUiChecked)) { AutoStart = -1.0; UE_LOG(LogRace, Display, TEXT("[Auto] START")); Start(); }
		return;
	}

	if (!Controller.IsValid()) Controller = URacerController::Find(GetWorld());
	if (Controller.IsValid()) Controller->GetHud(Race);
	ReportShowcase();
	if (bDemo)	// attract / demo mode: no HUD; the racers run on their brains, cameras cycle, next Quick Start follows results
	{
		if (Race.Phase == ERacePhase::Finished)
		{
			if (ResultsAt < 0.0) ResultsAt = Now;
			const double Dwell = URaceShowcaseSettings::GetShowcaseConfig()->AttractResultsDwellSeconds;
			if (Now - ResultsAt >= Dwell)
			{
				ResultsAt = -1.0;
				if (bAttract) StartAttractRace(/*bAdvanceTrack=*/true);
				else Rematch();
			}
		}
		return;
	}

	// rates: frames drawn and physics steps per wall second
	if (LastWall > 0.0)
	{
		const double Dt = FMath::Max(Now - LastWall, 1e-4);
		FpsSmooth = FMath::Lerp(FpsSmooth, 1.0 / Dt, 0.05);
		if (LastSteps >= 0 && Race.Steps >= LastSteps) HzSmooth = FMath::Lerp(HzSmooth, (Race.Steps - LastSteps) / Dt, 0.05);
	}
	LastWall = Now;
	LastSteps = Race.Steps;
	// the rates: top centre; on a portrait screen bottom centre (the standings column reaches the middle there)
	const bool bPortrait = H > W;
	const FString RatesLine = FString::Printf(TEXT("%.0f fps  ·  %.0f Hz  ·  Watch"), FpsSmooth, HzSmooth);
	const float RatesY = bPortrait ? H - Pad - 18.f * S : Pad;
	if (Race.Phase != ERacePhase::Finished)
	{
		FCanvasTileItem RatesBg(FVector2D(0.5f * W - 125.f * S, RatesY - 3.f * S), FVector2D(250.f * S, 22.f * S), FLinearColor(0.04f, 0.06f, 0.10f, 0.72f));
		RatesBg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(RatesBg);
		Text(RatesLine, 0.5f * W, RatesY, FLinearColor(0.92f, 0.94f, 0.98f), 13.f * S, true, false, TEXT("TC"));
	}
	if (!Race.bRace) return;

	if (PC)
	{
		if (PC->WasInputKeyJustPressed(EKeys::Escape))
		{
			if (bDrawerOpen) bDrawerOpen = false;
			else TogglePause();
		}
		if (PC->WasInputKeyJustPressed(EKeys::SpaceBar)) TogglePause();
		if (PC->WasInputKeyJustPressed(EKeys::F2) || PC->WasInputKeyJustPressed(EKeys::C))
		{
			if (TActorIterator<ARaceDirector> It(GetWorld()); It) { It->CycleCameraMode(); }
		}
		if (PC->WasInputKeyJustPressed(EKeys::F3)) bTelemetryVisible = !bTelemetryVisible;
		if (PC->WasInputKeyJustPressed(EKeys::M))
		{
			if (TActorIterator<ARaceDirector> It(GetWorld()); It) { It->ToggleAudioMute(); }
		}
		if (PC->WasInputKeyJustPressed(EKeys::R) && Controller.IsValid()) Controller->RequestRestart();
	}

	// GPU-composited RenderTransform/RenderOpacity easing for slide-out drawer & commentary pill
	if (DrawerWidget.IsValid())
	{
		const float Target = bDrawerOpen ? 1.f : 0.f;
		DrawerAnimAlpha = FMath::Lerp(DrawerAnimAlpha, Target, 0.18f);
		const float Inv = 1.f - DrawerAnimAlpha;
		DrawerWidget->SetRenderOpacity(DrawerAnimAlpha);
		DrawerWidget->SetRenderTransform(FSlateRenderTransform(FVector2D(Inv * 28.f, 0.f)));
	}
	if (CaptionWidget.IsValid())
	{
		FString Cap;
		if (TActorIterator<ARaceDirector> It(GetWorld()); It) Cap = It->GetLatestCaption();
		const float Target = !Cap.IsEmpty() && Race.Phase == ERacePhase::Racing ? 1.f : 0.f;
		CaptionAnimAlpha = FMath::Lerp(CaptionAnimAlpha, Target, 0.15f);
		CaptionWidget->SetRenderOpacity(CaptionAnimAlpha);
		CaptionWidget->SetRenderTransform(FSlateRenderTransform(FVector2D(0.f, (1.f - CaptionAnimAlpha) * 10.f)));
	}

	// Hide live standings & telemetry while the full Results Card is displayed so text never collides behind it.
	if (Race.Phase != ERacePhase::Finished)
	{
		if (bTelemetryVisible)	// portrait: one line above the rates, which sit bottom centre there
		{
			const FLinearColor TelColor = Race.NanInfCount > 0 ? FLinearColor(1.f, 0.25f, 0.20f) : FLinearColor(0.32f, 0.84f, 0.62f);
			const float TelY = bPortrait ? H - Pad - 40.f * S : H - Pad - 20.f * S;
			const FString TelStr = FString::Printf(TEXT("UNITE v4  |  Infer %.2f ms  |  Bumps %d  |  NaN/Inf: %d"), Race.AvgInferMs, Race.Bumps, Race.NanInfCount);
			FCanvasTileItem TelBg(FVector2D(Pad - 6.f * S, TelY - 2.f * S), FVector2D(360.f * S, 20.f * S), FLinearColor(0.04f, 0.06f, 0.10f, 0.72f));
			TelBg.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(TelBg);
			Text(TelStr, Pad, TelY, TelColor, 12.f * S, false, false, TEXT("BL"));
		}

		// top left: translucent frosted backing for >= 4.5:1 contrast over bright stadium barriers
		const float RowStep = bPortrait ? 22.f * S : 26.f * S;
		const float FontSz = bPortrait ? 14.f * S : 16.f * S;
		const float BoxW = bPortrait ? 310.f * S : 350.f * S;
		const float BoxH = 44.f * S + RowStep * Race.Rows.Num() + 26.f * S;
		FCanvasTileItem StandBg(FVector2D(Pad - 8.f * S, Pad - 6.f * S), FVector2D(BoxW, BoxH), FLinearColor(0.04f, 0.06f, 0.10f, 0.72f));
		StandBg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(StandBg);

		int32 Lap = 1;
		for (const FRaceHudRow& R : Race.Rows) if (R.FinishTime < 0.0) { Lap = FMath::Min(R.Lap + 1, Race.Laps); break; }
		const FString Title = (Race.Laps > 1 ? FString::Printf(TEXT("%s  ·  Lap %d/%d"), *Race.Track, Lap, Race.Laps) : Race.Track) + (Race.bHandicap ? TEXT("  ·  handicap") : TEXT(""));
		Text(Title, Pad, Pad, FLinearColor::White, 20.f * S, false, false, TEXT("TL"));
		float Y = Pad + 38.f * S;
		for (int32 i = 0; i < Race.Rows.Num(); ++i)
		{
			const FRaceHudRow& R = Race.Rows[i];
			const FString Status = R.FinishTime >= 0.0 ? FString::Printf(TEXT("%.2f s"), R.FinishTime)
				: FString::Printf(TEXT("%.0f m%s"), R.Distance, R.bGettingUp ? TEXT("  RECOVERING") : R.State == ERacerState::Stumble ? TEXT("  stumble")
					: R.Intent.IsEmpty() ? TEXT("") : *(TEXT("  ") + R.Intent));
			Text(FString::Printf(TEXT("%d. %s"), i + 1, *R.Name), Pad, Y, R.Color, FontSz, false, false, TEXT("TL"));
			Text(Status, Pad + (bPortrait ? 162.f : 186.f) * S, Y, FLinearColor(0.92f, 0.92f, 0.92f), FontSz, false, false, TEXT("TL"));
			Y += RowStep;
		}
		Text(FString::Printf(TEXT("%.2f s"), Race.RaceTime), Pad, Y + 6.f * S, FLinearColor(0.92f, 0.92f, 0.92f), 16.f * S, false, false, TEXT("TL"));
	}

	// centre: the racer intro, the countdown, GO (strictly sim-time so GO! never lingers past 1.2 s)
	if (Race.IntroLeft > 0.0) DrawIntro(W, H, S);
	else if (Race.Phase == ERacePhase::Countdown) { Text(FString::FromInt(FMath::Max(1, FMath::CeilToInt(Race.CountdownLeft))), 0.5f * W, 0.26f * H, FLinearColor(1.f, 0.85f, 0.2f), 90.f * S, true, false, TEXT("C")); }
	else if (Race.Phase == ERacePhase::Racing)
	{
		if (Race.RaceTime < 1.2) Text(TEXT("GO!"), 0.5f * W, 0.26f * H, FLinearColor(1.f, 0.85f, 0.2f), 90.f * S, true, false, TEXT("C"));
		// the yellow flag: two or more racers down, everyone else at 80 % pace for up to 5 s
		else if (Race.bYellow) Text(TEXT("YELLOW FLAG  ·  80 % pace"), 0.5f * W, 0.2f * H, FLinearColor(1.f, 0.82f, 0.1f), 30.f * S, true, false, TEXT("C"));
	}

	// the results card (Slate) shows once the race is over; the unattended loop moves on from it
	if (Race.Phase == ERacePhase::Finished)
	{
		if (ResultsAt < 0.0) ResultsAt = Now;
		if (!bCounted && !Race.Result.IsEmpty()) CountLoop();	// the result line arrives with the controller's next publish
		if (PC && PC->WasInputKeyJustPressed(EKeys::Enter)) BackToMenu();
		if (AutoOk >= 0.0 && Now - ResultsAt > AutoOk) { AutoOk = -1.0; UE_LOG(LogRace, Display, TEXT("[Auto] OK")); BackToMenu(); }
	}

	// -RaceShots: the racer intro (the first card) and the results card
	auto Shot = [&](bool& bTaken, const TCHAR* Name)
	{
		if (bTaken || ShotDir.IsEmpty()) return;
		bTaken = true;
		FVector2D Size(0, 0);
		if (GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(ShotDir, FString::Printf(TEXT("%s_%s_%.0fx%.0f.png"), *Race.Track.Replace(TEXT(" "), TEXT("")), Name, Size.X, Size.Y)), true, false);
	};
	if (Race.IntroLeft > 0.0 && Race.IntroSeconds - Race.IntroLeft > 1.0) Shot(bIntroShot, TEXT("0_intro"));
	if (ResultsAt >= 0.0 && Now - ResultsAt > 1.0) Shot(bResultsShot, TEXT("5_results"));

	// the race screen's layout check, once, on a racing frame with everything drawn; the test ends at the results
	if (bUiTest && !bUiChecked && Race.Phase == ERacePhase::Racing && Race.RaceTime > 2.5)
	{
		bUiChecked = true;
		TMap<FName, FBox2D> Boxes = Drawn;
		Boxes.Add(TEXT("TR"), WidgetBox(Gear));
		Boxes.Add(TEXT("TR_CAM"), WidgetBox(CameraBtn));
		CheckLayout(TEXT("race"), Boxes);
	}
	if (bUiTest && AutoLoops <= 0 && ResultsAt >= 0.0 && Now - ResultsAt > 2.0 && !bExiting)
	{
		bExiting = true;
		const int32 Failures = URacerController::CheckFailures.load();
		UE_LOG(LogRace, Display, TEXT("[RaceUiTest] done at the results card: %d check failures"), Failures);
		FPlatformMisc::RequestExitWithStatus(false, Failures ? 3 : 0);
	}
}

void ARaceHUD::DrawIntro(float W, float H, float S)
{
	// one card per racer, in grid order, for an equal share of the intro; the director frames the same racer
	const int32 N = FMath::Max(1, Race.Rows.Num());
	const double Per = Race.IntroSeconds / N;
	const int32 k = FMath::Clamp(FMath::FloorToInt((Race.IntroSeconds - Race.IntroLeft) / FMath::Max(Per, 1e-3)), 0, N - 1);
	const FRaceHudRow& R = Race.Rows[k];	// at the intro everyone is at 0 m: standings order = grid order
	FString BaseName = R.Name;
	const int32 HashIdx = BaseName.Find(TEXT(" #"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	if (HashIdx > 0) BaseName = BaseName.Left(HashIdx);
	const FRaceRacerInfo* Info = RaceRegistry::FindRacer(Roster, BaseName);
	if (!Info)
	{
		if (const URaceGameInstance* GI = GetGameInstance<URaceGameInstance>(); GI && GI->SlotBrains.IsValidIndex(k))
			Info = RaceRegistry::FindRacer(Roster, GI->SlotBrains[k]);
	}
	const float Y = 0.62f * H;
	Text(R.Name, 0.5f * W, Y, R.Color, 54.f * S, true, false, TEXT("C"));
	if (Info)
	{
		const FString Kind = Info->Kind == TEXT("go2") ? TEXT("Unitree Go2 robot dog") : Info->Kind == TEXT("humanoid") ? TEXT("Unitree R1 humanoid") : Info->Kind;
		Text(FString::Printf(TEXT("%s  ·  %.2f m  ·  %.0f kg"), *Kind, Info->Height, Info->Mass), 0.5f * W, Y + 64.f * S, FLinearColor::White, 18.f * S, true, false, TEXT("C"));
		Text(FString::Printf(TEXT("brain: %s  ·  cruising at %.2f m/s this race"), *Info->Brain, R.Speed), 0.5f * W, Y + 92.f * S, FLinearColor(0.85f, 0.85f, 0.85f), 15.f * S, true, false, TEXT("C"));
	}
}

FBox2D ARaceHUD::WidgetBox(const TSharedPtr<SRaceProbe>& Wd) const
{
	// window pixels of the last paint, relative to the overlay that fills the viewport
	if (!Wd.IsValid() || !ScreenProbe.IsValid()) return FBox2D(ForceInit);
	const FBox2D B = Wd->Box(), V = ScreenProbe->Box();
	if (!B.bIsValid || !V.bIsValid) return FBox2D(ForceInit);
	return FBox2D(B.Min - V.Min, B.Max - V.Min);
}

void ARaceHUD::CheckLayout(const TCHAR* Screen, TMap<FName, FBox2D> Boxes)
{
	FVector2D Size(0, 0);
	if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
	const FBox2D View(FVector2D(0, 0), Size);
	int32 Bad = 0;
	TArray<FName> Names;
	Boxes.GetKeys(Names);
	for (const FName& N : Names)
	{
		const FBox2D& B = Boxes[N];
		if (!B.bIsValid) { Fail(FString::Printf(TEXT("%s layout: group %s was not drawn"), Screen, *N.ToString())); ++Bad; continue; }
		if (!View.IsInside(B.Min) || !View.IsInside(B.Max - FVector2D(1, 1)))
		{
			Fail(FString::Printf(TEXT("%s layout: group %s (%s) leaves the %.0fx%.0f screen"), Screen, *N.ToString(), *B.ToString(), Size.X, Size.Y));
			++Bad;
		}
	}
	for (int32 i = 0; i < Names.Num(); ++i)
		for (int32 j = i + 1; j < Names.Num(); ++j)
		{
			const FBox2D& A = Boxes[Names[i]];
			const FBox2D& B = Boxes[Names[j]];
			if (A.bIsValid && B.bIsValid && A.Intersect(B))
			{
				Fail(FString::Printf(TEXT("%s layout: %s %s overlaps %s %s"), Screen, *Names[i].ToString(), *A.ToString(), *Names[j].ToString(), *B.ToString()));
				++Bad;
			}
		}
	if (!Bad) Pass(FString::Printf(TEXT("%s layout at %.0fx%.0f: %d groups inside the screen, none overlapping"), Screen, Size.X, Size.Y, Names.Num()));
}

void ARaceHUD::MenuChecks()
{
	// registry: every card and track file listed; the unready ones shown with a reason
	const int32 Built = Tracks.FilterByPredicate([](const FRaceTrackInfo& T) { return T.bBuilt; }).Num();
	const int32 Ready = Roster.FilterByPredicate([](const FRaceRacerInfo& R) { return R.bReady; }).Num();
	if (Tracks.Num() >= 4 && Built >= 2) Pass(FString::Printf(TEXT("menu tracks: %d listed, %d built"), Tracks.Num(), Built));
	else Fail(FString::Printf(TEXT("menu tracks: %d listed, %d built (want 4 and 2)"), Tracks.Num(), Built));
	if (Roster.Num() >= 1 && Ready >= 1) Pass(FString::Printf(TEXT("menu racers: %d listed, %d ready"), Roster.Num(), Ready));
	else Fail(FString::Printf(TEXT("menu racers: %d listed, %d ready (want at least 1)"), Roster.Num(), Ready));
	const FRaceRacerInfo* Blue = RaceRegistry::FindRacer(Roster, TEXT("Blue"));
	if (Blue && Blue->bReady) Pass(TEXT("Blue (UNITE go2) listed and ready"));
	else Fail(TEXT("Blue (UNITE go2) must be listed and ready"));

	// 8-slot menu state, duplicates allowed, Quick Start, and 0-racer disabled gate
	if (SlotBrains.Num() == NumRaceSlots) Pass(FString::Printf(TEXT("menu has %d racing slots filled"), SlotBrains.Num()));
	else Fail(FString::Printf(TEXT("menu expected %d racing slots, got %d"), NumRaceSlots, SlotBrains.Num()));

	TArray<FRaceQuickStartSlot> QSlots;
	FString QWhy;
	const bool bQuickOk = RaceRegistry::QuickStartLineup(Roster, NumRaceSlots, QSlots, &QWhy) && QSlots.Num() == NumRaceSlots;
	if (bQuickOk) Pass(TEXT("QuickStart filled 8 slots with distinct #1..#8 labels"));
	else Fail(FString::Printf(TEXT("QuickStart failed: %s"), *QWhy));

	TArray<FRaceRacerInfo> EmptyRoster;
	TArray<FRaceQuickStartSlot> EmptySlots;
	FString EmptyQWhy;
	if (!RaceRegistry::QuickStartLineup(EmptyRoster, NumRaceSlots, EmptySlots, &EmptyQWhy) && !EmptyQWhy.IsEmpty())
		Pass(FString::Printf(TEXT("QuickStart refused with 0 racers (\"%s\")"), *EmptyQWhy));
	else
		Fail(TEXT("QuickStart must be refused with 0 eligible racers"));

	FString Why;
	const TArray<FString> KeepSlots = SlotBrains;
	const int32 KeepTrack = SelTrack;
	SelTrack = Tracks.IndexOfByPredicate([](const FRaceTrackInfo& T) { return T.bBuilt; });
	SlotBrains.Reset();
	const bool bEmptyRefused = !CanStart(&Why);
	const FString EmptyWhy = Why;
	if (Blue)
	{
		for (int32 s = 0; s < NumRaceSlots; ++s) SlotBrains.Add(Blue->Brain);
	}
	const bool bDupOk = CanStart();
	SlotBrains = KeepSlots;
	SelTrack = KeepTrack;
	if (bEmptyRefused) Pass(FString::Printf(TEXT("START refused with 0 slots picked (\"%s\")"), *EmptyWhy));
	else Fail(TEXT("START must be refused with 0 slots picked"));
	if (bDupOk) Pass(TEXT("START allowed with 8 duplicate Blue slots on a built track"));
	else Fail(TEXT("START refused with 8 duplicate Blue slots on a built track"));
	// layout
	UE_LOG(LogRace, Log, TEXT("menu layout probes: screen %s, panel %s"), ScreenProbe.IsValid() ? *ScreenProbe->Box().ToString() : TEXT("none"),
		MenuPanel.IsValid() ? *MenuPanel->Box().ToString() : TEXT("none"));
	TMap<FName, FBox2D> Boxes;
	Boxes.Add(TEXT("menu"), WidgetBox(MenuPanel));
	Boxes.Add(TEXT("BR"), WidgetBox(MenuStamp));
	CheckLayout(TEXT("menu"), Boxes);
	if (AutoStart < 0.0)	// nothing else to do: report and leave
	{
		const int32 Failures = URacerController::CheckFailures.load();
		UE_LOG(LogRace, Display, TEXT("[RaceUiTest] menu done: %d check failures"), Failures);
		FPlatformMisc::RequestExitWithStatus(false, Failures ? 3 : 0);
	}
}

void ARaceHUD::CountLoop()
{
	if (bCounted) return;
	bCounted = true;
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI) return;
	++GI->Loops;
	const double MB = FPlatformMemory::GetStats().UsedPhysical / (1024.0 * 1024.0);
	if (GI->Loops == 1) GI->FirstLoopMB = MB;
	UE_LOG(LogRace, Display, TEXT("[Loop] %d%s: %s | memory %.0f MB (%+.0f MB since the first race)"), GI->Loops,
		AutoLoops > 0 ? *FString::Printf(TEXT("/%d"), AutoLoops) : TEXT(""), *Race.Result, MB, MB - GI->FirstLoopMB);
	if (AutoLoops > 0 && GI->Loops >= AutoLoops)
	{
		const int32 Failures = URacerController::CheckFailures.load();
		UE_LOG(LogRace, Display, TEXT("[AutoLoops] %d races done, %d check failures"), GI->Loops, Failures);
		FPlatformMisc::RequestExitWithStatus(false, Failures ? 3 : 0);
	}
}

void ARaceHUD::TogglePause()
{
	AAMjManager* Mgr = AAMjManager::Instance;
	if (!Mgr || !Mgr->PhysicsEngine || Race.Phase == ERacePhase::Finished) return;
	bPaused = !bPaused;
	Mgr->PhysicsEngine->bIsPaused = bPaused;	// the physics clock stops: the race resumes exactly where it was (R-13)
	UE_LOG(LogRace, Log, TEXT("hud: %s"), bPaused ? TEXT("paused") : TEXT("resumed"));
}

void ARaceHUD::ReportShowcase()
{
	URaceShowcaseSubsystem* Showcase = URaceShowcaseSubsystem::Get(this);
	if (!Showcase) return;
	// Consume published Race.AvgInferMs directly (URacerController::PublishHud is the sole atomic exchanger).
	if (Race.AvgInferMs > 0.f) Showcase->ReportInferenceMs(Race.AvgInferMs);
	if (Race.Rows.Num() > 0)
	{
		Showcase->ReportEpisodeReward(static_cast<float>(Race.Rows[0].Distance));
		// curriculum stage: the leader's brain, named by the rung its training reached (data/reward_config.json)
		const FRaceRacerInfo* Leader = RaceRegistry::FindRacer(Roster, Race.Rows[0].Name.ToLower());
		const FString Brain = Leader ? Leader->Brain : FString();
		FString Stage = Brain.IsEmpty() ? TEXT("n/a") : Brain;
		if (const URaceRewardConfig* Rewards = URaceShowcaseSettings::GetRewardConfig())
		{
			for (int32 i = Rewards->CurriculumStages.Num() - 1; i >= 0; --i)
			{
				if (!Brain.IsEmpty() && Brain.Contains(Rewards->CurriculumStages[i].Stage))
				{
					Stage = FString::Printf(TEXT("%s (%s)"), *Rewards->CurriculumStages[i].Stage, *Brain);
					break;
				}
			}
		}
		Showcase->SetCurriculumStage(Stage);
	}
}

void ARaceHUD::HandleDemoMode(bool bActive)
{
	bDemo = bActive;
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (GI) GI->bDemo = bActive;
	if (bActive)
	{
		if (bPaused) TogglePause();
		if (bMenu)
		{
			bAttract = true;
			if (GI) GI->bAttract = true;
			StartAttractRace(/*bAdvanceTrack=*/false);
			return;
		}
	}
	else
	{
		if (!bMenu && bAttract)
		{
			bAttract = false;
			if (GI) { GI->bAttract = false; GI->bDemo = false; }
			BackToMenu();
			return;
		}
	}
	if (Ui.IsValid())
	{
		if (bActive) { PreDemoUiVisibility = Ui->GetVisibility(); Ui->SetVisibility(EVisibility::Collapsed); }
		else Ui->SetVisibility(PreDemoUiVisibility);
	}
}

void ARaceHUD::HandleDemoCamera(FName CameraName, int32 Index)
{
	if (TActorIterator<ARaceDirector> It(GetWorld()); It)
	{
		It->SetCameraMode(CameraName == TEXT("Follow") ? ERaceCameraMode::Follow : CameraName == TEXT("Orbit") ? ERaceCameraMode::Orbit
			: CameraName == TEXT("Free") ? ERaceCameraMode::Free : ERaceCameraMode::Broadcast);
	}
}

void ARaceHUD::BackToMenu()
{
	if (AAMjManager* Mgr = AAMjManager::Instance; Mgr && Mgr->PhysicsEngine) Mgr->PhysicsEngine->bIsPaused = false;
	if (URaceGameInstance* GI = GetGameInstance<URaceGameInstance>())
	{
		GI->bDemo = false;
		GI->bAttract = false;
		GI->OpenMenu(this);
	}
}

void ARaceHUD::Rematch()
{
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI) return;
	if (GI->Track.IsEmpty()) GI->Track = Race.TrackId;
	GI->StartRace(this);
}

void ARaceHUD::ReplaySameSeed()
{
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI) return;
	if (GI->Track.IsEmpty()) GI->Track = Race.TrackId;
	GI->StartRace(this, static_cast<int32>(Race.Seed));
}

void ARaceHUD::NextTrack()
{
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI) return;
	// the next built track after this one; re-validate 8 slot brains for the new track
	const int32 Here = Tracks.IndexOfByPredicate([&](const FRaceTrackInfo& T) { return T.Id == Race.TrackId; });
	for (int32 k = 1; k <= Tracks.Num(); ++k)
	{
		const FRaceTrackInfo& T = Tracks[(Here + k) % Tracks.Num()];
		if (!T.bBuilt) continue;
		const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(&T);
		TArray<FString> NextSlots;
		for (int32 s = 0; s < NumRaceSlots; ++s)
		{
			const FString Candidate = GI->SlotBrains.IsValidIndex(s) ? GI->SlotBrains[s] : FString();
			const FRaceRacerInfo* R = !Candidate.IsEmpty() ? RaceRegistry::FindRacer(Roster, Candidate) : nullptr;
			if (R && RaceRegistry::CanRace(*R, T)) NextSlots.Add(R->Brain);
			else if (Eligible.Num() > 0) NextSlots.Add(Eligible[s % Eligible.Num()]->Brain);
		}
		GI->Track = T.Id;
		GI->SlotBrains = NextSlots;
		GI->Racers.Reset();
		GI->Laps = 0;
		GI->StartRace(this);
		return;
	}
}
