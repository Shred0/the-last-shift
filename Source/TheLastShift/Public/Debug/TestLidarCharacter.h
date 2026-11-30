// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Time/TimeState.h"
#include "TestLidarCharacter.generated.h"

class UCameraComponent;
class UInputAction;
class UInputMappingContext;
class AResidue;
class ULidarScanComponent;
class UResidueCollectCueWidget;
class UFlashlightHintWidget;
class UInteractPromptWidget;
class UScanCueWidget;
class UScanDirectorComponent;
class UHomeAIComponent;
class UTextChannelComponent;
class UTextChannelWidget;
class USpotLightComponent;
struct FInputActionValue;

/** Brief 54: the pawn travelled DistanceCm on the ground in this frame. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPawnWalked, float, DistanceCm);

/** Brief 63: the player's own key switched the flashlight, now on (bOn) or off. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnFlashlightSwitched, bool, bOn);

/**
 * Test harness pawn for the LidarScan spike (TestLidar map only).
 * First-person movement, toggleable flashlight, time stop toggle, scan requests through the scan director, the
 * scan-ready cue, and Interact: held near an Available residue while Stopped it collects (with the collect cue),
 * pressed near a power terminal it activates it; the Interact prompt shows its key where it applies; the flashlight hint
 * shows the Flashlight key when asked for (ShowFlashlightHint, the arrival only) until the flashlight is on. Input assets and
 * the cue widget class are assigned in BP_TestPawn. Carries the home AI's text channel (TextChannel, driven only by
 * HomeAI) and shows it with the text channel widget.
 */
UCLASS(Abstract)
class THELASTSHIFT_API ATestLidarCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ATestLidarCharacter();

	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void Tick(float DeltaSeconds) override;

	/**
	 * Brief 54: every frame the pawn travels on the ground (walking on a floor, never in the air, never standing still),
	 * the distance it travelled in that frame (its horizontal speed times the frame, so a teleport is no travel). The pawn
	 * knows nothing of what listens: the audio counts the engineer's steps from it.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Test|Movement")
	FOnPawnWalked OnWalked;

	/**
	 * Brief 63: the player's own key changed the flashlight's state (its new state). Only the key: a Stop putting it out, a
	 * Resume giving it back and a map's start announce nothing, and neither does the key where it does nothing (a map
	 * without the flashlight, while Stopped, behind the pause menu). The audio plays the switch's sound from it.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Test")
	FOnFlashlightSwitched OnFlashlightSwitched;

	/** The flashlight works in this map (its key toggles it). Set at BeginPlay from UTheLastShiftSettings::GetMapFlashlight. */
	UFUNCTION(BlueprintPure, Category = "Test")
	bool IsFlashlightAvailable() const { return bFlashlightAvailable; }

	/** The flashlight is lit. */
	UFUNCTION(BlueprintPure, Category = "Test")
	bool IsFlashlightOn() const;

	/** Gives the flashlight the values of UTheLastShiftSettings::Flashlight (BeginPlay, and again after a change for the session). */
	UFUNCTION(BlueprintCallable, Category = "Test")
	void ApplyFlashlightTuning();

	/**
	 * Starts the flashlight hint (UFlashlightHintWidget::Activate): the suit shows the Flashlight key until the flashlight
	 * is on. The arrival's hatch asks for it. False without a hint widget.
	 */
	UFUNCTION(BlueprintCallable, Category = "Test|UI")
	bool ShowFlashlightHint();

	/** The flashlight hint widget (null before the HUD is created or without a class). */
	UFUNCTION(BlueprintPure, Category = "Test|UI")
	UFlashlightHintWidget* GetFlashlightHint() const { return FlashlightHint; }

	/** Brief 58: the Stop hint (the flashlight hint's widget showing the Stop/Resume key; area 1 only). */
	UFUNCTION(BlueprintPure, Category = "Test|UI")
	UFlashlightHintWidget* GetStopHint() const { return StopHint; }

	/** Brief 58: the Scan hint (the flashlight hint's widget showing the Scan key; area 1 only). */
	UFUNCTION(BlueprintPure, Category = "Test|UI")
	UFlashlightHintWidget* GetScanHint() const { return ScanHint; }

	/** Brief 60: the Skip line hint (the flashlight hint's widget showing the Skip line key; every map). */
	UFUNCTION(BlueprintPure, Category = "Test|UI")
	UFlashlightHintWidget* GetSkipHint() const { return SkipHint; }

	/**
	 * Brief 60: the one place that answers a player held by lines still to be said: an area exit's wall walked into
	 * (AAreaExit) or a held door of the prologue walked up to (FHeldDoorWatch). While the channel has something still to say
	 * (AAreaExit::IsChannelSpeaking, the one rule) and the tests' switch is on (URunSubsystem::AreExitHoldAndHintsOff), the
	 * frame of the channel's box blinks (UTextChannelComponent::BlinkFrame: asked again while it blinks, it does not start
	 * over) and the Skip line hint is asked for. Returns whether the hold was answered; By names the asker, for the log.
	 */
	bool NotifyHeldByLines(const FString& By);

	/** Brief 60: the presses of the Skip line key in this map, and how many completed a typing or skipped a message. */
	int32 GetSkipLinePresses() const { return SkipLinePresses; }
	int32 GetSkipLineCompletions() const { return SkipLineCompletions; }
	int32 GetSkipLineSkips() const { return SkipLineSkips; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void PawnClientRestart() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<USpotLightComponent> Flashlight;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<ULidarScanComponent> LidarScan;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<UScanDirectorComponent> ScanDirector;

	/** The home AI's message queue. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<UTextChannelComponent> TextChannel;

	/** The one place that pushes to TextChannel and suspends it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Test")
	TObjectPtr<UHomeAIComponent> HomeAI;

	/** The flashlight at the start of a map; a prologue map decides it in the settings instead (UTheLastShiftSettings::GetMapFlashlight). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	bool bFlashlightOnAtStart = true;


	/** Scan-ready cue created for the local player (WBP_ScanCue). None = no cue. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Test|UI")
	TSubclassOf<UScanCueWidget> ScanCueClass;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UScanCueWidget> ScanCue;

	/** Hold-to-collect ring created for the local player. None = no cue. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Test|UI")
	TSubclassOf<UResidueCollectCueWidget> CollectCueClass;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UResidueCollectCueWidget> CollectCue;

	/** Interact prompt (the key and what it does) created for the local player. None = no prompt. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Test|UI")
	TSubclassOf<UInteractPromptWidget> InteractPromptClass;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UInteractPromptWidget> InteractPrompt;

	/** Flashlight hint (the key of the Flashlight action), hidden until ShowFlashlightHint. None = no hint. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Test|UI")
	TSubclassOf<UFlashlightHintWidget> FlashlightHintClass;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UFlashlightHintWidget> FlashlightHint;

	/** Brief 58: the Stop and Scan hints, of FlashlightHintClass (its kind set by the pawn). */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UFlashlightHintWidget> StopHint;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UFlashlightHintWidget> ScanHint;

	/** Brief 60: the Skip line hint, of FlashlightHintClass. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UFlashlightHintWidget> SkipHint;

	/** The home AI's text in a lower corner, created for the local player. None = not shown. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Test|UI")
	TSubclassOf<UTextChannelWidget> TextChannelWidgetClass;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Test|UI")
	TObjectPtr<UTextChannelWidget> TextChannelWidget;

	/**
	 * The mapping context of the actions below. StdCore adds it to the local player and registers it for rebinding
	 * (MappingContexts in Config/DefaultGame.ini), so its keys follow the Controls tab; the pawn never adds it itself.
	 * Read by tls.InputReport.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputMappingContext> InputMapping;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> MoveAction;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> LookAction;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> ScanAction;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> FlashlightAction;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> TimeStopAction;

	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> InteractAction;

	/** Brief 60: Skip line (R by default, in IMC_TestLidar): completes the message being typed, or skips one typed out. */
	UPROPERTY(EditDefaultsOnly, Category = "Test|Input")
	TObjectPtr<UInputAction> SkipLineAction;

private:
	void CreateScanCue();
	void OnMove(const FInputActionValue& Value);
	void OnLook(const FInputActionValue& Value);
	void OnScan();
	void OnToggleFlashlight();
	void OnToggleTimeStop();
	void OnInteractPressed();
	void OnInteractReleased();
	/** Brief 60: one press, one step of the channel (UTextChannelComponent::SkipStep), in Normal time only. */
	void OnSkipLine();

	int32 SkipLinePresses = 0;
	int32 SkipLineCompletions = 0;
	int32 SkipLineSkips = 0;

	/** UTimeStateSubsystem::IsRunFrozen of this pawn's world. */
	bool IsRunFrozen() const;

	UFUNCTION()
	void HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason);

	/** Flashlight state at the moment time was stopped, restored on Resume. */
	bool bFlashlightWasOnBeforeStop = false;

	bool bFlashlightAvailable = true;

	/** Residue being held for, between Interact pressed and released. */
	TWeakObjectPtr<AResidue> HeldResidue;

	/** Brief 54: where the pawn stood at the end of the last frame it was on the ground (its travel is the step from there). */
	FVector LastGroundLocation = FVector::ZeroVector;
	bool bHasLastGroundLocation = false;
};
