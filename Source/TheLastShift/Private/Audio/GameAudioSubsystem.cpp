// SPDX-License-Identifier: MIT

#include "Audio/GameAudioSubsystem.h"

#include "AudioDevice.h"
#include "Area/AreaInfo.h"
#include "Area/AreaTypes.h"
#include "Audio/StdMusicSubsystem.h"
#include "Components/AudioComponent.h"
#include "Debug/TestLidarCharacter.h"
#include "Energy/DoorDevice.h"
#include "Energy/LogTerminal.h"
#include "Energy/PowerTerminal.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Entity/Entity.h"
#include "Epilogue/ChamberBattery.h"
#include "Prologue/PrologueHatch.h"
#include "Prologue/PrologueSlidingPanel.h"
#include "Residue/Residue.h"
#include "Run/RunSceneSubsystem.h"
#include "Scan/ScanDirectorComponent.h"
#include "Settings/StdProjectSettings.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Time/TimeStateSubsystem.h"
#include "UI/StdTextSceneWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameAudioSubsystem)

DEFINE_LOG_CATEGORY(LogGameAudio);

const FGameSoundSlot* FGameAudio::FindEffect(EGameSound Sound) const
{
	switch (Sound)
	{
	case EGameSound::Scan: return &Scan;
	case EGameSound::ScanReady: return &ScanReady;
	case EGameSound::TimeStop: return &TimeStop;
	case EGameSound::TimeResume: return &TimeResume;
	case EGameSound::Slip: return &Slip;
	case EGameSound::Line: return &Line;
	case EGameSound::Terminal: return &Terminal;
	case EGameSound::Motion: return &Motion;
	case EGameSound::Energy: return &Energy;
	case EGameSound::Interruption: return &Interruption;
	case EGameSound::ChamberHum: return &ChamberHum;
	case EGameSound::Step: return &Step;
	case EGameSound::ParadiseAmbience: return &ParadiseAmbience;
	case EGameSound::FlashlightOn: return &FlashlightOn;
	case EGameSound::FlashlightOff: return &FlashlightOff;
	// Brief 54: the creaks are three sounds with one volume (CreakVolume): no slot of their own.
	default: return nullptr;
	}
}

FGameSoundSlot* FGameAudio::FindEffect(EGameSound Sound)
{
	return const_cast<FGameSoundSlot*>(static_cast<const FGameAudio*>(this)->FindEffect(Sound));
}

const TSoftObjectPtr<USoundBase>& FGameAudio::GetSound(EGameSound Sound) const
{
	if (Sound == EGameSound::Creak)
	{
		// The first of the three (the record names the one drawn); none when the list is empty.
		static const TSoftObjectPtr<USoundBase> None;
		return Creaks.Num() > 0 ? Creaks[0] : None;
	}
	const FGameSoundSlot* Slot = FindEffect(Sound);
	return Slot ? Slot->Sound : MenuMusic;
}

TSoftObjectPtr<USoundBase>& FGameAudio::GetSound(EGameSound Sound)
{
	return const_cast<TSoftObjectPtr<USoundBase>&>(static_cast<const FGameAudio*>(this)->GetSound(Sound));
}

float FGameAudio::GetVolume(EGameSound Sound) const
{
	if (Sound == EGameSound::Creak)
	{
		return GetCreakVolume();
	}
	const FGameSoundSlot* Slot = FindEffect(Sound);
	return Slot ? Slot->GetVolume() : 1.f;
}

namespace GameAudio
{

	static const TCHAR* VoiceName(ETextVoice Voice)
	{
		switch (Voice)
		{
		case ETextVoice::Twin: return TEXT("Twin");
		case ETextVoice::Engineer: return TEXT("Engineer");
		case ETextVoice::Home:
		default: return TEXT("Home");
		}
	}

	static FString MapOf(const UWorld* World)
	{
		return World ? UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) : FString();
	}

	/** StdCore's SFX sound class, so that the game's effects follow its SFX and Master volumes. */
	static USoundClass* SfxClass()
	{
		const UStdProjectSettings* Std = UStdProjectSettings::Get();
		return Std ? StdSettings::LoadAsset(Std->SfxSoundClass, TEXT("SfxSoundClass"), StdCoreDefaults::SfxSoundClass) : nullptr;
	}
}

UGameAudioSubsystem* UGameAudioSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UGameAudioSubsystem>() : nullptr;
}

bool UGameAudioSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UGameAudioSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<URunSceneSubsystem>();
	Collection.InitializeDependency<UStdFlowSubsystem>();
	Collection.InitializeDependency<UStdMusicSubsystem>();

	InitializedActorsHandle = FWorldDelegates::OnWorldInitializedActors.AddUObject(this, &UGameAudioSubsystem::HandleWorldInitializedActors);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UGameAudioSubsystem::HandleWorldCleanup);
	DirectorBeganHandle = UScanDirectorComponent::OnDirectorBeganPlay.AddUObject(this, &UGameAudioSubsystem::HandleDirectorBeganPlay);
	DirectorEndingHandle = UScanDirectorComponent::OnDirectorEndingPlay.AddUObject(this, &UGameAudioSubsystem::HandleDirectorEndingPlay);
	TerminalHandle = APowerTerminal::OnAnyActivated.AddUObject(this, &UGameAudioSubsystem::HandleAnyTerminalActivated);

	if (URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>())
	{
		Scenes->OnSceneLineStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleSceneLineStarted);
		Scenes->OnSceneScreenChanged.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleSceneScreenChanged);
		Scenes->OnSceneWhiteShown.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleSceneWhiteShown);
		Scenes->OnSceneFinished.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleSceneFinished);
	}
	if (UStdFlowSubsystem* Flow = GetGameInstance()->GetSubsystem<UStdFlowSubsystem>())
	{
		Flow->OnStateChanged.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleFlowStateChanged);
	}

	// Brief 54: the steps' and the creaks' draws are their own streams: they take nothing from the generator's or the run's.
	StepStream.Initialize(static_cast<int32>(FPlatformTime::Cycles()));
	CreakStream.Initialize(static_cast<int32>(FPlatformTime::Cycles() ^ 0x5bd1e995u));
	CreakTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGameAudioSubsystem::TickCreaks));
}

void UGameAudioSubsystem::Deinitialize()
{
	ReleaseInterruption(TEXT("the game instance ends"));
	ReleaseParadiseAmbience(0.f, TEXT("the game instance ends"));
	if (AmbienceTicker.IsValid())
	{
		FTSTicker::RemoveTicker(AmbienceTicker);
		AmbienceTicker.Reset();
	}
	StopHum(TEXT("the game instance ends"));
	if (CreakTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CreakTicker);
		CreakTicker.Reset();
	}
	FadeOutCreaks(0.f, TEXT("the game instance ends"));
	FWorldDelegates::OnWorldInitializedActors.Remove(InitializedActorsHandle);
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	UScanDirectorComponent::OnDirectorBeganPlay.Remove(DirectorBeganHandle);
	UScanDirectorComponent::OnDirectorEndingPlay.Remove(DirectorEndingHandle);
	APowerTerminal::OnAnyActivated.Remove(TerminalHandle);
	for (const TPair<TWeakObjectPtr<UWorld>, FDelegateHandle>& Pair : SpawnHandles)
	{
		if (UWorld* World = Pair.Key.Get())
		{
			World->RemoveOnActorSpawnedHandler(Pair.Value);
		}
	}
	for (const TPair<TWeakObjectPtr<UWorld>, FDelegateHandle>& Pair : BeginPlayHandles)
	{
		if (UWorld* World = Pair.Key.Get())
		{
			World->OnWorldBeginPlay.Remove(Pair.Value);
		}
	}
	SpawnHandles.Reset();
	BeginPlayHandles.Reset();
	Super::Deinitialize();
}

bool UGameAudioSubsystem::IsOurWorld(const UWorld* World) const
{
	return World && World->IsGameWorld() && World->GetGameInstance() == GetGameInstance();
}

UWorld* UGameAudioSubsystem::CurrentWorld() const
{
	return GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
}

bool UGameAudioSubsystem::IsMenuWorld(const UWorld* World)
{
	const UStdProjectSettings* Std = UStdProjectSettings::Get();
	return World && Std && !Std->MainMenuMap.IsNull() && GameAudio::MapOf(World) == Std->MainMenuMap.ToSoftObjectPath().GetLongPackageName();
}

// --- Worlds and actors ---

void UGameAudioSubsystem::HandleWorldInitializedActors(const FActorsInitializedParams& Params)
{
	UWorld* World = Params.World;
	if (!IsOurWorld(World))
	{
		return;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		BindActor(*It);
	}
	if (!SpawnHandles.Contains(World))
	{
		SpawnHandles.Add(World, World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UGameAudioSubsystem::HandleActorSpawned)));
	}
	if (!BeginPlayHandles.Contains(World))
	{
		TWeakObjectPtr<UWorld> Weak(World);
		BeginPlayHandles.Add(World, World->OnWorldBeginPlay.AddWeakLambda(this, [this, Weak]() { HandleWorldBeganPlay(Weak.Get()); }));
	}
	if (UTimeStateSubsystem* Time = World->GetSubsystem<UTimeStateSubsystem>())
	{
		Time->OnTimeStateChanged.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleTimeStateChanged);
	}
}

void UGameAudioSubsystem::HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	for (auto It = MotionSounds.CreateIterator(); It; ++It)
	{
		const AActor* Mover = It->Key.Get();
		if (!Mover || Mover->GetWorld() == World)
		{
			HeldMovers.Remove(It->Key);
			StopHeldMovers.Remove(It->Key);
			MotionPlays.Remove(It->Key);
			It.RemoveCurrent();
		}
	}
	HeldComponents.RemoveAll([World](const TObjectPtr<UAudioComponent>& C) { return !C || C->GetWorld() == World; });
	CreakComponents.RemoveAll([World](const TObjectPtr<UAudioComponent>& C) { return !IsValid(C) || C->GetWorld() == World; });
	bInOpenSegment = false;
	CreakPrevRunSeconds = -1.0;
	StepTravelCm = 0.f;
	LastWalkFrame = 0;
	// Brief 62: nothing of the paradise's ambience outlives its world (it is never heard in the map that follows).
	if (bAmbienceHeld && (!AmbienceSound || AmbienceSound->GetWorld() == World))
	{
		ReleaseParadiseAmbience(0.f, TEXT("its world ends"));
	}
	if (UAudioComponent* Fading = AmbienceFading.Get(); Fading && Fading->GetWorld() == World)
	{
		Fading->Stop();
		AmbienceFading.Reset();
	}
	if ((HumSound && HumSound->GetWorld() == World) || (HumBattery.IsValid() && HumBattery->GetWorld() == World))
	{
		StopHum(TEXT("the hall's map ends"));
	}
	if (const FDelegateHandle* Handle = SpawnHandles.Find(World))
	{
		World->RemoveOnActorSpawnedHandler(*Handle);
		SpawnHandles.Remove(World);
	}
	if (const FDelegateHandle* Handle = BeginPlayHandles.Find(World))
	{
		World->OnWorldBeginPlay.Remove(*Handle);
		BeginPlayHandles.Remove(World);
	}
}

void UGameAudioSubsystem::HandleWorldBeganPlay(UWorld* World)
{
	if (!IsOurWorld(World))
	{
		return;
	}
	bLeavingMenu = false;
	UpdateMusic(IsMenuWorld(World) ? TEXT("the main menu map began") : TEXT("a map began"));
	if (AChamberBattery* Battery = AChamberBattery::Find(World))
	{
		StartHum(Battery);
	}
}

void UGameAudioSubsystem::StartHum(AChamberBattery* Battery)
{
	StopHum(TEXT("a hall begins"));
	if (!Battery)
	{
		return;
	}
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	const FVector Location = Battery->GetActorLocation();
	FGameSoundRequest& Request = AddRequest(EGameSound::ChamberHum, FString::Printf(TEXT("the hall's hum: %s"), *Battery->GetName()));
	Request.bInWorld = true;
	Request.Location = Location;
	Request.Pitch = 1.f;
	++HumStarts;
	HumBattery = Battery;
	UAudioComponent* Component = CreateSoundComponent(EGameSound::ChamberHum, &Location, 1.f, Request);
	if (!Component)
	{
		// An empty slot: nothing plays, and that is not an error.
		return;
	}
	// From the battery: at its full level within ChamberHumFullRadiusCm, falling to nothing over ChamberHumFalloffCm.
	Component->AttenuationOverrides.AttenuationShapeExtents = FVector(Audio.GetChamberHumFullRadiusCm(), 0.f, 0.f);
	Component->AttenuationOverrides.FalloffDistance = Audio.GetChamberHumFalloffCm();
	Component->bAutoDestroy = false;
	HumSound = Component;
	const UTimeStateSubsystem* Time = Battery->GetWorld() ? Battery->GetWorld()->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	HumFade = Time && Time->IsStopped() ? 0.f : 1.f;
	TickHum(0.f);
	Component->Play();
	HumTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGameAudioSubsystem::TickHum));
	UE_LOG(LogGameAudio, Log, TEXT("Audio: the hall's hum from %s (volume %.2f, pitch %.2f)."), *Location.ToCompactString(), HumVolume, HumPitch);
}

bool UGameAudioSubsystem::TickHum(float DeltaSeconds)
{
	AChamberBattery* Battery = HumBattery.Get();
	UAudioComponent* Component = HumSound;
	if (!Battery || !Component)
	{
		return true;
	}
	const UWorld* World = Battery->GetWorld();
	const UTimeStateSubsystem* Time = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	// Behind the pause menu it pauses with the game and keeps its values.
	if (Time && Time->IsRunFrozen())
	{
		return true;
	}
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	// Normal time only: out at a Stop and back at the return to Normal time, over ChamberHumFadeSeconds (real time).
	const float Target = Time && Time->IsStopped() ? 0.f : 1.f;
	const float Step = DeltaSeconds / Audio.GetChamberHumFadeSeconds();
	HumFade = Target > HumFade ? FMath::Min(Target, HumFade + Step) : FMath::Max(Target, HumFade - Step);

	// The battery the hall shows, and the aftermath of the choice.
	const float B = Battery->GetBatteryShown();
	float Volume = Audio.GetHumVolumeAt(B);
	float Pitch = Audio.GetHumPitchAt(B);
	const FName Ending = Battery->GetAftermathEnding();
	const float A = FMath::Clamp(Battery->GetAftermathAlpha(), 0.f, 1.f);
	const float Ease = A * A * (3.f - 2.f * A);
	if (Ending == TEXT("Open"))
	{
		// The structure lets go: volume and pitch sink to nothing with the glow; silent at the aftermath's end.
		Volume *= 1.f - Ease;
		Pitch = FMath::Lerp(Pitch, 0.4f, Ease);
	}
	else if (Ending == TEXT("Inject"))
	{
		const float Surge = 1.f + Settings->GetAftermathSurge();
		Volume = FMath::Lerp(Volume, Audio.GetHumVolumeFull() * Surge, Ease);
		Pitch = FMath::Lerp(Pitch, FMath::Min(Audio.GetHumPitchFull() * Surge, 2.f), Ease);
	}
	HumVolume = Audio.GetVolume(EGameSound::ChamberHum) * Volume * HumFade;
	HumPitch = Pitch;
	Component->SetVolumeMultiplier(HumVolume);
	Component->SetPitchMultiplier(HumPitch);
	if (!Component->IsPlaying() && HumVolume > 0.f)
	{
		Component->Play();
	}
	return true;
}

void UGameAudioSubsystem::StopHum(const TCHAR* Why)
{
	if (HumTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(HumTicker);
		HumTicker.Reset();
	}
	if (UAudioComponent* Component = HumSound)
	{
		Component->Stop();
		Component->DestroyComponent();
		UE_LOG(LogGameAudio, Log, TEXT("Audio: the hall's hum stops (%s)."), Why);
	}
	HumSound = nullptr;
	HumBattery = nullptr;
	HumVolume = 0.f;
	HumFade = 0.f;
}

bool UGameAudioSubsystem::IsHumPlaying() const
{
	return HumSound && HumSound->IsPlaying();
}

void UGameAudioSubsystem::HandleActorSpawned(AActor* Actor)
{
	BindActor(Actor);
}

void UGameAudioSubsystem::BindActor(AActor* Actor)
{
	if (!Actor)
	{
		return;
	}
	if (ADoorDevice* Door = Cast<ADoorDevice>(Actor))
	{
		Door->OnMotionStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionStarted);
		Door->OnMotionEnded.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionEnded);
	}
	else if (APrologueSlidingPanel* Panel = Cast<APrologueSlidingPanel>(Actor))
	{
		Panel->OnMotionStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionStarted);
		Panel->OnMotionEnded.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionEnded);
	}
	else if (APrologueHatch* Hatch = Cast<APrologueHatch>(Actor))
	{
		Hatch->OnMotionStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionStarted);
		Hatch->OnMotionEnded.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleMotionEnded);
	}
	if (ATestLidarCharacter* Walker = Cast<ATestLidarCharacter>(Actor))
	{
		Walker->OnWalked.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleWalked);
		Walker->OnFlashlightSwitched.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleFlashlightSwitched);
	}
	if (ALogTerminal* Log = Cast<ALogTerminal>(Actor))
	{
		Log->OnRead.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleLogRead);
	}
	if (AResidue* Residue = Cast<AResidue>(Actor))
	{
		Residue->OnCollected.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleResidueCollected);
	}
	TInlineComponentArray<UTextChannelComponent*> Channels(Actor);
	for (UTextChannelComponent* Channel : Channels)
	{
		Channel->OnTypingStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleTypingStarted);
	}
}

void UGameAudioSubsystem::HandleDirectorBeganPlay(UScanDirectorComponent* Director)
{
	if (Director && IsOurWorld(Director->GetWorld()))
	{
		Director->OnScanStarted.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleScanStarted);
		Director->OnScanReady.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleScanReady);
		Director->OnStopExited.AddUniqueDynamic(this, &UGameAudioSubsystem::HandleStopExited);
	}
}

void UGameAudioSubsystem::HandleDirectorEndingPlay(UScanDirectorComponent* Director)
{
	if (Director)
	{
		Director->OnScanStarted.RemoveDynamic(this, &UGameAudioSubsystem::HandleScanStarted);
		Director->OnScanReady.RemoveDynamic(this, &UGameAudioSubsystem::HandleScanReady);
		Director->OnStopExited.RemoveDynamic(this, &UGameAudioSubsystem::HandleStopExited);
	}
}

// --- Events ---

void UGameAudioSubsystem::HandleScanStarted(int32 ScanIndex, float Timestamp)
{
	PlaySound(EGameSound::Scan, FString::Printf(TEXT("scan %d"), ScanIndex));
}

void UGameAudioSubsystem::HandleScanReady()
{
	PlaySound(EGameSound::ScanReady, TEXT("cooldown ended"));
}

void UGameAudioSubsystem::HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason)
{
	if (NewState == ETimeState::Stopped && OldState != ETimeState::Stopped)
	{
		PlaySound(EGameSound::TimeStop, TEXT("Stop"));
		// Brief 54: a motion stands still while Stopped, and so does its sound; no creak is heard in stopped time.
		HoldMotionSoundsForStop();
		FadeOutCreaks(UTheLastShiftSettings::Get()->Audio.GetMotionFadeOutSeconds(), TEXT("a Stop"));
	}
	else if (NewState != ETimeState::Stopped && OldState == ETimeState::Stopped)
	{
		TakeUpMotionSoundsAfterStop();
	}
}

// --- Brief 54: a motion's sound held by a Stop ---

void UGameAudioSubsystem::HoldMotionSoundsForStop()
{
	const float Fade = UTheLastShiftSettings::Get()->Audio.GetMotionFadeOutSeconds();
	for (const TWeakObjectPtr<AActor>& Weak : HeldMovers)
	{
		AActor* Mover = Weak.Get();
		UAudioComponent* Component = Mover ? MotionSounds.FindRef(Weak).Get() : nullptr;
		if (!Component || StopHeldMovers.Contains(Weak))
		{
			continue;
		}
		StopHeldMovers.Add(Weak);
		// The same component is kept (HeldComponents) and played again at the return: still one request for one motion.
		if (Component->IsPlaying())
		{
			if (Fade > 0.f)
			{
				Component->FadeOut(Fade, 0.f);
			}
			else
			{
				Component->Stop();
			}
		}
		UE_LOG(LogGameAudio, Log, TEXT("Audio: the motion's sound of %s is held by the Stop (faded out over %.2f s)."), *Mover->GetName(), Fade);
	}
}

void UGameAudioSubsystem::TakeUpMotionSoundsAfterStop()
{
	const float FadeIn = UTheLastShiftSettings::Get()->Audio.GetMotionFadeInSeconds();
	// The set is emptied after the loop: a component stopped by FadeIn's restart reports its end while still held.
	for (const TWeakObjectPtr<AActor>& Weak : StopHeldMovers)
	{
		AActor* Mover = Weak.Get();
		UAudioComponent* Component = Mover && HeldMovers.Contains(Weak) ? MotionSounds.FindRef(Weak).Get() : nullptr;
		if (!Component)
		{
			continue;
		}
		if (FadeIn > 0.f)
		{
			Component->FadeIn(FadeIn, 1.f);
		}
		else
		{
			Component->Play();
		}
		UE_LOG(LogGameAudio, Log, TEXT("Audio: the motion's sound of %s goes on after the Stop (faded in over %.2f s)."), *Mover->GetName(), FadeIn);
	}
	StopHeldMovers.Reset();
}

// --- Brief 54: the steps ---

void UGameAudioSubsystem::SetStepsAndCreaksOff(bool bOff, const FString& Why)
{
	if (bOff == bStepsAndCreaksOff)
	{
		return;
	}
	bStepsAndCreaksOff = bOff;
	StepTravelCm = 0.f;
	LastWalkFrame = 0;
	if (bOff)
	{
		FadeOutCreaks(0.f, TEXT("switched off"));
		bInOpenSegment = false;
	}
	UE_LOG(LogGameAudio, Log, TEXT("Audio: the steps and the creaks are %s (%s)."), bOff ? TEXT("off") : TEXT("on"), *Why);
}

void UGameAudioSubsystem::HandleWalked(float DistanceCm)
{
	UWorld* World = CurrentWorld();
	const UTimeStateSubsystem* Time = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	const UStdFlowSubsystem* Flow = GetGameInstance()->GetSubsystem<UStdFlowSubsystem>();
	const URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>();
	// Never while the pause menu, a travel screen or a scene holds the game (and never while the tests have them off).
	if (bStepsAndCreaksOff || !World || DistanceCm <= 0.f || (Time && Time->IsRunFrozen()) || (Flow && Flow->IsTransitioning()) || (Scenes && Scenes->IsSceneScreenOpen()))
	{
		StepTravelCm = 0.f;
		LastWalkFrame = 0;
		return;
	}
	// A frame with no travel on the ground (standing still, in the air) starts the stride again.
	if (LastWalkFrame == 0 || GFrameCounter > LastWalkFrame + 1)
	{
		StepTravelCm = 0.f;
	}
	LastWalkFrame = GFrameCounter;
	StepTravelCm += DistanceCm;
	const float Stride = UTheLastShiftSettings::Get()->Audio.GetStepStrideCm();
	while (StepTravelCm >= Stride)
	{
		StepTravelCm -= Stride;
		PlayStep();
	}
}

void UGameAudioSubsystem::PlayStep()
{
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	UWorld* World = CurrentWorld();
	const UTimeStateSubsystem* Time = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	const bool bStopped = Time && Time->IsStopped();
	FGameSoundRequest& Request = AddRequest(EGameSound::Step, bStopped ? TEXT("step, muffled (Stopped)") : TEXT("step"));
	const float PitchSpread = Audio.GetStepPitchSpread();
	const float VolumeSpread = Audio.GetStepVolumeSpread();
	Request.Pitch = 1.f + static_cast<float>(StepStream.FRandRange(-PitchSpread, PitchSpread));
	Request.Volume = Audio.GetVolume(EGameSound::Step) * (1.f + static_cast<float>(StepStream.FRandRange(-VolumeSpread, VolumeSpread))) * (bStopped ? Audio.GetStepStoppedVolume() : 1.f);
	Request.LowPassHz = bStopped ? Audio.GetStepStoppedLowPassHz() : 0.f;
	USoundBase* Asset = Audio.GetSound(EGameSound::Step).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	if (!Asset || !World)
	{
		return;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.bPlay = false;
	Params.bAutoDestroy = true;
	if (UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params))
	{
		// The suit's: the same wherever the player stands.
		Component->SoundClassOverride = GameAudio::SfxClass();
		Component->bAllowSpatialization = false;
		Component->bIsUISound = false;
		Component->SetVolumeMultiplier(Request.Volume);
		Component->SetPitchMultiplier(Request.Pitch);
		if (bStopped)
		{
			// Set on the component before it plays (the setters only reach a sound already playing): muffled.
			Component->bEnableLowPassFilter = true;
			Component->LowPassFilterFrequency = Request.LowPassHz;
		}
		Component->Play();
		LastStepSound = Component;
	}
}

// --- Brief 54: the creaks ---

bool UGameAudioSubsystem::TickCreaks(float DeltaSeconds)
{
	CreakComponents.RemoveAll([](const TObjectPtr<UAudioComponent>& C) { return !IsValid(C) || (!C->IsPlaying() && !C->IsActive()); });
	UWorld* World = CurrentWorld();
	const UTimeStateSubsystem* Time = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	const double Run = Time ? Time->GetRunSeconds() : 0.0;
	// The run's clock: it stands still behind the pause menu; a new map's clock starts again (no step back, no leap).
	const double Delta = CreakPrevRunSeconds >= 0.0 ? FMath::Clamp(Run - CreakPrevRunSeconds, 0.0, 0.5) : 0.0;
	CreakPrevRunSeconds = Run;
	const AAreaInfo* Info = World && World->IsGameWorld() ? AAreaInfo::Find(World) : nullptr;
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	bool bOpen = false;
	if (Info && Pawn && !bStepsAndCreaksOff)
	{
		// Which segment the pawn stands in, and whether it has a ceiling: the area's own floor rectangles (open = no ceiling).
		const int32 Rect = Info->FindFloorRect(Pawn->GetActorLocation(), 5.f);
		bOpen = Info->FloorRects.IsValidIndex(Rect) && Info->FloorRects[Rect].bOpen;
	}
	if (bOpen && !bInOpenSegment)
	{
		// Entering an open segment starts the wait again.
		const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
		CreakElapsedSeconds = 0.f;
		CreakWaitSeconds = static_cast<float>(CreakStream.FRandRange(Audio.GetCreakMinSeconds(), Audio.GetCreakMaxSeconds()));
		UE_LOG(LogGameAudio, Log, TEXT("Audio: the pawn enters an open segment: the first creak in %.2f s of Normal time."), CreakWaitSeconds);
	}
	bInOpenSegment = bOpen;
	const UStdFlowSubsystem* Flow = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	// Normal time only; the wait stands still while Stopped and behind the pause menu.
	if (!bOpen || !Time || Time->IsStopped() || Time->IsRunFrozen() || (Flow && Flow->IsTransitioning()))
	{
		return true;
	}
	CreakElapsedSeconds += static_cast<float>(Delta);
	if (CreakElapsedSeconds >= CreakWaitSeconds)
	{
		CreakElapsedSeconds = FMath::Max(CreakElapsedSeconds - CreakWaitSeconds, 0.f);
		PlayCreak(Pawn->GetActorLocation());
		const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
		CreakWaitSeconds = static_cast<float>(CreakStream.FRandRange(Audio.GetCreakMinSeconds(), Audio.GetCreakMaxSeconds()));
	}
	return true;
}

void UGameAudioSubsystem::PlayCreak(const FVector& PawnLocation)
{
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	TArray<int32> Valid;
	for (int32 I = 0; I < Audio.Creaks.Num(); ++I)
	{
		if (!Audio.Creaks[I].IsNull())
		{
			Valid.Add(I);
		}
	}
	const float Distance = static_cast<float>(CreakStream.FRandRange(Audio.GetCreakNearCm(), Audio.GetCreakFarCm()));
	const FVector Location = PawnLocation + CreakStream.GetUnitVector() * Distance;
	const float Spread = Audio.GetCreakPitchSpread();
	const float Pitch = 1.f + static_cast<float>(CreakStream.FRandRange(-Spread, Spread));
	const int32 Variant = Valid.Num() > 0 ? Valid[CreakStream.RandRange(0, Valid.Num() - 1)] : -1;
	FGameSoundRequest& Request = AddRequest(EGameSound::Creak, FString::Printf(TEXT("creak %d, %.1f m away"), Variant + 1, Distance / 100.f));
	Request.bInWorld = true;
	Request.Location = Location;
	Request.Pitch = Pitch;
	Request.Volume = Audio.GetCreakVolume();
	Request.Variant = Variant;
	USoundBase* Asset = Variant >= 0 ? Audio.Creaks[Variant].LoadSynchronous() : nullptr;
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	if (!Asset || !World)
	{
		return;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.SetLocation(Location);
	Params.bPlay = false;
	Params.bAutoDestroy = true;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params);
	if (!Component)
	{
		return;
	}
	// From its place, fading linearly as the doors' sounds do, over its own distance (CreakFalloffCm).
	FSoundAttenuationSettings Attenuation;
	Attenuation.bAttenuate = true;
	Attenuation.bSpatialize = true;
	Attenuation.AttenuationShape = EAttenuationShape::Sphere;
	Attenuation.AttenuationShapeExtents = FVector::ZeroVector;
	Attenuation.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
	Attenuation.FalloffDistance = Audio.GetCreakFalloffCm();
	Component->bOverrideAttenuation = true;
	Component->AttenuationOverrides = Attenuation;
	Component->bAllowSpatialization = true;
	Component->SoundClassOverride = GameAudio::SfxClass();
	Component->bIsUISound = false;
	Component->SetWorldLocation(Location);
	Component->SetVolumeMultiplier(Request.Volume);
	Component->SetPitchMultiplier(Pitch);
	Component->Play();
	CreakComponents.Add(Component);
}

void UGameAudioSubsystem::FadeOutCreaks(float FadeSeconds, const TCHAR* Why)
{
	int32 Faded = 0;
	for (const TObjectPtr<UAudioComponent>& Component : CreakComponents)
	{
		if (IsValid(Component) && Component->IsPlaying())
		{
			++Faded;
			if (FadeSeconds > 0.f)
			{
				Component->FadeOut(FadeSeconds, 0.f);
			}
			else
			{
				Component->Stop();
			}
		}
	}
	if (Faded > 0)
	{
		UE_LOG(LogGameAudio, Log, TEXT("Audio: %d creak(s) fade out over %.2f s (%s), never taken up again."), Faded, FadeSeconds, Why);
	}
}

int32 UGameAudioSubsystem::GetCreaksPlaying() const
{
	int32 N = 0;
	for (const TObjectPtr<UAudioComponent>& Component : CreakComponents)
	{
		N += IsValid(Component) && Component->IsPlaying() ? 1 : 0;
	}
	return N;
}

TArray<UAudioComponent*> UGameAudioSubsystem::GetCreakComponents() const
{
	TArray<UAudioComponent*> Out;
	for (const TObjectPtr<UAudioComponent>& Component : CreakComponents)
	{
		if (IsValid(Component))
		{
			Out.Add(Component);
		}
	}
	return Out;
}

void UGameAudioSubsystem::HandleStopExited(EStopExitReason Reason, float StoppedSeconds)
{
	bool bJump = IsJumpExit(Reason);
	bool bGraze = false;
	if (Reason == EStopExitReason::Resumed)
	{
		UWorld* World = CurrentWorld();
		for (TActorIterator<AEntity> It(World); World && It; ++It)
		{
			// The same single measurement the home state reads: records this Stop's exit if the entity has not yet.
			It->RecordStopExit(Reason);
			bGraze = It->WasLastExitGraze();
			break;
		}
		bJump = bGraze;
	}
	PlaySound(bJump ? EGameSound::Slip : EGameSound::TimeResume, FString::Printf(TEXT("%s%s"), LexToString(Reason), bGraze ? TEXT(", graze") : TEXT("")));
}

void UGameAudioSubsystem::HandleMotionStarted(AActor* Mover, bool bOpening, bool bTimed)
{
	if (!Mover)
	{
		return;
	}
	// A motion that reverses before it ends: its sound fades out over MotionFadeOutSeconds, the next one starts.
	if (HeldMovers.Contains(Mover))
	{
		ReleaseMotionSound(Mover, UTheLastShiftSettings::Get()->Audio.GetMotionFadeOutSeconds(), TEXT("motion reverses"));
	}
	const bool bDoor = Mover->IsA<ADoorDevice>();
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	const float Pitch = bDoor ? 1.f : Audio.GetHatchPitch();
	const FString Source = FString::Printf(TEXT("%s %s"), *Mover->GetName(), bOpening ? TEXT("opens") : TEXT("closes"));
	// Every motion takes time (Brief 46: every door too; bTimed is always true): the motion's sound, a file made to loop, asked for once and played once, looping, from now to the end of
	// the motion; faded in over MotionFadeInSeconds, never asked for again while the motion lasts.
	FGameSoundRequest& Request = AddRequest(EGameSound::Motion, Source);
	const FVector Location = Mover->GetActorLocation();
	Request.bInWorld = true;
	Request.Location = Location;
	Request.Pitch = Pitch;
	UAudioComponent* Component = CreateSoundComponent(EGameSound::Motion, &Location, Pitch, Request);
	HeldMovers.Add(Mover);
	MotionPlays.Add(Mover, Component ? 1 : 0);
	MotionSounds.Add(Mover, Component);
	if (Component)
	{
		HeldComponents.Add(Component);
		Component->OnAudioFinishedNative.AddUObject(this, &UGameAudioSubsystem::HandleMotionSoundFinished);
		const float FadeIn = Audio.GetMotionFadeInSeconds();
		if (FadeIn > 0.f)
		{
			Component->FadeIn(FadeIn, 1.f);
		}
		else
		{
			Component->Play();
		}
	}
}

void UGameAudioSubsystem::HandleMotionEnded(AActor* Mover)
{
	if (Mover && HeldMovers.Contains(Mover))
	{
		ReleaseMotionSound(Mover, UTheLastShiftSettings::Get()->Audio.GetMotionFadeOutSeconds(), TEXT("motion ends"));
	}
}

void UGameAudioSubsystem::HandleMotionSoundFinished(UAudioComponent* Component)
{
	for (const TPair<TWeakObjectPtr<AActor>, TWeakObjectPtr<UAudioComponent>>& Pair : MotionSounds)
	{
		if (Pair.Value.Get() == Component && StopHeldMovers.Contains(Pair.Key))
		{
			// Brief 54: faded out by a Stop: kept, and played again at the return to Normal time.
			return;
		}
		if (Pair.Value.Get() == Component && HeldMovers.Contains(Pair.Key))
		{
			// The motion's sound loops: it is never played again. It ending before its motion is a sound wave that does not
			// loop (the slot's file must be imported with Looping ticked).
			UE_LOG(LogGameAudio, Warning, TEXT("Audio: the motion's sound of %s ended before its motion: its sound wave does not loop."), *GetNameSafe(Pair.Key.Get()));
			break;
		}
	}
	HeldComponents.Remove(Component);
}

void UGameAudioSubsystem::ReleaseMotionSound(AActor* Mover, float FadeSeconds, const TCHAR* Why)
{
	HeldMovers.Remove(Mover);
	const bool bWasStopHeld = StopHeldMovers.Remove(Mover) > 0;
	UAudioComponent* Component = MotionSounds.FindRef(Mover).Get();
	FGameSoundRequest& Request = AddRequest(EGameSound::Motion, FString::Printf(TEXT("%s %s (played %d)"), *GetNameSafe(Mover), Why, MotionPlays.FindRef(Mover)));
	Request.bStop = true;
	Request.bInWorld = true;
	Request.Location = Mover ? Mover->GetActorLocation() : FVector::ZeroVector;
	Request.Pitch = Mover && Mover->IsA<ADoorDevice>() ? 1.f : UTheLastShiftSettings::Get()->Audio.GetHatchPitch();
	Request.bHadSound = Component != nullptr;
	if (!Component)
	{
		return;
	}
	// Destroyed once it has stopped; the finished callback no longer plays it again.
	Component->bAutoDestroy = true;
	if (FadeSeconds > 0.f && Component->IsPlaying())
	{
		Component->FadeOut(FadeSeconds, 0.f);
	}
	else if (bWasStopHeld && !Component->IsPlaying())
	{
		// Brief 54: held silent by a Stop: nothing left to fade; the kept component goes.
		HeldComponents.Remove(Component);
		Component->DestroyComponent();
	}
	else
	{
		Component->Stop();
	}
}

UAudioComponent* UGameAudioSubsystem::GetMotionSound(const AActor* Mover) const
{
	return MotionSounds.FindRef(Mover).Get();
}

bool UGameAudioSubsystem::IsMotionSoundPlaying(const AActor* Mover) const
{
	const UAudioComponent* Component = GetMotionSound(Mover);
	return Component && Component->IsPlaying();
}

void UGameAudioSubsystem::HandleAnyTerminalActivated(APowerTerminal* Terminal, int32 Cost)
{
	if (Terminal && IsOurWorld(Terminal->GetWorld()))
	{
		PlaySoundAt(EGameSound::Terminal, Terminal->GetActorLocation(), 1.f, FString::Printf(TEXT("%s paid %d"), *Terminal->GetName(), Cost));
	}
}

void UGameAudioSubsystem::HandleLogRead(ALogTerminal* Terminal)
{
	if (Terminal)
	{
		PlaySoundAt(EGameSound::Terminal, Terminal->GetActorLocation(), 1.f, FString::Printf(TEXT("%s read"), *Terminal->GetName()));
	}
}

void UGameAudioSubsystem::HandleResidueCollected()
{
	PlaySound(EGameSound::Energy, TEXT("residue collected"));
}

void UGameAudioSubsystem::HandleFlashlightSwitched(bool bOn)
{
	// Brief 63: the pawn announces only the player's own key; the switch's sound is the suit's, once.
	PlaySound(bOn ? EGameSound::FlashlightOn : EGameSound::FlashlightOff, bOn ? TEXT("flashlight on (key)") : TEXT("flashlight off (key)"));
}

void UGameAudioSubsystem::HandleTypingStarted(FName RowName, ETextVoice Voice, bool bRestart)
{
	PlaySound(EGameSound::Line, FString::Printf(TEXT("channel %s %s%s"), GameAudio::VoiceName(Voice), *RowName.ToString(), bRestart ? TEXT(" restart") : TEXT("")));
}

void UGameAudioSubsystem::HandleSceneLineStarted(FName Scene, int32 Index, ESceneVoice Voice, FName Cue)
{
	// The rule of the interruption is RunScenes' (the static at the cut follows the same one).
	const bool bWhite = RunScenes::IsOnWhite(Voice);
	const URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>();
	UStdTextSceneWidget* Screen = Scenes ? Scenes->GetLineScreen() : nullptr;
	if (Index == 0 || Scene != SceneName)
	{
		// A new scene: nothing before its first line.
		SceneName = Scene;
		bSceneInterrupted = false;
	}
	else if (bSceneLastWhite && !bWhite && !bSceneInterrupted)
	{
		bSceneInterrupted = true;
		// Brief 62: the static cuts the paradise's ambience, at the instant its noise is asked for (just before it).
		if (bAmbienceHeld)
		{
			ReleaseParadiseAmbience(UTheLastShiftSettings::Get()->Audio.GetParadiseAmbienceCutSeconds(), TEXT("the interruption's static cuts it"));
		}
		// Brief 35: held with the static the line's screen shows at this cut (RunScenes::IsInterruptionLine decides both).
		HoldInterruption(Screen, Index, FString::Printf(TEXT("scene %s line %d"), *Scene.ToString(), Index + 1));
	}
	// Brief 62: a line of the prologue's scene on the white, with no ambience asked for under its screen yet (the scene did
	// not wait for it): the white shows now. Under the same screen it is never asked for again, after the cut included.
	if (bWhite && RunScenes::IsPrologueScene(Scene) && !bSceneInterrupted && !bAmbienceHeld && Screen && AmbienceDoneScreen.Get() != Screen)
	{
		StartParadiseAmbience(Screen, FString::Printf(TEXT("scene %s line %d on the white"), *Scene.ToString(), Index + 1));
	}
	bSceneLastWhite = bWhite;
	PlaySound(EGameSound::Line, FString::Printf(TEXT("scene %s line %d %s"), *Scene.ToString(), Index + 1, LexToString(Voice)));
}

void UGameAudioSubsystem::HandleSceneScreenChanged(FName Scene, bool bOpen)
{
	if (!bOpen && bInterruptionHeld)
	{
		ReleaseInterruption(TEXT("the scene's screen closed"));
	}
	if (!bOpen && bAmbienceHeld && (!AmbienceScreen.IsValid() || (!AmbienceScreen->IsInViewport() && !AmbienceScreen->GetParent())))
	{
		ReleaseParadiseAmbience(UTheLastShiftSettings::Get()->Audio.GetParadiseAmbienceFadeOutSeconds(), TEXT("its scene's screen closed"));
	}
	UpdateMusic(bOpen ? TEXT("a scene's screen opened") : TEXT("a scene's screen closed"));
}

void UGameAudioSubsystem::HandleFlowStateChanged(EStdFlowState NewState)
{
	if (NewState == EStdFlowState::FadingOut && IsMenuWorld(CurrentWorld()))
	{
		bLeavingMenu = true;
		UpdateMusic(TEXT("a travel leaves the main menu"));
	}
}

// --- Brief 62: the paradise's ambience ---

void UGameAudioSubsystem::HandleSceneWhiteShown(FName Scene, UStdTextSceneWidget* Screen)
{
	if (RunScenes::IsPrologueScene(Scene) && Screen && AmbienceDoneScreen.Get() != Screen)
	{
		// A new scene's screen: what the line rule remembers of the last one does not carry over.
		SceneName = Scene;
		bSceneInterrupted = false;
		bSceneLastWhite = true;
		StartParadiseAmbience(Screen, FString::Printf(TEXT("scene %s: the white before its first line"), *Scene.ToString()));
	}
}

void UGameAudioSubsystem::HandleSceneFinished(FName Scene, UStdTextSceneWidget* Screen, bool bSkipped)
{
	if (bAmbienceHeld && Screen && Screen == AmbienceScreen.Get())
	{
		ReleaseParadiseAmbience(UTheLastShiftSettings::Get()->Audio.GetParadiseAmbienceFadeOutSeconds(),
			bSkipped ? TEXT("its scene was skipped") : TEXT("its scene was read through"));
	}
}

void UGameAudioSubsystem::StartParadiseAmbience(UStdTextSceneWidget* Screen, const FString& Source)
{
	if (bAmbienceHeld)
	{
		ReleaseParadiseAmbience(0.f, TEXT("a new scene's white"));
	}
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	FGameSoundRequest& Request = AddRequest(EGameSound::ParadiseAmbience, Source);
	Request.Volume = Audio.GetVolume(EGameSound::ParadiseAmbience);
	USoundBase* Asset = Audio.GetSound(EGameSound::ParadiseAmbience).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	++AmbienceStarts;
	AmbienceScreen = Screen;
	AmbienceDoneScreen = Screen;
	AmbienceVolume = Request.Volume;
	AmbienceFadeIn = Audio.GetParadiseAmbienceFadeInSeconds();
	AmbienceStartReal = FPlatformTime::Seconds();
	AmbienceStopFade = 0.f;
	bAmbienceHeld = true;
	if (!AmbienceTicker.IsValid())
	{
		AmbienceTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGameAudioSubsystem::TickParadiseAmbience));
	}
	UE_LOG(LogGameAudio, Log, TEXT("Audio: the paradise's ambience (%s), volume %.2f, faded in over %.2f s%s."), *Source, AmbienceVolume, AmbienceFadeIn,
		Asset ? TEXT("") : TEXT(", empty slot"));
	if (!Asset || !World)
	{
		// An empty slot: nothing plays, and that is not an error; the scene goes on as with it.
		return;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.bPlay = false;
	Params.bAutoDestroy = false;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params);
	if (!Component)
	{
		return;
	}
	// The suit's (the scene's, not a place's): the same wherever the player stands, in the interruption's sound class.
	Component->SoundClassOverride = GameAudio::SfxClass();
	Component->bAllowSpatialization = false;
	Component->bIsUISound = false;
	Component->SetVolumeMultiplier(AmbienceVolume);
	Component->SetPitchMultiplier(1.f);
	AmbienceSound = Component;
	if (AmbienceFadeIn > 0.f)
	{
		// From 0 at the ask to the slot's volume, linearly.
		Component->FadeIn(AmbienceFadeIn, 1.f, 0.f, EAudioFaderCurve::Linear);
	}
	else
	{
		Component->Play();
	}
}

bool UGameAudioSubsystem::TickParadiseAmbience(float DeltaSeconds)
{
	if (bAmbienceHeld)
	{
		// Its screen gone with no word of its end (a world torn down, a screen removed): it stops as with its scene.
		UStdTextSceneWidget* Screen = AmbienceScreen.Get();
		if (!Screen || (!Screen->IsInViewport() && !Screen->GetParent()))
		{
			ReleaseParadiseAmbience(UTheLastShiftSettings::Get()->Audio.GetParadiseAmbienceFadeOutSeconds(), TEXT("its scene's screen is gone"));
		}
		return true;
	}
	if (!AmbienceFading.IsValid() || !AmbienceFading->IsPlaying())
	{
		AmbienceFading.Reset();
		AmbienceTicker.Reset();
		return false;
	}
	return true;
}

float UGameAudioSubsystem::GetParadiseAmbienceLevel() const
{
	const double Now = FPlatformTime::Seconds();
	if (bAmbienceHeld)
	{
		const double Share = AmbienceFadeIn > 0.f ? FMath::Clamp((Now - AmbienceStartReal) / AmbienceFadeIn, 0.0, 1.0) : 1.0;
		return AmbienceVolume * static_cast<float>(Share);
	}
	if (AmbienceStopFade > 0.f && Now - AmbienceStopReal < AmbienceStopFade)
	{
		return AmbienceLevelAtStop * static_cast<float>(1.0 - (Now - AmbienceStopReal) / AmbienceStopFade);
	}
	return 0.f;
}

bool UGameAudioSubsystem::IsParadiseAmbiencePlaying() const
{
	return (AmbienceSound && AmbienceSound->IsPlaying()) || (AmbienceFading.IsValid() && AmbienceFading->IsPlaying());
}

void UGameAudioSubsystem::ReleaseParadiseAmbience(float FadeSeconds, const TCHAR* Why)
{
	if (!bAmbienceHeld)
	{
		return;
	}
	AmbienceLevelAtStop = GetParadiseAmbienceLevel();
	bAmbienceHeld = false;
	AmbienceStopReal = FPlatformTime::Seconds();
	AmbienceStopFade = FMath::Max(FadeSeconds, 0.f);
	FGameSoundRequest& Request = AddRequest(EGameSound::ParadiseAmbience, FString::Printf(TEXT("paradise ambience: %s (fade %.2f s)"), Why, AmbienceStopFade));
	Request.bStop = true;
	Request.Volume = AmbienceLevelAtStop;
	Request.bHadSound = AmbienceSound != nullptr;
	if (UAudioComponent* Component = AmbienceSound.Get())
	{
		Component->bAutoDestroy = true;
		if (AmbienceStopFade > 0.f && Component->IsPlaying())
		{
			Component->FadeOut(AmbienceStopFade, 0.f, EAudioFaderCurve::Linear);
			AmbienceFading = Component;
		}
		else
		{
			Component->Stop();
		}
	}
	AmbienceSound = nullptr;
	AmbienceScreen.Reset();
	UE_LOG(LogGameAudio, Log, TEXT("Audio: the paradise's ambience stops: %s (from level %.2f over %.2f s)."), Why, AmbienceLevelAtStop, AmbienceStopFade);
}

// --- Brief 35: the interruption's noise, held with the static ---

void UGameAudioSubsystem::HoldInterruption(UStdTextSceneWidget* Screen, int32 Index, const FString& Source)
{
	if (bInterruptionHeld)
	{
		ReleaseInterruption(TEXT("a new interruption"));
	}
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	FGameSoundRequest& Request = AddRequest(EGameSound::Interruption, Source);
	Request.Volume = Audio.GetVolume(EGameSound::Interruption);
	USoundBase* Asset = Audio.GetSound(EGameSound::Interruption).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	InterruptionPlays = 0;
	InterruptionShare = 0.f;
	UE_LOG(LogGameAudio, Verbose, TEXT("Audio: Interruption (%s)%s."), *Source, Asset ? TEXT("") : TEXT(", empty slot"));
	if (!Asset || !World)
	{
		return;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.bPlay = false;
	Params.bAutoDestroy = false;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params);
	if (!Component)
	{
		return;
	}
	Component->SoundClassOverride = GameAudio::SfxClass();
	Component->bAllowSpatialization = false;
	Component->bIsUISound = false;
	InterruptionVolume = Request.Volume;
	InterruptionShare = 1.f;
	Component->SetVolumeMultiplier(InterruptionVolume);
	Component->SetPitchMultiplier(1.f);
	Component->OnAudioFinishedNative.AddUObject(this, &UGameAudioSubsystem::HandleInterruptionFinished);
	InterruptionSound = Component;
	InterruptionScreen = Screen;
	InterruptionIndex = Index;
	InterruptionStartReal = FPlatformTime::Seconds();
	bInterruptionHeld = true;
	InterruptionPlays = 1;
	Component->Play();
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	UE_LOG(LogGameAudio, Log, TEXT("Audio: Interruption (%s) held with the static of line %d (%s; StaticSeconds %.2f, StaticFadeSeconds %.2f)."), *Source, Index + 1,
		Screen ? *Screen->GetName() : TEXT("no screen: the settings' times on real time"), Settings->GetStaticSeconds(), Settings->GetStaticFadeSeconds());
	InterruptionTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGameAudioSubsystem::TickInterruption));
}

bool UGameAudioSubsystem::TickInterruption(float DeltaSeconds)
{
	if (!bInterruptionHeld)
	{
		InterruptionTicker.Reset();
		return false;
	}
	float Share = 0.f;
	const TCHAR* Why = nullptr;
	if (InterruptionScreen.IsValid())
	{
		// The static's own state on its screen: its strength (1 for StaticSeconds, then down to 0 over StaticFadeSeconds, on
		// the screen's clock), and its end with its line (the next line, a skip).
		UStdTextSceneWidget* Screen = InterruptionScreen.Get();
		if (!Screen->IsInViewport() && !Screen->GetParent())
		{
			Why = TEXT("the scene's screen is gone");
		}
		else if (Screen->GetCurrentIndex() != InterruptionIndex)
		{
			Why = TEXT("the static ended with its line");
		}
		else if (!Screen->IsEffectShown())
		{
			Why = TEXT("the static has faded out");
		}
		else
		{
			Share = FMath::Clamp(Screen->GetEffectOpacity(), 0.f, 1.f);
		}
	}
	else if (InterruptionScreen.IsStale())
	{
		Why = TEXT("the scene's screen is gone");
	}
	else
	{
		// No screen to follow (a scene shown some other way): the settings' two values, on real time.
		const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
		const double Elapsed = FPlatformTime::Seconds() - InterruptionStartReal;
		const double Hold = Settings->GetStaticSeconds();
		const double Fade = Settings->GetStaticFadeSeconds();
		Share = Elapsed <= Hold ? 1.f : (Fade > 0.0 ? static_cast<float>(FMath::Clamp(1.0 - (Elapsed - Hold) / Fade, 0.0, 1.0)) : 0.f);
	}
	if (!Why && Share <= 0.f)
	{
		Why = TEXT("the static has faded out");
	}
	if (Why)
	{
		ReleaseInterruption(Why);
		return false;
	}
	InterruptionShare = Share;
	if (UAudioComponent* Component = InterruptionSound.Get())
	{
		Component->SetVolumeMultiplier(InterruptionVolume * Share);
	}
	return true;
}

void UGameAudioSubsystem::HandleInterruptionFinished(UAudioComponent* Component)
{
	if (bInterruptionHeld && Component && Component == InterruptionSound)
	{
		// The interruption's noise loops: it is never played again. It ending before the static is a sound wave that does
		// not loop (the slot's file must be imported with Looping ticked).
		UE_LOG(LogGameAudio, Warning, TEXT("Audio: the interruption's noise ended before the static: its sound wave does not loop."));
	}
}

bool UGameAudioSubsystem::IsInterruptionPlaying() const
{
	return InterruptionSound && InterruptionSound->IsPlaying();
}

void UGameAudioSubsystem::ReleaseInterruption(const TCHAR* Why)
{
	if (!bInterruptionHeld)
	{
		return;
	}
	bInterruptionHeld = false;
	InterruptionShare = 0.f;
	if (InterruptionTicker.IsValid())
	{
		FTSTicker::RemoveTicker(InterruptionTicker);
		InterruptionTicker.Reset();
	}
	FGameSoundRequest& Request = AddRequest(EGameSound::Interruption, FString::Printf(TEXT("interruption: %s (played %d)"), Why, InterruptionPlays));
	Request.bStop = true;
	Request.bHadSound = InterruptionSound != nullptr;
	if (UAudioComponent* Component = InterruptionSound.Get())
	{
		Component->OnAudioFinishedNative.RemoveAll(this);
		Component->Stop();
		Component->DestroyComponent();
	}
	InterruptionSound = nullptr;
	InterruptionScreen.Reset();
	InterruptionIndex = INDEX_NONE;
	UE_LOG(LogGameAudio, Log, TEXT("Audio: Interruption stopped: %s (played %d)."), Why, InterruptionPlays);
}

// --- Playing ---

FGameSoundRequest& UGameAudioSubsystem::AddRequest(EGameSound Sound, const FString& Source)
{
	if (Record.Num() >= MaxRecord)
	{
		const int32 Drop = MaxRecord / 4;
		Record.RemoveAt(0, Drop);
		RecordOffset += Drop;
	}
	FGameSoundRequest& Request = Record.AddDefaulted_GetRef();
	Request.Sound = Sound;
	Request.Source = Source;
	Request.Map = GameAudio::MapOf(CurrentWorld());
	Request.RealSeconds = FPlatformTime::Seconds();
	return Request;
}

void UGameAudioSubsystem::PlaySound(EGameSound Sound, const FString& Source)
{
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	FGameSoundRequest& Request = AddRequest(Sound, Source);
	Request.Volume = Audio.GetVolume(Sound);
	USoundBase* Asset = Audio.GetSound(Sound).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	UE_LOG(LogGameAudio, Verbose, TEXT("Audio: %s (%s)%s."), LexToString(Sound), *Source, Asset ? TEXT("") : TEXT(", empty slot"));
	if (!Asset || !World)
	{
		return;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.bPlay = false;
	Params.bAutoDestroy = true;
	if (UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params))
	{
		Component->SoundClassOverride = GameAudio::SfxClass();
		Component->bAllowSpatialization = false;
		Component->bIsUISound = false;
		Component->SetVolumeMultiplier(Request.Volume);
		Component->SetPitchMultiplier(1.f);
		Component->Play();
	}
}

UAudioComponent* UGameAudioSubsystem::PlayProbe(EGameSound Sound, float Pitch, const FString& Source)
{
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	FGameSoundRequest& Request = AddRequest(Sound, Source);
	Request.Volume = Audio.GetVolume(Sound);
	Request.Pitch = Pitch;
	USoundBase* Asset = Audio.GetSound(Sound).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	if (!Asset || !World)
	{
		return nullptr;
	}
	FAudioDevice::FCreateComponentParams Params(World);
	Params.bPlay = false;
	Params.bAutoDestroy = false;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params);
	if (Component)
	{
		Component->SoundClassOverride = GameAudio::SfxClass();
		Component->bAllowSpatialization = false;
		Component->bIsUISound = false;
		Component->SetVolumeMultiplier(Request.Volume);
		Component->SetPitchMultiplier(Pitch);
		HeldComponents.Add(Component);
		Component->Play();
	}
	return Component;
}

void UGameAudioSubsystem::PlaySoundAt(EGameSound Sound, FVector Location, float Pitch, const FString& Source)
{
	FGameSoundRequest& Request = AddRequest(Sound, Source);
	Request.bInWorld = true;
	Request.Location = Location;
	Request.Pitch = Pitch;
	if (UAudioComponent* Component = CreateSoundComponent(Sound, &Location, Pitch, Request))
	{
		Component->bAutoDestroy = true;
		Component->Play();
	}
}

UAudioComponent* UGameAudioSubsystem::CreateSoundComponent(EGameSound Sound, const FVector* InLocation, float Pitch, FGameSoundRequest& Request)
{
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	Request.Volume = Audio.GetVolume(Sound);
	USoundBase* Asset = Audio.GetSound(Sound).LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	UWorld* World = CurrentWorld();
	UE_LOG(LogGameAudio, Verbose, TEXT("Audio: %s at %s, pitch %.2f (%s)%s."), LexToString(Sound), InLocation ? *InLocation->ToCompactString() : TEXT("-"), Pitch,
		*Request.Source, Asset ? TEXT("") : TEXT(", empty slot"));
	if (!Asset || !World || !InLocation)
	{
		return nullptr;
	}
	const FVector Location = *InLocation;
	FAudioDevice::FCreateComponentParams Params(World);
	Params.SetLocation(Location);
	Params.bPlay = false;
	Params.bAutoDestroy = false;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Asset, Params);
	if (Component)
	{
		FSoundAttenuationSettings Attenuation;
		Attenuation.bAttenuate = true;
		Attenuation.bSpatialize = true;
		Attenuation.AttenuationShape = EAttenuationShape::Sphere;
		Attenuation.AttenuationShapeExtents = FVector::ZeroVector;
		Attenuation.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
		Attenuation.FalloffDistance = Audio.GetWorldFalloffCm();
		Component->bOverrideAttenuation = true;
		Component->AttenuationOverrides = Attenuation;
		Component->bAllowSpatialization = true;
		Component->SoundClassOverride = GameAudio::SfxClass();
		Component->bIsUISound = false;
		Component->SetWorldLocation(Location);
		Component->SetVolumeMultiplier(Request.Volume);
		Component->SetPitchMultiplier(Pitch);
	}
	return Component;
}

void UGameAudioSubsystem::UpdateMusic(const TCHAR* Why)
{
	UWorld* World = CurrentWorld();
	const URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>();
	const bool bWant = IsMenuWorld(World) && !bLeavingMenu && !(Scenes && (Scenes->IsSceneScreenOpen() || Scenes->IsEndingPending()));
	if (bWant == bMusicOn)
	{
		return;
	}
	bMusicOn = bWant;
	const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
	FGameSoundRequest& Request = AddRequest(EGameSound::MenuMusic, Why);
	Request.bStop = !bWant;
	// The music has no volume of its own: the file's level, under StdCore's Music volume.
	Request.Volume = 1.f;
	UStdMusicSubsystem* Music = GetGameInstance()->GetSubsystem<UStdMusicSubsystem>();
	UE_LOG(LogGameAudio, Log, TEXT("Audio: menu music %s (%s)."), bWant ? TEXT("on") : TEXT("off"), Why);
	if (!Music)
	{
		return;
	}
	if (!bWant)
	{
		Request.bHadSound = Music->GetCurrentMusic() != nullptr;
		Music->StopMusic(Audio.GetMusicFadeOutSeconds());
		return;
	}
	USoundBase* Asset = Audio.MenuMusic.LoadSynchronous();
	Request.bHadSound = Asset != nullptr;
	if (Asset)
	{
		Music->PlayMusic(Asset, Audio.GetMusicFadeInSeconds());
	}
}

// --- Record ---

void UGameAudioSubsystem::ClearRecord()
{
	RecordOffset += Record.Num();
	Record.Reset();
}

const FGameSoundRequest* UGameAudioSubsystem::GetRequest(int32 Index) const
{
	const int32 Local = Index - RecordOffset;
	return Record.IsValidIndex(Local) ? &Record[Local] : nullptr;
}

int32 UGameAudioSubsystem::CountRequests(EGameSound Sound, int32 From) const
{
	int32 Count = 0;
	for (int32 I = FMath::Max(From - RecordOffset, 0); I < Record.Num(); ++I)
	{
		Count += (Record[I].Sound == Sound && !Record[I].bStop) ? 1 : 0;
	}
	return Count;
}
