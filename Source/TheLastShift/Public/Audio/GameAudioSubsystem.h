// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Flow/StdFlowSubsystem.h"
#include "Narrative/NarrativeRows.h"
#include "Run/TheLastShiftSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "TextChannel/TextChannelComponent.h"
#include "Containers/Ticker.h"
#include "Time/TimeState.h"
#include "GameAudioSubsystem.generated.h"

class AActor;
class AChamberBattery;
class UAudioComponent;
class ALogTerminal;
class APowerTerminal;
class UScanDirectorComponent;
class UStdTextSceneWidget;
class UWorld;
struct FActorsInitializedParams;

THELASTSHIFT_API DECLARE_LOG_CATEGORY_EXTERN(LogGameAudio, Log, All);

/** One request for a sound, as the audio recorded it (for the tests: what was asked, where and at which pitch). */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FGameSoundRequest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	EGameSound Sound = EGameSound::Scan;

	/** From a place in the world (doors, hatches, terminals); false: the suit's (or the menu's music). */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	bool bInWorld = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	float Pitch = 1.f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	float Volume = 1.f;

	/** Brief 54: the low-pass filter the sound plays through, Hz (0: none; a step while Stopped). */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	float LowPassHz = 0.f;

	/** Brief 54: a creak: which of the Creaks was drawn (0-based); -1 for every other sound. */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	int32 Variant = -1;

	/** The slot had a sound and it was asked to play (false: an empty slot, nothing played). */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	bool bHadSound = false;

	/** Music only: a request to stop (fade out) instead of to play. */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	bool bStop = false;

	/** What asked: the actor, the voice, the scene and line, the exit reason. */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	FString Source;

	/** The map, without the PIE prefix. */
	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	FString Map;

	UPROPERTY(BlueprintReadOnly, Category = "Audio")
	double RealSeconds = 0.0;
};

/**
 * The one place of the game that plays sounds (Brief 24). It listens to the events of the game's systems, which know
 * nothing of sound, and plays the slot of UTheLastShiftSettings::Audio (the one owner of every sound and its volume):
 *
 * - The scan director of each world: every scan's start (Scan), the end of a cooldown (ScanReady), every exit from
 *   stopped time, exactly one sound: Slip when it jumps (Jumped, RewoundAndJumped, or Resumed with the entity's graze:
 *   AEntity::RecordStopExit then WasLastExitGraze, as UHomeStateSubsystem does), TimeResume otherwise (a Resume, a
 *   rewind without a jump; in a map with no entity a Resume is TimeResume). The time state: every Stop (TimeStop).
 * - Doors, hatches and terminals, from where they stand, fading over WorldFalloffCm: every motion of a door or
 *   hatch is a timed motion (Brief 45, and since Brief 46 every ADoorDevice too: Motion, pitch 1 for an ADoorDevice, HatchPitch for APrologueSlidingPanel and
 *   APrologueHatch: one looping sound asked for once at the motion's start, faded in over MotionFadeInSeconds, never asked
 *   for again while the motion lasts, faded out over MotionFadeOutSeconds at OnMotionEnded or when the motion reverses),
 *   APowerTerminal::OnAnyActivated and ALogTerminal::OnRead (Terminal).
 * - The suit's: AResidue::OnCollected (Energy), ATestLidarCharacter::OnFlashlightSwitched (Brief 63: FlashlightOn or
 *   FlashlightOff, once each time the player's own key switches it; nothing when the game does), UTextChannelComponent::OnTypingStarted (Line), the text scenes' lines
 *   (Line) and their first change from the paradise's white to black (Interruption, once in a scene). Brief 35: the
 *   interruption's noise lasts as long as the static at that cut: it starts with it at its volume, is held (Brief 45: one
 *   sound made to loop, played once and never again) for the static's StaticSeconds and fades out with the static's own fade over StaticFadeSeconds (its volume
 *   follows the static's strength, read from the text scene screen: UStdTextSceneWidget::GetEffectOpacity), and stops
 *   with it whenever the static ends early (the next line, the scene skipped or closed).
 * - The main menu's music (MenuMusic, through StdCore's music subsystem): on while the main menu map shows its menu, off
 *   (faded over MusicFadeOutSeconds) when a text scene's screen opens over it (the opening scene, the ending), when a
 *   travel leaves it, and in every other map.
 *
 * - Brief 54: a motion's sound is held with its motion: at a Stop every motion sound playing fades out over
 *   MotionFadeOutSeconds, and at the return to Normal time the same component is played again, faded in over
 *   MotionFadeInSeconds, until the motion ends (no second request). The engineer's steps (Step): the pawn announces its
 *   travel on the ground (ATestLidarCharacter::OnWalked), one step every StepStrideCm, never while the pause menu, a travel
 *   screen or a scene holds the game, its pitch and volume drawn within their spreads, muffled while Stopped
 *   (StepStoppedVolume, a low-pass at StepStoppedLowPassHz); the suit's. The creaks (Creak): while the pawn stands in an
 *   open segment of an area (the area's floor rectangles: AAreaInfo::FindFloorRect, bOpen), in Normal time, one of the
 *   Creaks every wait drawn between CreakMinSeconds and CreakMaxSeconds of the run's clock, from a point CreakNearM to
 *   CreakFarM away in any direction, fading over CreakFalloffCm; faded out at a Stop and never taken up again. Their draws
 *   are the subsystem's own streams. SetStepsAndCreaksOff keeps them out of the tests' runs.
 * - Brief 36B: the battery's hall's hum (ChamberHum), one of the game's two ambiences (the creaks are the other): one looping sound asked for once when a map
 *   with the hall's battery (AChamberBattery) begins, from the battery's place, at full level within ChamberHumFullRadiusCm
 *   and falling to nothing over ChamberHumFalloffCm beyond it. Every frame it follows what the battery announces: its
 *   level (volume and pitch between the Hum values), the time state (out over ChamberHumFadeSeconds at a Stop, back the
 *   same way at the return to Normal time) and the aftermath of the choice (Open: volume and pitch sinking to nothing with
 *   the glow; Inject: rising past their full values by AftermathSurge). Behind the pause menu it pauses with the game.
 * - Brief 62: the paradise's ambience (ParadiseAmbience), one looping sound, the suit's, under the prologue's scene only
 *   (RunScenes::IsPrologueScene): asked for once at the instant the scene first shows the paradise's white (the screen's
 *   white before its first line, URunSceneSubsystem::OnSceneWhiteShown, or a line of it on the white), at level 0, faded in
 *   to its slot's volume over ParadiseAmbienceFadeInSeconds; stopped over ParadiseAmbienceCutSeconds at the instant the
 *   interruption's noise is asked for (just before it), and never again under that screen; stopped over
 *   ParadiseAmbienceFadeOutSeconds with its scene when the scene ends before the interruption (skipped, closed, its screen
 *   gone); at once when its world goes.
 * The effects play in StdCore's SFX sound class and are no UI sounds: they pause with the game behind the pause menu.
 * An empty slot plays nothing and logs nothing. Every request is recorded (GetRecord) for the tests.
 */
UCLASS()
class THELASTSHIFT_API UGameAudioSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UGameAudioSubsystem* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Plays Sound as the suit's: the same wherever the player stands. */
	UFUNCTION(BlueprintCallable, Category = "Audio")
	void PlaySound(EGameSound Sound, const FString& Source);

	/** Plays Sound from Location in the current world, fading over WorldFalloffCm, at Pitch. */
	UFUNCTION(BlueprintCallable, Category = "Audio")
	void PlaySoundAt(EGameSound Sound, FVector Location, float Pitch, const FString& Source);

	/** The menu's music is wanted now (the main menu map shows its menu, no scene over it, not leaving). */
	UFUNCTION(BlueprintPure, Category = "Audio")
	bool IsMusicOn() const { return bMusicOn; }

	/** Every request since the last ClearRecord, oldest first (at most MaxRecord: the oldest are dropped). */
	const TArray<FGameSoundRequest>& GetRecord() const { return Record; }

	/** Requests dropped from the front of the record since the last ClearRecord (so that indices stay comparable). */
	int32 GetRecordOffset() const { return RecordOffset; }

	void ClearRecord();

	/** Requests of Sound (music stops excluded) recorded from absolute index From (GetRecordOffset() + index) on. */
	int32 CountRequests(EGameSound Sound, int32 From = 0) const;

	/** Absolute index of the next request to be recorded. */
	int32 GetRecordEnd() const { return RecordOffset + Record.Num(); }

	/** The request at absolute index Index, or null when dropped or not recorded yet. */
	const FGameSoundRequest* GetRequest(int32 Index) const;

	static constexpr int32 MaxRecord = 4096;

	/** The sound of Mover's timed motion, while it is held (from the motion's start to the end of its fade); null otherwise. */
	UAudioComponent* GetMotionSound(const AActor* Mover) const;

	/** Mover's timed motion sound is playing now. */
	bool IsMotionSoundPlaying(const AActor* Mover) const;

	/** Times the sound of Mover's current or last timed motion was asked to play: 1 (Brief 45: it loops, never played again). */
	int32 GetMotionPlays(const AActor* Mover) const { return MotionPlays.FindRef(Mover); }

	/** Brief 35: the interruption's noise is held now (from the static's start to the end of its fade, or until it ends early). */
	bool IsInterruptionHeld() const { return bInterruptionHeld; }

	/** Brief 35: the interruption's noise is playing now. */
	bool IsInterruptionPlaying() const;

	/** Brief 35: times the current or last interruption's noise was asked to play: 1 (Brief 45: it loops, never played again). */
	int32 GetInterruptionPlays() const { return InterruptionPlays; }

	/** Brief 45: the interruption's noise's one component while it is held (null otherwise or with an empty slot). */
	UAudioComponent* GetInterruptionComponent() const { return InterruptionSound; }

	/** Brief 35: the share of its slot's volume the interruption's noise plays at now (the static's strength). */
	float GetInterruptionShare() const { return InterruptionShare; }

	/** Brief 62: the paradise's ambience is held now (from its ask to its stop; its fade out follows). */
	bool IsParadiseAmbienceHeld() const { return bAmbienceHeld; }

	/** Brief 62: the paradise's ambience's component is playing now (fading out included). */
	bool IsParadiseAmbiencePlaying() const;

	/** Brief 62: the paradise's ambience's component while it is held (null otherwise or with an empty slot). */
	UAudioComponent* GetParadiseAmbienceComponent() const { return AmbienceSound; }

	/**
	 * Brief 62: the level the paradise's ambience plays at now, on the audio's clock (real time): 0 at the ask, rising linearly
	 * to its slot's volume over ParadiseAmbienceFadeInSeconds; after a stop falling to 0 over the stop's fade.
	 */
	float GetParadiseAmbienceLevel() const;

	/** Brief 62: times the paradise's ambience was asked for since the game instance began. */
	int32 GetParadiseAmbienceStarts() const { return AmbienceStarts; }

	/** Brief 62: the fade of the last stop (ParadiseAmbienceCutSeconds at the static, ParadiseAmbienceFadeOutSeconds with the scene, 0 at once). */
	float GetParadiseAmbienceLastStopFade() const { return AmbienceStopFade; }

	/** Brief 36B: the hall's hum: its component while the hall's map shows (null otherwise or with an empty slot). */
	UAudioComponent* GetHumComponent() const { return HumSound; }

	/** Brief 36B: the hum is playing now (it plays on, silent, while Stopped). */
	bool IsHumPlaying() const;

	/** Brief 36B: the volume multiplier and pitch the hum is given now, and its fade share (0 while Stopped, 1 in Normal time). */
	float GetHumVolume() const { return HumVolume; }
	float GetHumPitch() const { return HumPitch; }
	float GetHumFade() const { return HumFade; }

	/** Brief 36B: times the hum was asked for since the game instance began (once a hall). */
	int32 GetHumStarts() const { return HumStarts; }

	/** Brief 54: Mover's motion sound is held by a Stop (faded out at the Stop, taken up again at the return to Normal time). */
	bool IsMotionSoundHeldByStop(const AActor* Mover) const { return StopHeldMovers.Contains(Mover); }

	/**
	 * Brief 54: switches the steps and the creaks off (or back on) for this game instance: no step and no creak is asked
	 * for while off, and a creak playing stops. The one place that keeps them out of the tests' runs uses it (the tls.*
	 * hook, Debug/ScanRevealDebugCommands.cpp); tls.Audio.Live brings them back.
	 */
	void SetStepsAndCreaksOff(bool bOff, const FString& Why);
	bool AreStepsAndCreaksOff() const { return bStepsAndCreaksOff; }

	/** Brief 54: the travel on the ground counted toward the next step. */
	float GetStepTravelCm() const { return StepTravelCm; }

	/** Brief 54: the last step's component while it plays (its filter is the live value). */
	UAudioComponent* GetLastStepComponent() const { return LastStepSound.Get(); }

	/** Brief 54: the pawn stands in an open segment of an area now (as last read). */
	bool IsInOpenSegment() const { return bInOpenSegment; }

	/** Brief 54: the wait drawn before the next creak, and the run's Normal time counted toward it. */
	float GetCreakWaitSeconds() const { return CreakWaitSeconds; }
	float GetCreakElapsedSeconds() const { return CreakElapsedSeconds; }

	/** Brief 54: the creaks playing now (fading out included). */
	int32 GetCreaksPlaying() const;

	/** Brief 54: the creaks' components still alive (for the tests: playing or fading). */
	TArray<UAudioComponent*> GetCreakComponents() const;

	/**
	 * Brief 54, for the loops' measure (tls.Audio.Record): plays Sound's slot as the suit's at Pitch and returns its
	 * component, which the caller stops (null for an empty slot). Recorded like every request.
	 */
	UAudioComponent* PlayProbe(EGameSound Sound, float Pitch, const FString& Source);

private:
	void HandleWorldInitializedActors(const FActorsInitializedParams& Params);
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	void HandleWorldBeganPlay(UWorld* World);
	void HandleActorSpawned(AActor* Actor);
	void BindActor(AActor* Actor);
	bool IsOurWorld(const UWorld* World) const;
	UWorld* CurrentWorld() const;

	void HandleDirectorBeganPlay(UScanDirectorComponent* Director);
	void HandleDirectorEndingPlay(UScanDirectorComponent* Director);
	void HandleAnyTerminalActivated(APowerTerminal* Terminal, int32 Cost);

	UFUNCTION()
	void HandleScanStarted(int32 ScanIndex, float Timestamp);

	UFUNCTION()
	void HandleScanReady();

	UFUNCTION()
	void HandleStopExited(EStopExitReason Reason, float StoppedSeconds);

	UFUNCTION()
	void HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason);

	UFUNCTION()
	void HandleMotionStarted(AActor* Mover, bool bOpening, bool bTimed);

	UFUNCTION()
	void HandleMotionEnded(AActor* Mover);

	/** A motion sound finished (faded out; or, while held, a sound wave that does not loop: warned, never played again). */
	void HandleMotionSoundFinished(UAudioComponent* Component);

	/** Stops Mover's held sound: faded over FadeSeconds (0: at once), recorded as a stop with Why. */
	void ReleaseMotionSound(AActor* Mover, float FadeSeconds, const TCHAR* Why);

	/** Creates the component of a sound (not yet playing; null for an empty slot or no audio device). */
	UAudioComponent* CreateSoundComponent(EGameSound Sound, const FVector* Location, float Pitch, FGameSoundRequest& Request);

	UFUNCTION()
	void HandleLogRead(ALogTerminal* Terminal);

	UFUNCTION()
	void HandleResidueCollected();

	/** Brief 63: the player's own key switched the flashlight: FlashlightOn or FlashlightOff, once. */
	UFUNCTION()
	void HandleFlashlightSwitched(bool bOn);

	UFUNCTION()
	void HandleTypingStarted(FName RowName, ETextVoice Voice, bool bRestart);

	UFUNCTION()
	void HandleSceneLineStarted(FName Scene, int32 Index, ESceneVoice Voice, FName Cue);

	UFUNCTION()
	void HandleSceneScreenChanged(FName Scene, bool bOpen);

	/** Brief 62: the prologue's scene shows the paradise's white before its first line: the paradise's ambience starts. */
	UFUNCTION()
	void HandleSceneWhiteShown(FName Scene, UStdTextSceneWidget* Screen);

	/** Brief 62: a scene ended (read through, skipped): the paradise's ambience under it stops with it. */
	UFUNCTION()
	void HandleSceneFinished(FName Scene, UStdTextSceneWidget* Screen, bool bSkipped);

	/** Brief 62: asks for the paradise's ambience under Screen (once a screen), faded in from 0. */
	void StartParadiseAmbience(UStdTextSceneWidget* Screen, const FString& Source);

	/** Brief 62: follows the ambience's screen every frame: its screen gone stops it with the scene's fade. */
	bool TickParadiseAmbience(float DeltaSeconds);

	/** Brief 62: stops the paradise's ambience over FadeSeconds (0: at once), recorded as a stop with Why. */
	void ReleaseParadiseAmbience(float FadeSeconds, const TCHAR* Why);

	UFUNCTION()
	void HandleFlowStateChanged(EStdFlowState NewState);

	/** Starts or stops the menu's music to match the state now. */
	void UpdateMusic(const TCHAR* Why);

	/** Brief 35: holds the interruption's noise with the static of Screen's line Index (its sound already asked for). */
	void HoldInterruption(UStdTextSceneWidget* Screen, int32 Index, const FString& Source);

	/** Brief 35: follows the static every frame: its strength sets the noise's volume; its end, or the line's, stops it. */
	bool TickInterruption(float DeltaSeconds);

	/** Brief 35: a held interruption's noise finished before the static (a sound wave that does not loop): warned, never played again. */
	void HandleInterruptionFinished(UAudioComponent* Component);

	/** Brief 35: stops the interruption's noise (recorded as a stop with Why). */
	void ReleaseInterruption(const TCHAR* Why);

	/** Brief 54: the pawn travelled DistanceCm on the ground: counts the stride and plays the steps. */
	UFUNCTION()
	void HandleWalked(float DistanceCm);

	/** Brief 54: one step, the suit's, at its drawn pitch and volume, muffled while Stopped. */
	void PlayStep();

	/** Brief 54: follows the pawn every frame: in an open segment of an area, in Normal time, a creak at the end of each wait. */
	bool TickCreaks(float DeltaSeconds);
	void PlayCreak(const FVector& PawnLocation);
	void FadeOutCreaks(float FadeSeconds, const TCHAR* Why);

	/** Brief 54: at a Stop every motion's sound playing fades out; at the return to Normal time it is taken up again. */
	void HoldMotionSoundsForStop();
	void TakeUpMotionSoundsAfterStop();

	/** Brief 36B: starts the hall's hum from Battery's place (recorded once), and follows the battery every frame. */
	void StartHum(AChamberBattery* Battery);
	bool TickHum(float DeltaSeconds);
	void StopHum(const TCHAR* Why);

	/** The world is the main menu map (StdCore's MainMenuMap). */
	static bool IsMenuWorld(const UWorld* World);

	FGameSoundRequest& AddRequest(EGameSound Sound, const FString& Source);

	TArray<FGameSoundRequest> Record;
	int32 RecordOffset = 0;

	FDelegateHandle InitializedActorsHandle;
	FDelegateHandle WorldCleanupHandle;
	FDelegateHandle DirectorBeganHandle;
	FDelegateHandle DirectorEndingHandle;
	FDelegateHandle TerminalHandle;
	TMap<TWeakObjectPtr<UWorld>, FDelegateHandle> SpawnHandles;
	TMap<TWeakObjectPtr<UWorld>, FDelegateHandle> BeginPlayHandles;

	/** The current text scene: whether its last line was on the paradise's white, and whether it was interrupted. */
	FName SceneName;
	bool bSceneLastWhite = false;
	bool bSceneInterrupted = false;

	/** Brief 35: the interruption's noise held with the static: its component, the screen and line it follows, its plays. */
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> InterruptionSound;
	TWeakObjectPtr<UStdTextSceneWidget> InterruptionScreen;
	int32 InterruptionIndex = INDEX_NONE;
	int32 InterruptionPlays = 0;
	float InterruptionShare = 0.f;
	float InterruptionVolume = 1.f;
	double InterruptionStartReal = 0.0;
	bool bInterruptionHeld = false;
	FTSTicker::FDelegateHandle InterruptionTicker;

	bool bMusicOn = false;

	/** Brief 62: the paradise's ambience: its component while held, the screen it plays under, its clock and its stop. */
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AmbienceSound;
	TWeakObjectPtr<UAudioComponent> AmbienceFading;
	TWeakObjectPtr<UStdTextSceneWidget> AmbienceScreen;
	/** The screen the ambience last played under: it never starts again under the same screen. */
	TWeakObjectPtr<UStdTextSceneWidget> AmbienceDoneScreen;
	bool bAmbienceHeld = false;
	float AmbienceVolume = 1.f;
	float AmbienceFadeIn = 0.f;
	double AmbienceStartReal = 0.0;
	double AmbienceStopReal = 0.0;
	float AmbienceStopFade = 0.f;
	float AmbienceLevelAtStop = 0.f;
	int32 AmbienceStarts = 0;
	FTSTicker::FDelegateHandle AmbienceTicker;

	/** Brief 36B: the hall's hum. */
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> HumSound;
	TWeakObjectPtr<AChamberBattery> HumBattery;
	FTSTicker::FDelegateHandle HumTicker;
	float HumVolume = 0.f;
	float HumPitch = 1.f;
	float HumFade = 0.f;
	int32 HumStarts = 0;

	/** The held sounds of the timed motions under way, by mover; the components kept alive while held. */
	TMap<TWeakObjectPtr<AActor>, TWeakObjectPtr<UAudioComponent>> MotionSounds;
	TMap<TWeakObjectPtr<AActor>, int32> MotionPlays;

	/** The movers whose motion is under way (their sound loops); a mover leaves it when its motion ends or reverses. */
	TSet<TWeakObjectPtr<AActor>> HeldMovers;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> HeldComponents;

	/** Brief 54: the movers whose motion's sound a Stop holds (faded out, to be taken up again at the return to Normal time). */
	TSet<TWeakObjectPtr<AActor>> StopHeldMovers;

	/** Brief 54: the steps: the travel counted toward the next one, the frame of the last travel, their draws (their own stream). */
	float StepTravelCm = 0.f;
	uint64 LastWalkFrame = 0;
	FRandomStream StepStream;
	TWeakObjectPtr<UAudioComponent> LastStepSound;

	/** Brief 54: the creaks: in an open segment, the wait and the Normal run time counted toward it, their draws (their own stream). */
	bool bInOpenSegment = false;
	float CreakWaitSeconds = 0.f;
	float CreakElapsedSeconds = 0.f;
	double CreakPrevRunSeconds = -1.0;
	FRandomStream CreakStream;
	FTSTicker::FDelegateHandle CreakTicker;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> CreakComponents;

	/** Brief 54: the tests' switch (SetStepsAndCreaksOff). */
	bool bStepsAndCreaksOff = false;
	/** A travel left the main menu (until the next world begins). */
	bool bLeavingMenu = false;
};
