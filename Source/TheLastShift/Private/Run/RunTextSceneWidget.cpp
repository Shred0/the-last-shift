// SPDX-License-Identifier: MIT

#include "Run/RunTextSceneWidget.h"

#include "Run/RunEndingWidget.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Components/Border.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RunTextSceneWidget)

#define LOCTEXT_NAMESPACE "TheLastShift"

void URunTextSceneWidget::Play(ERunSceneKind InKind, FName InSceneName, const TArray<FRunSceneLine>& InLines)
{
	Kind = InKind;
	SceneName = InSceneName;
	Lines = InLines;
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	CharsPerSecond = Settings->GetSceneCharsPerSecond();
	// The on-screen controls for going on and skipping, with the game's short UI labels.
	ContinueLabel = LOCTEXT("SceneContinue", "Continue");
	SkipLabel = LOCTEXT("SceneSkip", "Skip");
	SetShowControls(true);
	TArray<ESceneVoice> Voices;
	for (const FRunSceneLine& Line : Lines)
	{
		Voices.Add(Line.Voice);
	}
	TArray<FStdTextSceneEntry> NewEntries;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FRunSceneLine& Line = Lines[Index];
		FStdTextSceneEntry& Entry = NewEntries.AddDefaulted_GetRef();
		Entry.Text = FText::FromString(Line.Text);
		Settings->GetSceneVoiceColors(Line.Voice, Entry.TextColor, Entry.BackgroundColor);
		// Brief 27: the cut from the paradise's white to black (where the interruption's noise plays) fills with static.
		if (RunScenes::IsInterruptionLine(Voices, Index))
		{
			Entry.BackgroundEffect = EStdTextSceneEffect::Noise;
			Entry.EffectSeconds = Settings->GetStaticSeconds();
			Entry.EffectFadeSeconds = Settings->GetStaticFadeSeconds();
		}
	}
	OnEntryStarted.AddUniqueDynamic(this, &URunTextSceneWidget::HandleEntryStarted);
	OnSceneFinished.AddUniqueDynamic(this, &URunTextSceneWidget::HandleFinished);
	SetEntries(NewEntries);
	UE_LOG(LogScenes, Log, TEXT("%s: scene %s, %d lines at %.0f characters per second."), *GetName(), *SceneName.ToString(), Lines.Num(), CharsPerSecond);
	// Brief 62: the prologue's scene opens on the paradise's white alone, its ambience fading in; its first line starts once
	// the fade-in is done and its own wait has passed.
	bWaitingForFirstLine = false;
	FirstLineWaitElapsed = 0.f;
	FirstLineWaitSeconds = 0.f;
	if (RunScenes::IsPrologueScene(SceneName) && Lines.Num() > 0 && RunScenes::IsOnWhite(Lines[0].Voice))
	{
		FirstLineWaitSeconds = Settings->Audio.GetParadiseAmbienceFadeInSeconds() + Settings->GetPrologueFirstLineWaitSeconds();
	}
	if (FirstLineWaitSeconds > 0.f)
	{
		// StdCore's scene shows its entries only from StartScene: until then the screen holds the first entry's background
		// alone (no text, no controls; confirm does nothing with no entry, back skips).
		bWaitingForFirstLine = true;
		if (Border_Background)
		{
			Border_Background->SetBrushColor(NewEntries[0].BackgroundColor);
		}
		UE_LOG(LogScenes, Log, TEXT("%s: the white alone; the first line in %.2f s."), *GetName(), FirstLineWaitSeconds);
		if (URunSceneSubsystem* Scenes = URunSceneSubsystem::Get(this))
		{
			Scenes->NotifyWhiteShown(SceneName, this);
		}
		return;
	}
	StartScene();
}

void URunTextSceneWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bWaitingForFirstLine)
	{
		return;
	}
	if (IsFinished())
	{
		// Skipped while it waited: the scene has ended, its first line never starts.
		bWaitingForFirstLine = false;
		return;
	}
	// The screen's own clock (its tick, as its typing); a long first frame counts for a quarter of a second at most.
	FirstLineWaitElapsed += FMath::Clamp(InDeltaTime, 0.f, 0.25f);
	if (FirstLineWaitElapsed >= FirstLineWaitSeconds)
	{
		bWaitingForFirstLine = false;
		UE_LOG(LogScenes, Log, TEXT("%s: the first line starts after %.2f s of the white."), *GetName(), FirstLineWaitElapsed);
		StartScene();
	}
}

void URunTextSceneWidget::HandleEntryStarted(UStdTextSceneWidget* Screen, int32 Index)
{
	if (URunSceneSubsystem* Scenes = URunSceneSubsystem::Get(this); Scenes && Lines.IsValidIndex(Index))
	{
		Scenes->NotifyLineStarted(SceneName, Index, Lines[Index], this);
	}
}

void URunTextSceneWidget::HandleFinished(UStdTextSceneWidget* Screen, bool bInSkipped)
{
	UE_LOG(LogScenes, Log, TEXT("%s: scene %s %s at line %d of %d."), *GetName(), *SceneName.ToString(), bInSkipped ? TEXT("skipped") : TEXT("read through"),
		GetCurrentIndex() + 1, Lines.Num());
	bWaitingForFirstLine = false;
	if (URunSceneSubsystem* Scenes = URunSceneSubsystem::Get(this))
	{
		Scenes->NotifySceneFinished(SceneName, this, bInSkipped);
	}
	if (Kind == ERunSceneKind::Prologue)
	{
		// Read or skipped, the same: the prologue's maps when they are on, else the new run at once; the screen stays until
		// the travel covers it.
		URunSubsystem* Run = URunSubsystem::Get(this);
		if (!Run || !Run->StartNewGame())
		{
			UE_LOG(LogScenes, Warning, TEXT("%s: the new run was refused after the prologue; back to the main menu."), *GetName());
			CloseScreen();
		}
		return;
	}
	// An ending's text: the ending closes with it, and the main menu shows again.
	if (URunEndingWidget* Ending = Cast<URunEndingWidget>(GetParentScreen()))
	{
		Ending->CloseScreen();
	}
	else
	{
		CloseScreen();
	}
}

#undef LOCTEXT_NAMESPACE
