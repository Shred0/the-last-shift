// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Time/TimeState.h"
#include "FlashlightHintWidget.generated.h"

class UBorder;
class UInputAction;
class UScanDirectorComponent;
class UStdKeyPromptWidget;
class UTimeStateSubsystem;

/** Where the flashlight hint stands. */
UENUM(BlueprintType)
enum class EFlashlightHintState : uint8
{
	/** Not asked for in this map. */
	Idle,
	/** Asked for (Activate) and the flashlight still off: shown in Normal time. */
	Active,
	/** The flashlight was switched on: hidden for the rest of the map. */
	Done
};

/** Brief 58: which key a hint shows, and the rule of when it shows. */
UENUM(BlueprintType)
enum class EKeyHintKind : uint8
{
	/** The Flashlight key: the arrival's hint, as it always was. */
	Flashlight,
	/** The Stop/Resume key: area 1, after the row UTheLastShiftSettings::StopHintRow, until the first Stop. */
	StopTime,
	/** The Scan key: area 1, from the first end of a cooldown while Stopped, until the first scan fired with the key. */
	Scan
};

/**
 * Suit UI: the flashlight hint, bottom-centre above the Interact prompt: "[key] Flashlight". Shows the key bound to the
 * Flashlight action through StdCore's key prompt, so a remap shows at once. Hidden until Activate (the arrival's hatch asks
 * for it once the home AI's Light lines are typed out); then shown until the owning pawn's flashlight is on, and never
 * again in that map. While time is Stopped (the flashlight is locked off then) and behind the pause menu it is hidden and
 * stays active. The label is a short UI label, never story text. Never the scan colour. The tree is built in C++; the pawn
 * creates it and gives it the Flashlight action.
 *
 * Brief 58: the same widget shows the two other keys of the game, each at the moment it is first needed (its Kind): the
 * same place, the same look, the key bound to its action through StdCore's key prompt and its label beside it (one owner
 * for the three labels: this class). Both are area 1's only and saved nowhere: they start again with the map.
 * - StopTime: once the row named by UTheLastShiftSettings::StopHintRow is typed out on the channel (dropped at Silent or
 *   refused, when it would have been said; with no row of that key, once area 1's AreaStart rows are done; with none, at
 *   once); shown in Normal time until the player's first Stop in the map, never again; a Stop before it: never shown.
 * - Scan: at the first end of a cooldown while Stopped (the scan director's OnScanReady); shown while Stopped; hidden at a
 *   Resume and shown again at the next ready while Stopped, until the first scan the player fires with the key
 *   (NotifyScanFiredByKey), never again. The Stop's automatic first scan does not count.
 * Both are hidden behind the pause menu, under a travel screen or a text scene and once the run is lost, and switched off
 * (never shown) while the tests' switch is off (URunSubsystem::AreExitHoldAndHintsOff).
 */
UCLASS()
class THELASTSHIFT_API UFlashlightHintWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Flashlight action whose key the hint shows (the pawn's own). */
	UFUNCTION(BlueprintCallable, Category = "Flashlight Hint")
	void SetFlashlightAction(const UInputAction* InAction);

	/** Brief 58: the action whose key the hint shows (SetFlashlightAction for the flashlight's). */
	UFUNCTION(BlueprintCallable, Category = "Flashlight Hint")
	void SetAction(const UInputAction* InAction);

	/** Brief 58: which hint this is (before it is shown; the pawn sets it). */
	UFUNCTION(BlueprintCallable, Category = "Flashlight Hint")
	void SetKind(EKeyHintKind InKind);

	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	EKeyHintKind GetKind() const { return Kind; }

	/** Starts the hint (no-op unless Idle). If the flashlight is already on, it is Done at once and never shows. */
	UFUNCTION(BlueprintCallable, Category = "Flashlight Hint")
	void Activate();

	/** Brief 58, the Scan hint: the player fired a scan with the key: done for the rest of the map. */
	UFUNCTION(BlueprintCallable, Category = "Flashlight Hint")
	void NotifyScanFiredByKey();

	/** Brief 58, tests only: the hint as at the start of the map (Idle, nothing seen, no Stop). */
	void ResetForTests();

	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	EFlashlightHintState GetHintState() const { return HintState; }

	/** The hint is on screen now. */
	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	bool IsShown() const { return bShown; }

	/** The key the hint shows (invalid while hidden). */
	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	FKey GetShownKey() const;

	/** The line as shown, the key in brackets ("[F] Flashlight"); empty while hidden. */
	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	FString GetShownText() const;

	/** Real-time seconds of the first frame it was shown (-1 before). */
	double GetFirstShownRealSeconds() const { return FirstShownReal; }

	/** Brief 58: the hint's panel (tests measure where it stands). */
	UBorder* GetHintBorder() const { return Border_Hint; }

	/** Brief 58: the label shown beside the key for this hint's kind. */
	UFUNCTION(BlueprintPure, Category = "Flashlight Hint")
	FText GetLabel() const;

	/** Distance of the hint's bottom edge from the bottom of the screen (above the Interact prompt). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint", meta = (ClampMin = "0.0", ClampMax = "600.0"))
	float BottomMargin = 190.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint", meta = (ClampMin = "8", ClampMax = "48"))
	int32 FontSize = 18;

	/** Colour of the key cap and label. Not the scan colour. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint")
	FLinearColor TextColor = FLinearColor(0.85f, 0.85f, 0.85f, 0.9f);

	/** Panel behind the hint, so it stays readable over a lit surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint")
	FLinearColor BackdropColor = FLinearColor(0.f, 0.f, 0.f, 0.6f);

	/** After the key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint|Labels")
	FText Label = NSLOCTEXT("TheLastShift", "HintFlashlight", "Flashlight");

	/** Brief 58: after the Stop/Resume key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint|Labels")
	FText StopTimeLabel = NSLOCTEXT("TheLastShift", "HintStopTime", "Stop time");

	/** Brief 58: after the Scan key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flashlight Hint|Labels")
	FText ScanLabel = NSLOCTEXT("TheLastShift", "HintScan", "Scan");

	virtual bool Initialize() override;

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Flashlight Hint")
	TObjectPtr<UBorder> Border_Hint;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Flashlight Hint")
	TObjectPtr<UStdKeyPromptWidget> KeyPrompt;

private:
	void ApplyStyle();
	void Refresh();
	void SetShown(bool bInShown);
	bool IsOwnerFlashlightOn() const;

	/** Brief 58: the rules of the Stop and Scan hints, every frame. */
	void RefreshKeyHint();
	/** The Stop hint's watch of the channel (Idle only). */
	void WatchStopRow();
	/** Idle -> Active for the Stop and Scan hints (Done at once for the Stop hint after a Stop), logged. */
	void ActivateKeyHint(const TCHAR* Why);
	/** Area 1, and the tests' switch on. */
	bool IsKeyHintMap() const;
	/** The pause menu, a travel screen, a text scene or the run lost. */
	bool IsCovered() const;
	void BindEvents();
	void UnbindEvents();

	UFUNCTION()
	void HandleScanReady();

	UFUNCTION()
	void HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason);

	UPROPERTY(Transient)
	TObjectPtr<const UInputAction> FlashlightAction;

	EKeyHintKind Kind = EKeyHintKind::Flashlight;
	EFlashlightHintState HintState = EFlashlightHintState::Idle;
	bool bShown = false;
	double FirstShownReal = -1.0;

	TWeakObjectPtr<UScanDirectorComponent> BoundDirector;
	TWeakObjectPtr<UTimeStateSubsystem> BoundTimeState;
	/** The Stop hint: a Stop happened in this map; the row it waits for (resolved once the AreaStart rows are pushed). */
	bool bStoppedOnce = false;
	bool bTargetResolved = false;
	FName TargetRow;
	bool bTargetSeen = false;
	bool bTargetQueuedSeen = false;
};
