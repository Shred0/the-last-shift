// SPDX-License-Identifier: MIT

#include "UI/FlashlightHintWidget.h"

#include "Area/AreaExit.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "UI/StdUIStyle.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Debug/TestLidarCharacter.h"
#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Flow/StdFlowSubsystem.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanDirectorComponent.h"
#include "TextChannel/TextChannelComponent.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "UI/StdKeyPromptWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlashlightHintWidget)

namespace FlashlightHintImpl
{
	static const TCHAR* KindName(EKeyHintKind Kind)
	{
		switch (Kind)
		{
		case EKeyHintKind::StopTime: return TEXT("Stop hint");
		case EKeyHintKind::Scan: return TEXT("Scan hint");
		case EKeyHintKind::SkipLine: return TEXT("Skip line hint");
		default: return TEXT("Flashlight hint");
		}
	}
}

bool UFlashlightHintWidget::Initialize()
{
	const bool bSuperInitialized = Super::Initialize();
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Canvas"));
		WidgetTree->RootWidget = Canvas;

		Border_Hint = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Border_Hint"));
		Border_Hint->SetPadding(FMargin(12.f, 6.f));
		Canvas->AddChildToCanvas(Border_Hint);

		KeyPrompt = WidgetTree->ConstructWidget<UStdKeyPromptWidget>(UStdKeyPromptWidget::StaticClass(), TEXT("KeyPrompt"));
		Border_Hint->SetContent(KeyPrompt);
	}
	return bSuperInitialized;
}

void UFlashlightHintWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::HitTestInvisible);
	ApplyStyle();
	if (KeyPrompt)
	{
		KeyPrompt->SetInputAction(FlashlightAction);
		KeyPrompt->SetLabel(GetLabel());
	}
	bShown = true; // so that the first SetShown(false) applies
	SetShown(false);
	Refresh();
}

void UFlashlightHintWidget::NativeDestruct()
{
	UnbindEvents();
	Super::NativeDestruct();
}

void UFlashlightHintWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	Refresh();
}

void UFlashlightHintWidget::SetFlashlightAction(const UInputAction* InAction)
{
	SetAction(InAction);
}

void UFlashlightHintWidget::SetAction(const UInputAction* InAction)
{
	FlashlightAction = InAction;
	if (KeyPrompt)
	{
		KeyPrompt->SetInputAction(InAction);
	}
}

void UFlashlightHintWidget::SetKind(EKeyHintKind InKind)
{
	Kind = InKind;
	if (KeyPrompt)
	{
		KeyPrompt->SetLabel(GetLabel());
	}
}

FText UFlashlightHintWidget::GetLabel() const
{
	switch (Kind)
	{
	case EKeyHintKind::StopTime: return StopTimeLabel;
	case EKeyHintKind::Scan: return ScanLabel;
	case EKeyHintKind::SkipLine: return SkipLineLabel;
	default: return Label;
	}
}

void UFlashlightHintWidget::Activate()
{
	if (HintState != EFlashlightHintState::Idle)
	{
		return;
	}
	if (Kind == EKeyHintKind::SkipLine)
	{
		NotifyHeldByLines();
		return;
	}
	if (Kind != EKeyHintKind::Flashlight)
	{
		ActivateKeyHint(TEXT("asked for"));
		return;
	}
	HintState = IsOwnerFlashlightOn() ? EFlashlightHintState::Done : EFlashlightHintState::Active;
	UE_LOG(LogTheLastShift, Log, TEXT("Flashlight hint: %s."), HintState == EFlashlightHintState::Active ? TEXT("active") : TEXT("not needed, the flashlight is already on"));
	Refresh();
}

bool UFlashlightHintWidget::IsOwnerFlashlightOn() const
{
	const ATestLidarCharacter* Character = Cast<ATestLidarCharacter>(GetOwningPlayerPawn());
	return Character && Character->IsFlashlightOn();
}

void UFlashlightHintWidget::ApplyStyle()
{
	const int32 Size = FMath::Clamp(FontSize, 8, 48);
	if (KeyPrompt)
	{
		KeyPrompt->FontSize = Size;
		KeyPrompt->Color = TextColor;
		KeyPrompt->ApplyStyle();
	}
	if (Border_Hint)
	{
		// The panel's frame line and cut corner (StdCore's style) around the hint's own fill.
		Border_Hint->SetBrush(StdUIStyle::MakeBoxBrush(BackdropColor));
	}
	if (UCanvasPanelSlot* CanvasSlot = Border_Hint ? Cast<UCanvasPanelSlot>(Border_Hint->Slot) : nullptr)
	{
		CanvasSlot->SetAnchors(FAnchors(0.5f, 1.f));
		CanvasSlot->SetAlignment(FVector2D(0.5f, 1.f));
		CanvasSlot->SetAutoSize(true);
		CanvasSlot->SetPosition(FVector2D(0.f, -FMath::Clamp(BottomMargin, 0.f, 600.f)));
	}
}

void UFlashlightHintWidget::Refresh()
{
	if (IsDesignTime())
	{
		return;
	}
	if (Kind == EKeyHintKind::SkipLine)
	{
		RefreshSkipHint();
		return;
	}
	if (Kind != EKeyHintKind::Flashlight)
	{
		RefreshKeyHint();
		return;
	}
	if (HintState == EFlashlightHintState::Active && IsOwnerFlashlightOn())
	{
		HintState = EFlashlightHintState::Done;
		UE_LOG(LogTheLastShift, Log, TEXT("Flashlight hint: done, the flashlight is on."));
	}
	const UWorld* World = GetWorld();
	const UTimeStateSubsystem* TimeState = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	const bool bStill = TimeState && (TimeState->IsStopped() || TimeState->IsRunFrozen());
	SetShown(HintState == EFlashlightHintState::Active && !bStill);
}

// --- Brief 58: the Stop and Scan hints ---

bool UFlashlightHintWidget::IsKeyHintMap() const
{
	const UWorld* World = GetWorld();
	return World && URunSubsystem::GetActIndexOf(World) == 1 && !URunSubsystem::AreExitHoldAndHintsOffFor(World);
}

bool UFlashlightHintWidget::IsCovered() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return true;
	}
	const UTimeStateSubsystem* TimeState = World->GetSubsystem<UTimeStateSubsystem>();
	const UGameInstance* GameInstance = World->GetGameInstance();
	const UStdFlowSubsystem* Flow = GameInstance ? GameInstance->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	const URunSceneSubsystem* Scenes = GameInstance ? GameInstance->GetSubsystem<URunSceneSubsystem>() : nullptr;
	const UHomeStateSubsystem* Home = UHomeStateSubsystem::Get(World);
	return (TimeState && TimeState->IsRunFrozen()) || (Flow && Flow->IsTransitioning()) || (Scenes && Scenes->IsSceneScreenOpen()) || (Home && Home->IsRunLost());
}

void UFlashlightHintWidget::BindEvents()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!BoundTimeState.IsValid())
	{
		if (UTimeStateSubsystem* TimeState = World->GetSubsystem<UTimeStateSubsystem>())
		{
			TimeState->OnTimeStateChanged.AddUniqueDynamic(this, &UFlashlightHintWidget::HandleTimeStateChanged);
			BoundTimeState = TimeState;
		}
	}
	if (Kind == EKeyHintKind::Scan && !BoundDirector.IsValid())
	{
		const APawn* Pawn = GetOwningPlayerPawn();
		if (UScanDirectorComponent* Director = Pawn ? Pawn->FindComponentByClass<UScanDirectorComponent>() : nullptr)
		{
			Director->OnScanReady.AddUniqueDynamic(this, &UFlashlightHintWidget::HandleScanReady);
			BoundDirector = Director;
		}
	}
}

void UFlashlightHintWidget::UnbindEvents()
{
	if (UTimeStateSubsystem* TimeState = BoundTimeState.Get())
	{
		TimeState->OnTimeStateChanged.RemoveDynamic(this, &UFlashlightHintWidget::HandleTimeStateChanged);
	}
	BoundTimeState.Reset();
	if (UScanDirectorComponent* Director = BoundDirector.Get())
	{
		Director->OnScanReady.RemoveDynamic(this, &UFlashlightHintWidget::HandleScanReady);
	}
	BoundDirector.Reset();
}

void UFlashlightHintWidget::RefreshKeyHint()
{
	BindEvents();
	const UWorld* World = GetWorld();
	const UTimeStateSubsystem* TimeState = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	const bool bStopped = TimeState && TimeState->IsStopped();
	if (!IsKeyHintMap())
	{
		SetShown(false);
		return;
	}
	if (Kind == EKeyHintKind::StopTime)
	{
		if (bStopped && !bStoppedOnce)
		{
			bStoppedOnce = true;
		}
		if (HintState == EFlashlightHintState::Idle)
		{
			WatchStopRow();
		}
		if (HintState == EFlashlightHintState::Active && bStoppedOnce)
		{
			HintState = EFlashlightHintState::Done;
			UE_LOG(LogTheLastShift, Log, TEXT("Stop hint: done, the player stopped time."));
		}
		SetShown(HintState == EFlashlightHintState::Active && !bStopped && !IsCovered());
		return;
	}
	// The Scan hint: shown while Stopped once the scan is ready again (HandleScanReady), until a scan fired with the key.
	SetShown(HintState == EFlashlightHintState::Active && bStopped && !IsCovered());
}

void UFlashlightHintWidget::WatchStopRow()
{
	const APawn* Pawn = GetOwningPlayerPawn();
	const UTextChannelComponent* Channel = Pawn ? Pawn->FindComponentByClass<UTextChannelComponent>() : nullptr;
	const UHomeAIComponent* HomeAI = Pawn ? Pawn->FindComponentByClass<UHomeAIComponent>() : nullptr;
	if (!Channel || !HomeAI || !HomeAI->HasSaidAreaStart())
	{
		return;
	}
	if (!bTargetResolved)
	{
		bTargetResolved = true;
		const FName Row = UTheLastShiftSettings::Get()->StopHintRow;
		const UDataTable* Table = Channel->GetMessageTable();
		if (!Row.IsNone() && Table && Table->GetRowMap().Contains(Row))
		{
			TargetRow = Row;
		}
		else
		{
			const TArray<FName> Rows = UTextChannelComponent::FindRows(Table, ETextTrigger::AreaStart, 1);
			if (Rows.IsEmpty())
			{
				ActivateKeyHint(TEXT("area 1 has no AreaStart row"));
				return;
			}
			TargetRow = Rows.Last();
			UE_LOG(LogTheLastShift, Log, TEXT("Stop hint: no row %s in the message table: it waits for the last AreaStart row, %s."), *Row.ToString(), *TargetRow.ToString());
		}
	}
	if (Channel->GetCurrentRowName() == TargetRow)
	{
		bTargetSeen = true;
		if (Channel->IsCurrentTypedOut())
		{
			ActivateKeyHint(*FString::Printf(TEXT("%s typed out"), *TargetRow.ToString()));
		}
		return;
	}
	if (bTargetSeen)
	{
		ActivateKeyHint(*FString::Printf(TEXT("%s said"), *TargetRow.ToString()));
		return;
	}
	if (Channel->IsQueued(TargetRow))
	{
		bTargetQueuedSeen = true;
		return;
	}
	if (bTargetQueuedSeen)
	{
		// It left the queue without being shown (dropped at Silent): when it would have been said.
		ActivateKeyHint(*FString::Printf(TEXT("%s dropped when it would have been said"), *TargetRow.ToString()));
		return;
	}
	if (Channel->IsTypedOut())
	{
		// Never queued (refused by a full queue): once what was queued before it is said.
		ActivateKeyHint(*FString::Printf(TEXT("%s never queued, the rows before it said"), *TargetRow.ToString()));
	}
}

void UFlashlightHintWidget::ActivateKeyHint(const TCHAR* Why)
{
	if (HintState != EFlashlightHintState::Idle)
	{
		return;
	}
	if (Kind == EKeyHintKind::StopTime && bStoppedOnce)
	{
		HintState = EFlashlightHintState::Done;
		UE_LOG(LogTheLastShift, Log, TEXT("Stop hint: not shown (%s), the player has already stopped time."), Why);
		return;
	}
	HintState = EFlashlightHintState::Active;
	UE_LOG(LogTheLastShift, Log, TEXT("%s: active (%s)."), FlashlightHintImpl::KindName(Kind), Why);
	RefreshKeyHint();
}

void UFlashlightHintWidget::HandleScanReady()
{
	const UWorld* World = GetWorld();
	const UTimeStateSubsystem* TimeState = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	if (Kind != EKeyHintKind::Scan || HintState != EFlashlightHintState::Idle || !IsKeyHintMap() || !TimeState || !TimeState->IsStopped())
	{
		return;
	}
	ActivateKeyHint(TEXT("the scan is ready again while Stopped"));
}

void UFlashlightHintWidget::HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason)
{
	if (Kind == EKeyHintKind::StopTime && NewState == ETimeState::Stopped)
	{
		bStoppedOnce = true;
		RefreshKeyHint();
	}
	else if (Kind == EKeyHintKind::Scan && NewState == ETimeState::Normal && HintState == EFlashlightHintState::Active)
	{
		// Hidden at a Resume: shown again the next time the scan is ready while Stopped.
		HintState = EFlashlightHintState::Idle;
		UE_LOG(LogTheLastShift, Log, TEXT("Scan hint: hidden at the Resume, no scan fired with the key yet."));
		RefreshKeyHint();
	}
}

void UFlashlightHintWidget::NotifyScanFiredByKey()
{
	if (Kind != EKeyHintKind::Scan || HintState == EFlashlightHintState::Done || !IsKeyHintMap())
	{
		return;
	}
	HintState = EFlashlightHintState::Done;
	UE_LOG(LogTheLastShift, Log, TEXT("Scan hint: done, the player fired a scan with the key."));
	RefreshKeyHint();
}

// --- Brief 60: the Skip line hint ---

void UFlashlightHintWidget::NotifyHeldByLines()
{
	if (Kind != EKeyHintKind::SkipLine)
	{
		return;
	}
	const URunSubsystem* Run = URunSubsystem::Get(this);
	if (Run && Run->HasUsedSkipLine())
	{
		if (HintState != EFlashlightHintState::Done)
		{
			HintState = EFlashlightHintState::Done;
			UE_LOG(LogTheLastShift, Log, TEXT("Skip line hint: not shown, the player has already skipped a message with the key."));
		}
		RefreshSkipHint();
		return;
	}
	if (HintState == EFlashlightHintState::Idle)
	{
		HintState = EFlashlightHintState::Active;
		UE_LOG(LogTheLastShift, Log, TEXT("Skip line hint: active (the player is held while the channel still speaks)."));
	}
	RefreshSkipHint();
}

void UFlashlightHintWidget::RefreshSkipHint()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		SetShown(false);
		return;
	}
	const URunSubsystem* Run = URunSubsystem::Get(World);
	if (Run && Run->HasUsedSkipLine() && HintState != EFlashlightHintState::Done)
	{
		HintState = EFlashlightHintState::Done;
		UE_LOG(LogTheLastShift, Log, TEXT("Skip line hint: done, the player skipped a message with the key."));
	}
	if (HintState == EFlashlightHintState::Active && !AAreaExit::IsChannelSpeaking(World))
	{
		// Hidden once the channel has nothing left to say: shown again at the next hold.
		HintState = EFlashlightHintState::Idle;
		UE_LOG(LogTheLastShift, Log, TEXT("Skip line hint: hidden, the channel has nothing left to say."));
	}
	const UTimeStateSubsystem* TimeState = World->GetSubsystem<UTimeStateSubsystem>();
	const bool bStopped = TimeState && TimeState->IsStopped();
	const bool bShow = HintState == EFlashlightHintState::Active && !bStopped && !IsCovered() && !URunSubsystem::AreExitHoldAndHintsOffFor(World);
	if (bShow)
	{
		PlaceAboveOtherHints();
	}
	SetShown(bShow);
}

void UFlashlightHintWidget::PlaceAboveOtherHints()
{
	// Just above another of the pawn's hints shown under it (the flashlight's in the arrival, the Stop hint in area 1), so
	// that neither covers the other; in the hints' own place otherwise.
	float Raise = 0.f;
	if (const ATestLidarCharacter* Character = Cast<ATestLidarCharacter>(GetOwningPlayerPawn()))
	{
		for (const UFlashlightHintWidget* Other : { Character->GetFlashlightHint(), Character->GetStopHint(), Character->GetScanHint() })
		{
			const UBorder* OtherBorder = Other && Other != this && Other->IsShown() ? Other->GetHintBorder() : nullptr;
			if (OtherBorder)
			{
				Raise = FMath::Max(Raise, static_cast<float>(OtherBorder->GetDesiredSize().Y) + FMath::Clamp(StackGap, 0.f, 100.f));
			}
		}
	}
	if (FMath::IsNearlyEqual(Raise, RaisedBy, 0.5f))
	{
		return;
	}
	RaisedBy = Raise;
	if (UCanvasPanelSlot* CanvasSlot = Border_Hint ? Cast<UCanvasPanelSlot>(Border_Hint->Slot) : nullptr)
	{
		CanvasSlot->SetPosition(FVector2D(0.f, -(FMath::Clamp(BottomMargin, 0.f, 600.f) + RaisedBy)));
	}
}

void UFlashlightHintWidget::ResetForTests()
{
	HintState = EFlashlightHintState::Idle;
	bStoppedOnce = false;
	bTargetResolved = false;
	TargetRow = NAME_None;
	bTargetSeen = false;
	bTargetQueuedSeen = false;
	FirstShownReal = -1.0;
	SetShown(false);
	if (Kind == EKeyHintKind::SkipLine && RaisedBy != 0.f)
	{
		RaisedBy = 0.f;
		ApplyStyle();
	}
}

void UFlashlightHintWidget::SetShown(bool bInShown)
{
	if (bInShown == bShown)
	{
		return;
	}
	bShown = bInShown;
	if (bShown && FirstShownReal < 0.0)
	{
		FirstShownReal = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	}
	if (Border_Hint)
	{
		Border_Hint->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	}
}

FKey UFlashlightHintWidget::GetShownKey() const
{
	return bShown && KeyPrompt ? KeyPrompt->GetDisplayedKey() : FKey();
}

FString UFlashlightHintWidget::GetShownText() const
{
	if (!bShown)
	{
		return FString();
	}
	return FString::Printf(TEXT("[%s] %s"), KeyPrompt ? *KeyPrompt->GetKeyText().ToString() : TEXT("?"), *GetLabel().ToString());
}
