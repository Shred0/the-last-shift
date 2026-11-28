#include "Flow/StdFlowSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Flow/SStdTransitionProgress.h"
#include "Flow/StdInputBlocker.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Settings/StdProjectSettings.h"
#include "StdLog.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace StdFlow
{
	/** Above every UMG layer: menus are added with small Z orders. */
	constexpr int32 OverlayZOrder = 10000;

	/** A blocking load arrives as one huge tick; clamping it keeps the fade visible instead of skipping it. */
	constexpr float MaxFadeStep = 1.f / 30.f;
}

bool UStdFlowSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UStdFlowSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::Tick));
	WorldInitializedHandle = FWorldDelegates::OnWorldInitializedActors.AddUObject(this, &ThisClass::HandleWorldInitialized);
	if (GEngine)
	{
		TravelFailureHandle = GEngine->OnTravelFailure().AddUObject(this, &ThisClass::HandleTravelFailure);
	}

	if (UStdProjectSettings::Get()->bFadeInOnStartup)
	{
		// Opaque from the start: the overlay is attached as soon as the first world exists, before its first frame.
		Alpha = 1.f;
		CoveredSince = FPlatformTime::Seconds();
		Progress.Reset(0.f);
		SetState(EStdFlowState::Loading);
		SetInputBlocked(true);
	}
}

void UStdFlowSubsystem::Deinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	FWorldDelegates::OnWorldInitializedActors.Remove(WorldInitializedHandle);
	if (GEngine)
	{
		GEngine->OnTravelFailure().Remove(TravelFailureHandle);
	}

	SetInputBlocked(false);
	RemoveOverlay();
	Super::Deinitialize();
}

bool UStdFlowSubsystem::TravelToLevel(TSoftObjectPtr<UWorld> Level)
{
	return TravelToLevelWithOptions(Level, FStdTravelOptions());
}

bool UStdFlowSubsystem::TravelToLevelWithOptions(TSoftObjectPtr<UWorld> Level, const FStdTravelOptions& Options)
{
	if (IsTransitioning())
	{
		UE_LOG(LogStdCore, Log, TEXT("TravelToLevel(%s) ignored: a transition is already running."), *Level.ToString());
		return false;
	}

	if (Level.IsNull())
	{
		UE_LOG(LogStdCore, Error, TEXT("TravelToLevel called with an empty map; nothing happens."));
		return false;
	}

	const FString PackageName = Level.ToSoftObjectPath().GetLongPackageName();
	if (!FPackageName::DoesPackageExist(PackageName))
	{
		UE_LOG(LogStdCore, Error, TEXT("TravelToLevel(%s): the map package '%s' does not exist; nothing happens."),
			*Level.ToString(), *PackageName);
		return false;
	}

	UE_LOG(LogStdCore, Log, TEXT("Travelling to %s (label '%s', covered at least %.2f s%s)."), *PackageName, *Options.Label.ToString(), Options.MinCoveredSeconds,
		Options.bMarkerRightToLeft ? TEXT(", the marker from right to left") : TEXT(""));
	PendingLevel = Level;
	Label = Options.Label;
	MinCoveredSeconds = FMath::Clamp(Options.MinCoveredSeconds, 0.f, 60.f);
	bMarkerRightToLeft = Options.bMarkerRightToLeft;
	bQuitAfterFadeOut = false;
	BeginFadeOut();
	return true;
}

bool UStdFlowSubsystem::ReturnToMainMenu()
{
	return TravelToLevel(UStdProjectSettings::Get()->MainMenuMap);
}

bool UStdFlowSubsystem::StartGameplay()
{
	return TravelToLevel(UStdProjectSettings::Get()->GameplayMap);
}

void UStdFlowSubsystem::QuitGame()
{
	if (IsTransitioning())
	{
		UE_LOG(LogStdCore, Log, TEXT("QuitGame ignored: a transition is already running."));
		return;
	}

	UE_LOG(LogStdCore, Log, TEXT("Quitting."));
	PendingLevel.Reset();
	bMarkerRightToLeft = false;
	bQuitAfterFadeOut = true;
	BeginFadeOut();
}

void UStdFlowSubsystem::BeginFadeOut()
{
	Progress.Reset(MinCoveredSeconds, bMarkerRightToLeft);
	EnsureOverlay();
	RefreshMarkerSheet();
	SetInputBlocked(true);
	SetState(EStdFlowState::FadingOut);
}

bool UStdFlowSubsystem::Tick(float DeltaTime)
{
	const UStdProjectSettings* Settings = UStdProjectSettings::Get();
	const float Step = FMath::Min(DeltaTime, StdFlow::MaxFadeStep);

	// Real time since the screen became fully covered; the same clock decides when the fade in may start.
	Progress.UpdateCovered(GetCoveredSeconds());

	switch (State)
	{
	case EStdFlowState::FadingOut:
		Alpha = Settings->FadeOutDuration > 0.f ? FMath::Min(Alpha + Step / Settings->FadeOutDuration, 1.f) : 1.f;
		if (Alpha >= 1.f)
		{
			CoveredSince = FPlatformTime::Seconds();
			HandleFadeOutFinished();
		}
		break;

	case EStdFlowState::Loading:
		if (FPlatformTime::Seconds() - StateStartTime > Settings->TravelTimeoutSeconds)
		{
			AbortTransition(FString::Printf(TEXT("the new map did not arrive within %.0f s"), Settings->TravelTimeoutSeconds));
		}
		break;

	case EStdFlowState::WaitingToFadeIn:
		FadeInDelayRemaining -= Step;
		if (CoverHolds.Num() > 0 && FPlatformTime::Seconds() - StateStartTime > Settings->TravelTimeoutSeconds)
		{
			UE_LOG(LogStdCore, Error, TEXT("Cover holds still active after %.0f s (%s); releasing them."), Settings->TravelTimeoutSeconds,
				*FString::JoinBy(CoverHolds, TEXT(", "), [](const FName& N) { return N.ToString(); }));
			CoverHolds.Reset();
		}
		UpdateReadyProgress();
		if (CanStartFadeIn())
		{
			UE_LOG(LogStdCore, Log, TEXT("Fading in after %.2f s covered (progress %.2f)."), GetCoveredSeconds(), Progress.GetBarFraction());
			// The covered time is over by now (CanStartFadeIn): the marker is at the right edge as the screen uncovers.
			Progress.Report(1.f);
			Progress.FinishCovered();
			SetState(EStdFlowState::FadingIn);
		}
		break;

	case EStdFlowState::FadingIn:
		Alpha = Settings->FadeInDuration > 0.f ? FMath::Max(Alpha - Step / Settings->FadeInDuration, 0.f) : 0.f;
		if (Alpha <= 0.f)
		{
			FinishTransition();
		}
		break;

	case EStdFlowState::Idle:
		break;
	}

	return true;
}

void UStdFlowSubsystem::HandleFadeOutFinished()
{
	UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;

	if (bQuitAfterFadeOut)
	{
		bQuitAfterFadeOut = false;
		SetState(EStdFlowState::Idle);
		UKismetSystemLibrary::QuitGame(World, nullptr, EQuitPreference::Quit, /*bIgnorePlatformRestrictions*/ false);
		return;
	}

	if (!World)
	{
		AbortTransition(TEXT("there is no world to travel from"));
		return;
	}

	SetState(EStdFlowState::Loading);
	UGameplayStatics::OpenLevelBySoftObjectPtr(World, PendingLevel);
}

void UStdFlowSubsystem::HandleWorldInitialized(const FActorsInitializedParams& Params)
{
	UWorld* World = Params.World;
	if (!World || !World->IsGameWorld() || World->GetGameInstance() != GetGameInstance())
	{
		return;
	}

	EnsureOverlay();

	if (CoverHolds.Num() > 0)
	{
		UE_LOG(LogStdCore, Log, TEXT("New map: clearing %d cover holds left by the previous world."), CoverHolds.Num());
		CoverHolds.Reset();
	}

	if (State == EStdFlowState::Loading)
	{
		Progress.Report(UStdProjectSettings::Get()->TransitionMapLoadedProgress);
		PendingLevel.Reset();
		FadeInDelayRemaining = UStdProjectSettings::Get()->FadeInDelay;
		SetState(EStdFlowState::WaitingToFadeIn);
	}
}

void UStdFlowSubsystem::HandleTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& ErrorString)
{
	if (State == EStdFlowState::Loading)
	{
		AbortTransition(FString::Printf(TEXT("travel failed (%s): %s"), ETravelFailure::ToString(FailureType), *ErrorString));
	}
}

void UStdFlowSubsystem::FinishTransition()
{
	if (State == EStdFlowState::FadingIn)
	{
		UE_LOG(LogStdCore, Log, TEXT("Transition finished."));
	}
	Alpha = 0.f;
	CoveredSince = -1.0;
	Label = FText::GetEmpty();
	MinCoveredSeconds = 0.f;
	bMarkerRightToLeft = false;
	SetState(EStdFlowState::Idle);
	SetInputBlocked(false);
}

void UStdFlowSubsystem::AbortTransition(const FString& Reason)
{
	UE_LOG(LogStdCore, Error, TEXT("Map transition aborted: %s. Removing the fade and unblocking input."), *Reason);
	PendingLevel.Reset();
	FinishTransition();
}

void UStdFlowSubsystem::SetState(EStdFlowState NewState)
{
	const bool bChanged = State != NewState;
	State = NewState;
	StateStartTime = FPlatformTime::Seconds();
	if (bChanged)
	{
		OnStateChanged.Broadcast(NewState);
	}
}

void UStdFlowSubsystem::AddCoverHold(FName Reason)
{
	CoverHolds.Add(Reason);
	UE_LOG(LogStdCore, Log, TEXT("Cover hold '%s' added (%d active)."), *Reason.ToString(), CoverHolds.Num());
	if (State == EStdFlowState::Idle || State == EStdFlowState::FadingIn)
	{
		CoverNow();
	}
}

void UStdFlowSubsystem::RemoveCoverHold(FName Reason)
{
	if (CoverHolds.Remove(Reason) > 0)
	{
		UE_LOG(LogStdCore, Log, TEXT("Cover hold '%s' removed after %.2f s covered (%d active)."), *Reason.ToString(), GetCoveredSeconds(), CoverHolds.Num());
		UpdateReadyProgress();
	}
}

void UStdFlowSubsystem::ReportTransitionProgress(float Fraction)
{
	if (!IsTransitioning())
	{
		UE_LOG(LogStdCore, Verbose, TEXT("ReportTransitionProgress(%.2f) ignored: no transition is running."), Fraction);
		return;
	}
	Progress.Report(Fraction);
}

void UStdFlowSubsystem::UpdateReadyProgress()
{
	// WaitingToFadeIn: the new map has arrived (or the screen was covered in place); with no hold left nothing is loading.
	if (State == EStdFlowState::WaitingToFadeIn && CoverHolds.Num() == 0)
	{
		Progress.Report(1.f);
	}
}

bool UStdFlowSubsystem::IsTransitionProgressBarShown() const
{
	return UStdProjectSettings::Get()->bTransitionProgressBar && IsOverlayVisible() && IsTransitioning();
}

bool UStdFlowSubsystem::IsTransitionMarkerShown() const
{
	return UStdProjectSettings::Get()->bTransitionMarker && Progress.HasMarker() && IsOverlayVisible() && IsTransitioning();
}

bool UStdFlowSubsystem::HasMarkerSheet() const
{
	return SheetBrush.GetResourceObject() != nullptr && !UStdProjectSettings::Get()->TransitionMarkerSheet.IsNull();
}

bool UStdFlowSubsystem::IsTransitionMarkerSheetShown() const
{
	return IsTransitionMarkerShown() && HasMarkerSheet();
}

int32 UStdFlowSubsystem::GetTransitionMarkerFrame() const
{
	return IsTransitionMarkerSheetShown() ? FStdTransitionLayout::SheetFrame(*UStdProjectSettings::Get(), Progress) : INDEX_NONE;
}

FStdTransitionLayout UStdFlowSubsystem::ComputeTransitionLayout(const FVector2f& ScreenSize) const
{
	// The same inputs the overlay's widget reads.
	return FStdTransitionLayout::Compute(*UStdProjectSettings::Get(), ScreenSize, IsTransitioning() ? Progress : FStdTransitionProgress(),
		IsTransitioning() ? Alpha : 0.f, HasMarkerSheet());
}

void UStdFlowSubsystem::RefreshMarkerSheet()
{
	const UStdProjectSettings* Settings = UStdProjectSettings::Get();
	const FSoftObjectPath Wanted = Settings->bTransitionMarker ? Settings->TransitionMarkerSheet : FSoftObjectPath();
	if (Wanted == LoadedSheet)
	{
		return;
	}
	LoadedSheet = Wanted;
	SheetBrush = FSlateBrush();
	if (!Wanted.IsNull())
	{
		if (UObject* Sheet = StdSettings::LoadSettingAsset(Wanted, TEXT("TransitionMarkerSheet"), TEXT("(empty: no sheet)")))
		{
			SheetBrush.SetResourceObject(Sheet);
			SheetBrush.ImageSize = Settings->TransitionMarkerSheetSize;
			SheetBrush.DrawAs = ESlateBrushDrawType::Image;
		}
	}
}

float UStdFlowSubsystem::GetCoveredSeconds() const
{
	return CoveredSince >= 0.0 && Alpha >= 1.f ? static_cast<float>(FPlatformTime::Seconds() - CoveredSince) : 0.f;
}

bool UStdFlowSubsystem::CanStartFadeIn() const
{
	return FadeInDelayRemaining <= 0.f && CoverHolds.Num() == 0 && GetCoveredSeconds() >= MinCoveredSeconds;
}

void UStdFlowSubsystem::CoverNow()
{
	EnsureOverlay();
	SetInputBlocked(true);
	if (Alpha < 1.f || CoveredSince < 0.0)
	{
		CoveredSince = FPlatformTime::Seconds();
		// A new covered period: whatever is held for is still loading.
		Progress.Reset(State == EStdFlowState::Idle ? 0.f : MinCoveredSeconds, State != EStdFlowState::Idle && bMarkerRightToLeft);
		RefreshMarkerSheet();
	}
	Alpha = 1.f;
	FadeInDelayRemaining = UStdProjectSettings::Get()->FadeInDelay;
	SetState(EStdFlowState::WaitingToFadeIn);
}

void UStdFlowSubsystem::EnsureOverlay()
{
	UGameViewportClient* ViewportClient = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr;
	if (!ViewportClient)
	{
		return;
	}

	if (Overlay.IsValid() && OverlayViewport.Get() == ViewportClient)
	{
		return;
	}

	RemoveOverlay();

	// The marker image, loaded once per overlay; no image (or one that does not load) draws a plain rectangle.
	const UStdProjectSettings* Settings = UStdProjectSettings::Get();
	MarkerBrush = FSlateBrush();
	if (Settings->bTransitionMarker && !Settings->TransitionMarkerImage.IsNull())
	{
		if (UObject* Image = StdSettings::LoadSettingAsset(Settings->TransitionMarkerImage, TEXT("TransitionMarkerImage"), TEXT("(empty: plain rectangle)")))
		{
			MarkerBrush.SetResourceObject(Image);
			MarkerBrush.ImageSize = Settings->TransitionMarkerSize;
			MarkerBrush.DrawAs = ESlateBrushDrawType::Image;
		}
	}

	TWeakObjectPtr<UStdFlowSubsystem> WeakThis(this);
	Overlay = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor_Lambda([WeakThis]()
		{
			return FSlateColor(WeakThis.IsValid() ? WeakThis->GetOverlayColor() : FLinearColor::Transparent);
		})
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(0.f)
		.Visibility_Lambda([WeakThis]()
		{
			return WeakThis.IsValid() && WeakThis->IsOverlayVisible() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
		})
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				MakeLabelWidget(
					TAttribute<FText>::CreateLambda([WeakThis]() { return WeakThis.IsValid() ? WeakThis->Label : FText::GetEmpty(); }),
					TAttribute<FSlateColor>::CreateLambda([WeakThis]() { return WeakThis.IsValid() ? WeakThis->GetLabelColor() : FSlateColor(FLinearColor::Transparent); }))
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SStdTransitionProgress)
				.Progress_Lambda([WeakThis]() { return WeakThis.IsValid() && WeakThis->IsTransitioning() ? WeakThis->Progress : FStdTransitionProgress(); })
				.Alpha_Lambda([WeakThis]() { return WeakThis.IsValid() && WeakThis->IsTransitioning() ? WeakThis->Alpha : 0.f; })
				.MarkerBrush(&MarkerBrush)
				.SheetBrush(&SheetBrush)
			]
		];

	ViewportClient->AddViewportWidgetContent(Overlay.ToSharedRef(), StdFlow::OverlayZOrder);
	OverlayViewport = ViewportClient;
}

TSharedRef<SWidget> UStdFlowSubsystem::MakeLabelWidget(const TAttribute<FText>& InText, const TAttribute<FSlateColor>& InColor)
{
	const UStdProjectSettings* Settings = UStdProjectSettings::Get();
	const float MaxWidth = FMath::Clamp(Settings->TransitionLabelMaxWidth, 0.f, 4000.f);
	return SNew(SBox)
		.Padding(FMargin(48.f, 0.f))
		.MaxDesiredWidth(MaxWidth > 0.f ? FOptionalSize(MaxWidth + 96.f) : FOptionalSize())
		[
			SNew(STextBlock)
			.Font(StdUIStyle::MakeFont(Settings->TransitionLabelFontSize))
			.Text(InText)
			.ColorAndOpacity(InColor)
			.Justification(ETextJustify::Center)
			// A fixed wrap width: wrapping to the allotted width would shrink frame after frame in the centred overlay.
			.WrapTextAt(MaxWidth)
		];
}

void UStdFlowSubsystem::RemoveOverlay()
{
	if (Overlay.IsValid())
	{
		if (UGameViewportClient* ViewportClient = OverlayViewport.Get())
		{
			ViewportClient->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}

void UStdFlowSubsystem::SetInputBlocked(bool bBlocked)
{
	if (!FSlateApplication::IsInitialized())
	{
		InputBlocker.Reset();
		return;
	}

	if (bBlocked && !InputBlocker.IsValid())
	{
		InputBlocker = MakeShared<FStdInputBlocker>();
		FSlateApplication::Get().RegisterInputPreProcessor(InputBlocker, 0);
	}
	else if (!bBlocked && InputBlocker.IsValid())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputBlocker);
		InputBlocker.Reset();
	}
}

FSlateColor UStdFlowSubsystem::GetLabelColor() const
{
	const UStdProjectSettings* Settings = UStdProjectSettings::Get();
	FLinearColor Color = Settings->TransitionLabelColor;
	if (Settings->bUseStyle && Settings->bTransitionUsesStyleAccent)
	{
		// The style's accent, at the alpha the label colour sets.
		const FLinearColor Accent = StdUIStyle::GetAccentColor();
		Color = FLinearColor(Accent.R, Accent.G, Accent.B, Color.A);
	}
	// The label is shown on the covered screen only, and goes before the fade in starts.
	Color.A *= (Alpha >= 1.f && State != EStdFlowState::FadingIn) ? 1.f : 0.f;
	return FSlateColor(Color);
}

FLinearColor UStdFlowSubsystem::GetOverlayColor() const
{
	FLinearColor Color = UStdProjectSettings::Get()->FadeColor;
	Color.A *= Alpha;
	return Color;
}
