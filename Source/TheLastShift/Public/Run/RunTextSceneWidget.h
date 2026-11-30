// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Run/RunSceneSubsystem.h"
#include "UI/StdTextSceneWidget.h"
#include "RunTextSceneWidget.generated.h"

/** What a text scene of the run is, and so what follows it. */
UENUM(BlueprintType)
enum class ERunSceneKind : uint8
{
	/** Before area 1: the new run starts after it. */
	Prologue,
	/** An ending's text: the main menu follows it. */
	EndingText
};

/**
 * A text scene of the run on StdCore's text scene screen: the lines of URunSceneSubsystem::BuildScene, each in the
 * colours of its voice, typed at the settings' SceneCharsPerSecond. Every line that starts is reported to the scene
 * subsystem (OnSceneLineStarted, with its cue). When the scene ends, finished or skipped: a prologue starts the new run
 * (the screen stays until the travel covers it), an ending's text closes the ending and the main menu shows again.
 * The scene shows StdCore's two on-screen controls, labelled Continue and Skip.
 *
 * Brief 62: the prologue's scene (RunScenes::IsPrologueScene) whose first line is on the paradise's white opens on that white
 * alone: its first line starts Audio.ParadiseAmbienceFadeInSeconds + PrologueFirstLineWaitSeconds later, on the screen's own
 * clock (its tick). Until then no text shows, the confirm key and a click do nothing (StdCore's scene has no entry yet), back
 * skips the scene as always, and StdCore's on-screen controls are not shown (they show with an entry). The white's showing
 * is reported (URunSceneSubsystem::NotifyWhiteShown), and so is the scene's end (NotifySceneFinished).
 */
UCLASS()
class THELASTSHIFT_API URunTextSceneWidget : public UStdTextSceneWidget
{
	GENERATED_BODY()

public:
	/** Fills the screen with Lines of scene SceneName and starts it. */
	void Play(ERunSceneKind InKind, FName InSceneName, const TArray<FRunSceneLine>& InLines);

	UFUNCTION(BlueprintPure, Category = "Scenes")
	ERunSceneKind GetKind() const { return Kind; }

	UFUNCTION(BlueprintPure, Category = "Scenes")
	FName GetSceneName() const { return SceneName; }

	const TArray<FRunSceneLine>& GetLines() const { return Lines; }

	/** Brief 62: the screen shows the paradise's white and waits for its first line. */
	UFUNCTION(BlueprintPure, Category = "Scenes")
	bool IsWaitingForFirstLine() const { return bWaitingForFirstLine; }

	/** Brief 62: how long the first line waits after the white appears (0: it does not wait), and how long it has waited so far. */
	float GetFirstLineWaitSeconds() const { return FirstLineWaitSeconds; }
	float GetFirstLineWaitElapsed() const { return FirstLineWaitElapsed; }

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UFUNCTION()
	void HandleEntryStarted(UStdTextSceneWidget* Screen, int32 Index);

	UFUNCTION()
	void HandleFinished(UStdTextSceneWidget* Screen, bool bInSkipped);

	ERunSceneKind Kind = ERunSceneKind::Prologue;
	FName SceneName;
	TArray<FRunSceneLine> Lines;

	bool bWaitingForFirstLine = false;
	float FirstLineWaitSeconds = 0.f;
	float FirstLineWaitElapsed = 0.f;
};
