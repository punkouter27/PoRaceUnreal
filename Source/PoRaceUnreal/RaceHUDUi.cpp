// ARaceHUD's Slate layer: the menu screen, and in a race the gear, the pause sheet and the results card.
// Sizes are Slate units (DPI-scaled); every touch target is at least 48 units; the menu scales down to fit, never scrolls.

#include "RaceHUD.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "RaceGameInstance.h"
#include "RaceDirector.h"
#include "RaceNames.h"
#include "RaceProbe.h"
#include "UiTheme.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float Touch = RaceUiTheme::TouchMin;
	const FLinearColor Gold = RaceUiTheme::Gold, Dim = RaceUiTheme::Dim, Ink = RaceUiTheme::Ink;
	const FSlateColorBrush& Backdrop() { static const FSlateColorBrush B(RaceUiTheme::BackdropColor); return B; }
	const FSlateRoundedBoxBrush& Card() { static const FSlateRoundedBoxBrush B(RaceUiTheme::CardColor, RaceUiTheme::RadiusM); return B; }
	const FSlateRoundedBoxBrush& Panel() { static const FSlateRoundedBoxBrush B(RaceUiTheme::PanelColor, RaceUiTheme::RadiusM); return B; }
	const FSlateRoundedBoxBrush& On() { static const FSlateRoundedBoxBrush B(FLinearColor(0.13f, 0.11f, 0.05f, 0.94f), 10.f, RaceUiTheme::Gold, 2.f); return B; }	// picked: dark, gold outline (a racer's colour stays readable on it)
	const FSlateRoundedBoxBrush& Off() { static const FSlateRoundedBoxBrush B(FLinearColor(0.05f, 0.07f, 0.12f, 0.78f), 10.f, FLinearColor(1.f, 1.f, 1.f, 0.18f), 1.f); return B; }
	const FSlateRoundedBoxBrush& Faint() { static const FSlateRoundedBoxBrush B(FLinearColor(1.f, 1.f, 1.f, 0.025f), 10.f); return B; }

	TSharedRef<STextBlock> Label(const TAttribute<FText>& T, int32 Size, const TAttribute<FSlateColor>& C, bool bBold = true)
	{
		return SNew(STextBlock).Text(T).Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size)).ColorAndOpacity(C).ShadowOffset(FVector2D(1.0, 1.0));
	}

	FText T(const FString& S) { return FText::FromString(S); }

	/** A flat button: its face is Content; Brush follows IsOn; disabled = dim and not clickable. */
	TSharedRef<SWidget> Button(TSharedRef<SWidget> Content, TFunction<void()> Click, TFunction<bool()> IsOn = nullptr, TFunction<bool()> IsEnabled = nullptr,
		float MinWidth = Touch, TSharedPtr<SWidget>* Out = nullptr)
	{
		TSharedPtr<SBorder> Face;
		TSharedRef<SWidget> W = SNew(SBox).MinDesiredHeight(Touch).MinDesiredWidth(MinWidth)
			[SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0.f)
				.ClickMethod(EButtonClickMethod::MouseDown).TouchMethod(EButtonTouchMethod::Down)
				.IsEnabled_Lambda([IsEnabled] { return !IsEnabled || IsEnabled(); })
				.OnClicked_Lambda([Click] { Click(); return FReply::Handled(); })
				[SAssignNew(Face, SBorder).Padding(FMargin(14.f, 8.f)).HAlign(HAlign_Center).VAlign(VAlign_Center)
					.BorderImage_Lambda([IsOn, IsEnabled]() -> const FSlateBrush*
					{
						if (IsEnabled && !IsEnabled()) return &Faint();
						return IsOn && IsOn() ? &On() : &Off();
					})
					.ColorAndOpacity_Lambda([IsEnabled] { return (IsEnabled && !IsEnabled()) ? FLinearColor(1.f, 1.f, 1.f, 0.45f) : FLinearColor::White; })
					[Content]]];
		if (Out) *Out = W;
		return W;
	}

	void Mount(TSharedPtr<SOverlay>& Ui, int32 Z)
	{
		if (GEngine && GEngine->GameViewport && Ui.IsValid()) GEngine->GameViewport->AddViewportWidgetContent(Ui.ToSharedRef(), Z);
	}
}

// --- the menu -----------------------------------------------------------------------------------------------------------

TArray<const FRaceRacerInfo*> ARaceHUD::EligibleForTrack(const FRaceTrackInfo* Tr) const
{
	TArray<const FRaceRacerInfo*> Out;
	if (!Tr) return Out;
	for (const FRaceRacerInfo& R : Roster)
	{
		if (RaceRegistry::CanRace(R, *Tr)) Out.Add(&R);
	}
	return Out;
}

void ARaceHUD::FillQuickStartSlots()
{
	SlotBrains.Reset();
	const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(Track());
	if (Eligible.Num() == 0) return;
	for (int32 i = 0; i < NumRaceSlots; ++i)
	{
		SlotBrains.Add(Eligible[i % Eligible.Num()]->Brain);
	}
}

void ARaceHUD::ShuffleSlots()
{
	const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(Track());
	if (Eligible.Num() == 0) return;
	SlotBrains.SetNum(NumRaceSlots);
	for (int32 i = 0; i < NumRaceSlots; ++i)
	{
		SlotBrains[i] = Eligible[FMath::RandRange(0, Eligible.Num() - 1)]->Brain;
	}
}

void ARaceHUD::CycleSlot(int32 SlotIndex, int32 Delta)
{
	if (SlotIndex < 0 || SlotIndex >= NumRaceSlots) return;
	const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(Track());
	if (Eligible.Num() == 0) return;
	if (SlotBrains.Num() != NumRaceSlots) FillQuickStartSlots();
	if (!SlotBrains.IsValidIndex(SlotIndex)) return;
	int32 Cur = Eligible.IndexOfByPredicate([&](const FRaceRacerInfo* R) { return R && R->Brain == SlotBrains[SlotIndex]; });
	if (Cur < 0) Cur = 0;
	const int32 N = Eligible.Num();
	const int32 Next = ((Cur + Delta) % N + N) % N;
	SlotBrains[SlotIndex] = Eligible[Next]->Brain;
}

bool ARaceHUD::CanStart(FString* Why) const
{
	auto No = [Why](const FString& S) { if (Why) *Why = S; return false; };
	const FRaceTrackInfo* Tr = Track();
	if (!Tr) return No(TEXT("pick a track"));
	if (!Tr->bBuilt) return No(Tr->Name + TEXT(" is not built yet"));
	const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(Tr);
	if (Eligible.Num() == 0) return No(TEXT("no eligible UNITE locomotion agents deployed for this track"));
	int32 ValidSlots = 0;
	for (const FString& B : SlotBrains)
	{
		if (const FRaceRacerInfo* R = RaceRegistry::FindRacer(Roster, B); R && RaceRegistry::CanRace(*R, *Tr)) ++ValidSlots;
	}
	if (ValidSlots == 0) return No(TEXT("pick at least one racer"));
	if (Why) Why->Reset();
	return true;
}

void ARaceHUD::SelectTrack(int32 i)
{
	if (!Tracks.IsValidIndex(i)) return;
	SelTrack = i;
	Laps = Tracks[i].bClosed ? FMath::Max(Laps, Tracks[i].DefaultLaps) : 1;
	const TArray<const FRaceRacerInfo*> Eligible = EligibleForTrack(&Tracks[i]);
	if (Eligible.Num() == 0)
	{
		SlotBrains.Reset();
		return;
	}
	if (SlotBrains.Num() != NumRaceSlots)
	{
		FillQuickStartSlots();
		return;
	}
	for (int32 s = 0; s < NumRaceSlots; ++s)
	{
		const FRaceRacerInfo* R = RaceRegistry::FindRacer(Roster, SlotBrains[s]);
		if (!R || !RaceRegistry::CanRace(*R, Tracks[i]))
		{
			SlotBrains[s] = Eligible[s % Eligible.Num()]->Brain;
		}
	}
}

void ARaceHUD::Start()
{
	FString Why;
	if (!CanStart(&Why)) { UE_LOG(LogRace, Log, TEXT("menu: START refused: %s"), *Why); return; }
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI) { UE_LOG(LogRace, Error, TEXT("menu: the game instance is not URaceGameInstance (DefaultEngine.ini GameInstanceClass)")); return; }
	GI->Track = Track()->Id;
	GI->SlotBrains = SlotBrains;
	GI->Racers.Reset();
	GI->Laps = Track()->bClosed ? Laps : 0;
	GI->bHandicap = bHandicap;
	GI->bAttract = false;
	GI->StartRace(this);
}

void ARaceHUD::QuickStart()
{
	// Prefer the currently selected built track if it has eligible racers, otherwise pick the first built one that does.
	if (!Track() || !Track()->bBuilt || EligibleForTrack(Track()).Num() == 0)
	{
		const int32 Found = Tracks.IndexOfByPredicate([this](const FRaceTrackInfo& Tr)
		{
			return Tr.bBuilt && EligibleForTrack(&Tr).Num() > 0;
		});
		if (Found >= 0) SelectTrack(Found);
	}
	FillQuickStartSlots();
	Start();
}

void ARaceHUD::StartAttractRace(bool bAdvanceTrack)
{
	URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	if (!GI || Tracks.Num() == 0) return;

	const FString CurId = !Race.TrackId.IsEmpty() ? Race.TrackId : (Track() ? Track()->Id : GI->Track);
	int32 StartIdx = Tracks.IndexOfByPredicate([&](const FRaceTrackInfo& Tr) { return Tr.Id == CurId; });
	if (StartIdx < 0) StartIdx = 0;

	int32 TargetIdx = -1;
	const int32 StepStart = bAdvanceTrack ? 1 : 0;
	for (int32 Offset = StepStart; Offset < Tracks.Num() + StepStart; ++Offset)
	{
		const int32 Idx = (StartIdx + Offset) % Tracks.Num();
		if (Tracks[Idx].bBuilt && EligibleForTrack(&Tracks[Idx]).Num() > 0)
		{
			TargetIdx = Idx;
			break;
		}
	}
	if (TargetIdx < 0)
	{
		UE_LOG(LogRace, Log, TEXT("attract: no built track has eligible UNITE racers; staying on menu"));
		return;
	}

	const TArray<const FRaceRacerInfo*> EligiblePtrs = EligibleForTrack(&Tracks[TargetIdx]);
	TArray<FRaceRacerInfo> EligibleCopy;
	EligibleCopy.Reserve(EligiblePtrs.Num());
	for (const FRaceRacerInfo* R : EligiblePtrs)
	{
		if (R) EligibleCopy.Add(*R);
	}
	TArray<FRaceQuickStartSlot> QSlots;
	FString Why;
	if (!RaceRegistry::QuickStartLineup(EligibleCopy, NumRaceSlots, QSlots, &Why))
	{
		UE_LOG(LogRace, Log, TEXT("attract: QuickStart refused: %s"), *Why);
		return;
	}

	GI->Track = Tracks[TargetIdx].Id;
	GI->SlotBrains.Reset();
	for (const FRaceQuickStartSlot& S : QSlots) GI->SlotBrains.Add(S.Brain);
	GI->Racers.Reset();
	GI->Laps = 0;
	GI->bHandicap = bHandicap;
	GI->bDemo = true;
	GI->bAttract = true;
	bAttract = true;
	GI->StartRace(this);
}

void ARaceHUD::BuildMenu()
{
	// the choices of the last race, or the first built track with Quick Start 8-slot lineup
	const URaceGameInstance* GI = GetGameInstance<URaceGameInstance>();
	SelTrack = Tracks.IndexOfByPredicate([&](const FRaceTrackInfo& Tr) { return GI && Tr.Id == GI->Track; });
	if (SelTrack < 0) SelTrack = Tracks.IndexOfByPredicate([](const FRaceTrackInfo& Tr) { return Tr.bBuilt; });
	if (GI && GI->SlotBrains.Num() == NumRaceSlots) SlotBrains = GI->SlotBrains;
	else FillQuickStartSlots();
	Laps = GI && GI->Laps > 0 ? GI->Laps : Track() ? Track()->DefaultLaps : 1;
	bHandicap = GI && GI->bHandicap;
	SelectTrack(SelTrack);

	TWeakObjectPtr<ARaceHUD> Self(this);
	FVector2D VpSize(0.f, 0.f);
	if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(VpSize);
	if (VpSize.X <= 1.f || VpSize.Y <= 1.f) VpSize = FVector2D((float)GSystemResolution.ResX, (float)GSystemResolution.ResY);
	const bool bPortraitMenu = VpSize.Y > VpSize.X || (GSystemResolution.ResY > GSystemResolution.ResX && GSystemResolution.ResX > 0);

	TSharedRef<SVerticalBox> TrackList = SNew(SVerticalBox);
	TArray<FString> ComingSoon;
	for (int32 i = 0; i < Tracks.Num(); ++i)
	{
		const FRaceTrackInfo Tr = Tracks[i];
		if (!Tr.bBuilt)
		{
			ComingSoon.Add(Tr.Name);
			continue;
		}
		const FString Line = FString::Printf(TEXT("%s  ·  %.0f m%s  ·  %s"), *Tr.Name, Tr.Length, Tr.bClosed ? TEXT(" lap") : TEXT(""), *Tr.Terrain);
		TrackList->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[Button(SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Label(T(Line), 15, FSlateColor(Ink))],
				[Self, i] { if (Self.IsValid()) Self->SelectTrack(i); },
				[Self, i] { return Self.IsValid() && Self->SelTrack == i; },
				[Tr] { return Tr.bBuilt; }, bPortraitMenu ? 340.f : 420.f)];
	}
	if (ComingSoon.Num() > 0)
	{
		TrackList->AddSlot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[Label(T(TEXT("Coming soon: ") + FString::Join(ComingSoon, TEXT(", "))), 11, FSlateColor(Dim), false)];
	}

	// Responsive 8-slot picker: deterministic 2x4 grid on portrait phones, 4x2 on landscape desktop; crisp non-truncating badges.
	const int32 GridCols = bPortraitMenu ? 2 : 4;
	const float GridW = bPortraitMenu ? 390.f : 760.f;
	TSharedRef<SUniformGridPanel> SlotGrid = SNew(SUniformGridPanel).SlotPadding(FMargin(3.f));
	for (int32 s = 0; s < NumRaceSlots; ++s)
	{
		const FLinearColor SCol = RaceRegistry::SlotColor(s);
		auto SlotRacerName = [Self, s]() -> FText
		{
			if (!Self.IsValid() || !Self->SlotBrains.IsValidIndex(s)) return T(TEXT("none"));
			if (const FRaceRacerInfo* R = RaceRegistry::FindRacer(Self->Roster, Self->SlotBrains[s]))
				return T(R->Creature == TEXT("unitree_r1_a5") ? TEXT("Unitree R1") : TEXT("Go2"));
			return T(Self->SlotBrains[s]);
		};
		auto SlotSub = [Self, s]() -> FText
		{
			if (!Self.IsValid() || !Self->SlotBrains.IsValidIndex(s)) return T(TEXT("no racer"));
			if (const FRaceRacerInfo* R = RaceRegistry::FindRacer(Self->Roster, Self->SlotBrains[s]))
			{
				const FString ShortSkill = R->Skill == TEXT("walk_slow") ? TEXT("Slow Walk")
					: R->Skill == TEXT("run") ? TEXT("Run")
					: R->Skill == TEXT("walk") ? TEXT("Walk") : R->Skill;
				return T(ShortSkill);
			}
			return T(TEXT("unavailable"));
		};
		auto SlotEnabled = [Self]() -> bool
		{
			return Self.IsValid() && Self->EligibleForTrack(Self->Track()).Num() > 0;
		};
		SlotGrid->AddSlot(s % GridCols, s / GridCols)
			[Button(SNew(SBox).WidthOverride(bPortraitMenu ? 150.f : 152.f)
					[SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
							[SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[Label(T(FString::Printf(TEXT("#%d"), s + 1)), 15, FSlateColor(SCol))]
								+ SHorizontalBox::Slot().FillWidth(1.f)[Label(MakeAttributeLambda(SlotRacerName), 15, FSlateColor(Ink))]]
						+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(FSlateColor(Dim))
							.Text_Lambda([SlotSub] { return SlotSub(); })]],
				[Self, s] { if (Self.IsValid()) Self->CycleSlot(s, 1); },
				[SlotEnabled] { return SlotEnabled(); },
				SlotEnabled, bPortraitMenu ? 180.f : 178.f)];
	}

	// Read-only summary of eligible racers and sidelined/non-racing UNITE packages
	int32 EligibleCount = 0;
	TArray<FString> Sidelined;
	for (const FRaceRacerInfo& R : Roster)
	{
		if (R.bReady && R.Role == ERacePackageRole::Racer) ++EligibleCount;
		else Sidelined.Add(FString::Printf(TEXT("%s (%s)"), *R.Name, R.Blocked.IsEmpty() ? TEXT("not racing") : *R.Blocked));
	}
	const FString RosterNote = Sidelined.Num() > 0
		? FString::Printf(TEXT("%d eligible UNITE racers  ·  not racing: %s"), EligibleCount, *FString::Join(Sidelined, TEXT(", ")))
		: FString::Printf(TEXT("%d eligible UNITE racers deployed"), EligibleCount);

	auto Closed = [Self] { return Self.IsValid() && Self->Track() && Self->Track()->bClosed; };
	TSharedRef<SWidget> LapsRow = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)[Label(T(TEXT("LAPS")), 14, FSlateColor(Dim))]
		+ SHorizontalBox::Slot().AutoWidth()[Button(Label(T(TEXT("-")), 18, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->Laps = FMath::Max(1, Self->Laps - 1); }, nullptr, Closed)]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(14.f, 0.f)
			[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 20)).ColorAndOpacity(FSlateColor(Ink))
				.Text_Lambda([Self, Closed] { return T(!Self.IsValid() ? TEXT("") : Closed() ? FString::FromInt(Self->Laps) : TEXT("1 (a sprint)")); })]
		+ SHorizontalBox::Slot().AutoWidth()[Button(Label(T(TEXT("+")), 18, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->Laps = FMath::Min(5, Self->Laps + 1); }, nullptr, Closed)];

	TSharedRef<SWidget> Panel_ = SNew(SBorder).BorderImage(&Panel()).Padding(FMargin(bPortraitMenu ? 18.f : 28.f, 20.f))
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Label(T(TEXT("PoRace")), bPortraitMenu ? 32 : 40, FSlateColor(Gold))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)[Label(T(TEXT("Watch-only 8-player UNITE racing. Tap any slot to swap.")), 13, FSlateColor(Dim), false)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)[Label(T(TEXT("TRACK")), 14, FSlateColor(Dim))]
			+ SVerticalBox::Slot().AutoHeight()[TrackList]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 4.f)
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Label(T(TEXT("8 RACING SLOTS  (TAP TO CYCLE)")), 14, FSlateColor(Dim))]
					+ SHorizontalBox::Slot().AutoWidth()[Button(Label(T(TEXT("SHUFFLE")), 12, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->ShuffleSlots(); }, nullptr, nullptr, 96.f)]]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).WidthOverride(GridW)[SlotGrid]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)[LapsRow]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f, 0.f, 0.f).HAlign(HAlign_Center)
				[Button(Label(T(TEXT("START RACE")), 18, FSlateColor(Gold)), [Self] { if (Self.IsValid()) Self->Start(); },
					[Self] { return Self.IsValid() && Self->CanStart(); }, [Self] { return Self.IsValid() && Self->CanStart(); }, bPortraitMenu ? 220.f : 260.f, &StartButton)]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 6.f, 0.f, 0.f)
				[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 12)).ColorAndOpacity(FSlateColor(Dim))
					.Text_Lambda([Self] { FString W; if (Self.IsValid()) Self->CanStart(&W); return T(W); })]];

	// Collapsible Settings & roster details overlay (Seed Lock, Handicap, Roster note)
	TSharedRef<SWidget> MenuSettings = SNew(SBorder).BorderImage(&Card()).Padding(FMargin(18.f, 14.f))
		.Visibility_Lambda([Self] { return Self.IsValid() && Self->bMenuSettingsOpen ? EVisibility::Visible : EVisibility::Collapsed; })
		[SNew(SBox).WidthOverride(220.f)
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)[Label(T(TEXT("SETTINGS")), 14, FSlateColor(Gold))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
					[Button(Label(MakeAttributeLambda([Self]
					{
						const URaceGameInstance* G = Self.IsValid() ? Self->GetGameInstance<URaceGameInstance>() : nullptr;
						return T(G && G->LockedSeed >= 0 ? FString::Printf(TEXT("SEED: %d"), G->LockedSeed) : TEXT("SEED: RANDOM"));
					}), 13, FSlateColor(Ink)), [Self]
					{
						if (!Self.IsValid()) return;
						if (URaceGameInstance* G = Self->GetGameInstance<URaceGameInstance>())
							G->LockedSeed = G->LockedSeed >= 0 ? -1 : FMath::Max(1, G->LastSeed);
					}, [Self]
					{
						const URaceGameInstance* G = Self.IsValid() ? Self->GetGameInstance<URaceGameInstance>() : nullptr;
						return G && G->LockedSeed >= 0;
					}, nullptr, 190.f)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
					[Button(Label(MakeAttributeLambda([Self]
					{
						return T(Self.IsValid() && Self->bHandicap ? TEXT("HANDICAP: ON") : TEXT("HANDICAP: OFF"));
					}), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->bHandicap = !Self->bHandicap; },
					[Self] { return Self.IsValid() && Self->bHandicap; }, nullptr, 190.f)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 4.f)
					[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10)).ColorAndOpacity(FSlateColor(Dim)).AutoWrapText(true)
						.Text(T(RosterNote))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
					[Button(Label(T(TEXT("CLOSE")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->bMenuSettingsOpen = false; }, nullptr, nullptr, 190.f)]]];

	Ui = SNew(SOverlay)
		+ SOverlay::Slot()[SAssignNew(ScreenProbe, SRaceProbe)[SNew(SBorder).BorderImage(&Backdrop())]]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(16.f, 12.f))
			[SAssignNew(Gear, SRaceProbe)[Button(Label(T(TEXT("SET")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->bMenuSettingsOpen = !Self->bMenuSettingsOpen; },
				[Self] { return Self.IsValid() && Self->bMenuSettingsOpen; }, nullptr, Touch)]]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(12.f, 48.f, 12.f, 36.f))
			[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)[SAssignNew(MenuPanel, SRaceProbe)[Panel_]]]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(16.f, 68.f))[MenuSettings]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(12.f, 8.f))
			[SAssignNew(MenuStamp, SRaceProbe)[Label(T(BuildStamp()), 11, FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.7f)), false)]];
	Mount(Ui, 10);
}

// --- the race -----------------------------------------------------------------------------------------------------------

void ARaceHUD::BuildRace()
{
	TWeakObjectPtr<ARaceHUD> Self(this);
	auto Finished = [Self]
	{
		if (!Self.IsValid() || !Self->Race.bRace || Self->Race.Phase != ERacePhase::Finished) return false;
		if (Self->bUiTest || Self->AutoOk >= 0.0) return true;
		return Self->ResultsAt >= 0.0 && (FPlatformTime::Seconds() - Self->ResultsAt) >= 3.0; // Podium orbit dwell
	};
	auto Paused = [Self, Finished] { return Self.IsValid() && Self->bPaused && !Finished(); };

	// the results card: the classified order, then where to go next
	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	for (int32 k = 0; k < 8; ++k)	// rows bound to the live standings (empty when there are fewer racers)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[SNew(SHorizontalBox)
				.Visibility_Lambda([Self, k] { return Self.IsValid() && Self->Race.Rows.IsValidIndex(k) ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)
					[SNew(SBox).WidthOverride(36.f)[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 18)).ColorAndOpacity(FSlateColor(Gold))
						.Text_Lambda([Self, k] { return T(Self.IsValid() && Self->Race.Rows.IsValidIndex(k) ? FString::Printf(TEXT("%d."), k + 1) : TEXT("")); })]]
				+ SHorizontalBox::Slot().FillWidth(1.f)
					[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
						.ColorAndOpacity_Lambda([Self, k] { return FSlateColor(Self.IsValid() && Self->Race.Rows.IsValidIndex(k) ? Self->Race.Rows[k].Color : FLinearColor::White); })
						.Text_Lambda([Self, k] { return T(Self.IsValid() && Self->Race.Rows.IsValidIndex(k) ? Self->Race.Rows[k].Name : TEXT("")); })]
				+ SHorizontalBox::Slot().AutoWidth()
					[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 18)).ColorAndOpacity(FSlateColor(Ink))
						.Text_Lambda([Self, k]
						{
							if (!Self.IsValid() || !Self->Race.Rows.IsValidIndex(k)) return T(TEXT(""));
							const FRaceHudRow& R = Self->Race.Rows[k];
							return T(R.FinishTime >= 0.0 ? FString::Printf(TEXT("%.2f s"), R.FinishTime) : FString::Printf(TEXT("DNF  %.0f m"), R.Distance));
						})]];
	}
	TSharedRef<SWidget> Results = SNew(SBorder).BorderImage(&Card()).Padding(FMargin(26.f, 20.f))
		[SNew(SBox).MinDesiredWidth(380.f)
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 24)).ColorAndOpacity(FSlateColor(Ink))
					.Text_Lambda([Self] { return T(Self.IsValid() ? Self->Race.Track + (Self->Race.bCalled ? TEXT("  ·  called") : TEXT("  ·  results")) : TEXT("")); })]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f)[Rows]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
					[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 12)).ColorAndOpacity(FSlateColor(Dim)).AutoWrapText(true)
						.Text_Lambda([Self]
						{
							if (!Self.IsValid() || !Self->GetWorld()) return T(TEXT(""));
							if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return T(It->GetStewardReport());
							return T(TEXT(""));
						})]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
					[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[Button(Label(T(TEXT("MENU")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->BackToMenu(); })]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[Button(Label(T(TEXT("HIGHLIGHT")), 13, FSlateColor(Gold)), [Self]
						{
							if (Self.IsValid() && Self->GetWorld())
								if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) It->TriggerIncidentReplay();
						})]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[Button(Label(T(TEXT("REPLAY SEED")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->ReplaySameSeed(); })]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[Button(Label(T(TEXT("REMATCH")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->Rematch(); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button(Label(T(TEXT("NEXT TRACK")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->NextTrack(); })]]]];

	// Collapsible GPU-eased slide-out telemetry & controls drawer with live ON/OFF active state indicators
	TSharedRef<SWidget> Drawer = SNew(SBorder).BorderImage(&Card()).Padding(FMargin(16.f, 12.f))
		.Visibility_Lambda([Self] { return Self.IsValid() && (Self->bDrawerOpen || Self->DrawerAnimAlpha > 0.02f) ? EVisibility::Visible : EVisibility::Collapsed; })
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)[Label(T(TEXT("TELEMETRY & FX")), 13, FSlateColor(Gold))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
				[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(FSlateColor(Dim))
					.Text_Lambda([Self]
					{
						if (!Self.IsValid()) return T(TEXT(""));
						const float LeadStress = Self->Race.Rows.Num() ? Self->Race.Rows[0].TorqueStress : 0.f;
						return T(FString::Printf(TEXT("Seed %llu · Infer %.2f ms · Bumps %d · NaN %d · Stress %.0f%%"),
							Self->Race.Seed, Self->Race.AvgInferMs, Self->Race.Bumps, Self->Race.NanInfCount, LeadStress * 100.f));
					})]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[Button(Label(MakeAttributeLambda([Self]
				{
					bool bMuted = true;
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) bMuted = It->IsAudioMuted();
					return T(bMuted ? TEXT("AUDIO: MUTED") : TEXT("AUDIO: ON"));
				}), 12, FSlateColor(Ink)), [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) It->ToggleAudioMute();
				}, [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return !It->IsAudioMuted();
					return false;
				}, nullptr, 184.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[Button(Label(MakeAttributeLambda([Self]
				{
					bool bOn = false;
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) bOn = It->AreRibbonsVisible();
					return T(bOn ? TEXT("RIBBONS: ON") : TEXT("RIBBONS: OFF"));
				}), 12, FSlateColor(Ink)), [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) It->ToggleRibbons();
				}, [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return It->AreRibbonsVisible();
					return false;
				}, nullptr, 184.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[Button(Label(MakeAttributeLambda([Self]
				{
					bool bOn = false;
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) bOn = It->IsTorqueXRayVisible();
					return T(bOn ? TEXT("X-RAY: ON") : TEXT("X-RAY: OFF"));
				}), 12, FSlateColor(Ink)), [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) It->ToggleTorqueXRay();
				}, [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return It->IsTorqueXRayVisible();
					return false;
				}, nullptr, 184.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[Button(Label(T(TEXT("0.25x REPLAY")), 12, FSlateColor(Ink)), [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) It->TriggerIncidentReplay();
				}, [Self]
				{
					if (Self.IsValid() && Self->GetWorld())
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return It->IsReplayActive();
					return false;
				}, nullptr, 184.f)]];
	DrawerWidget = Drawer;

	TSharedRef<SWidget> CaptionPill = SNew(SBorder).BorderImage(&Card()).Padding(FMargin(14.f, 6.f))
		.Visibility_Lambda([Self] { return Self.IsValid() && Self->CaptionAnimAlpha > 0.02f ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		[SNew(SBox).MaxDesiredWidth(460.f)
			[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 13)).ColorAndOpacity(FSlateColor(Ink))
				.AutoWrapText(true).Justification(ETextJustify::Center)
				.Text_Lambda([Self]
				{
					if (!Self.IsValid() || !Self->GetWorld()) return T(TEXT(""));
					if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) return T(It->GetLatestCaption());
					return T(TEXT(""));
				})]];
	CaptionWidget = CaptionPill;

	// the pause sheet
	TSharedRef<SWidget> Sheet = SNew(SBorder).BorderImage(&Card()).Padding(FMargin(26.f, 20.f))
		.Visibility_Lambda([Paused] { return Paused() ? EVisibility::Visible : EVisibility::Collapsed; })
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 12.f)[Label(T(TEXT("PAUSED")), 26, FSlateColor(Gold))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Button(Label(T(TEXT("RESUME")), 16, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->TogglePause(); }, nullptr, nullptr, 220.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Button(Label(T(TEXT("RESTART")), 16, FSlateColor(Ink)), [Self] { if (Self.IsValid()) { Self->TogglePause(); Self->Rematch(); } }, nullptr, nullptr, 220.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Button(Label(T(TEXT("MENU")), 16, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->BackToMenu(); }, nullptr, nullptr, 220.f)]];

	Ui = SNew(SOverlay)
		+ SOverlay::Slot()[SAssignNew(ScreenProbe, SRaceProbe)[SNew(SBox)]]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(12.f))
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[Button(Label(T(TEXT("FX")), 13, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->bDrawerOpen = !Self->bDrawerOpen; },
						[Self] { return Self.IsValid() && Self->bDrawerOpen; }, [Finished] { return !Finished(); }, Touch)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[SAssignNew(CameraBtn, SRaceProbe)[Button(Label(T(TEXT("CAM")), 14, FSlateColor(Ink)), [Self]
					{
						if (!Self.IsValid() || !Self->GetWorld()) return;
						if (TActorIterator<ARaceDirector> It(Self->GetWorld()); It) { It->CycleCameraMode(); }
					}, nullptr, [Finished] { return !Finished(); }, Touch)]]
				+ SHorizontalBox::Slot().AutoWidth()
					[SAssignNew(Gear, SRaceProbe)[Button(Label(T(TEXT("II")), 18, FSlateColor(Ink)), [Self] { if (Self.IsValid()) Self->TogglePause(); },
						[Paused] { return Paused(); }, [Finished] { return !Finished(); }, Touch)]]]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(12.f, 68.f, 12.f, 12.f))[Drawer]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(16.f, 0.f, 16.f, 44.f))[CaptionPill]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Sheet]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(16.f))
			[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
				// visibility on the scale box: one around a collapsed card kept the zero size it measured and never showed it
				.Visibility_Lambda([Finished] { return Finished() ? EVisibility::Visible : EVisibility::Collapsed; })[Results]];
	Mount(Ui, 10);
}
