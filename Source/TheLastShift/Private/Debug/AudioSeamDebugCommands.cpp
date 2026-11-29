// SPDX-License-Identifier: MIT

// Brief 54, the loops' seams: what the player hears is measured, not the file. tls.Audio.Record <Seconds> <Name> [Slot [Pitch]]
// records the game's own output (the master submix, through the audio mixer's recorder) for Seconds of real time and writes
// it as a WAV file to Saved/Brief54/Recordings/<Name>.wav, for measure_seams.py in the sources' Audio folder to read. Given a
// Slot (Motion, Interruption, ChamberHum, ...) it first plays that slot's sound as the suit's at Pitch (default 1), looping,
// for the recording's length, and stops it after: the loops that no event of the game holds that long (a door's motion
// lasts 0.8 s). Without a Slot it records what plays (the hall's hum by the terminal, the menu's music in the main menu).
// It logs the loops' sound wave settings (compression, loading, looping, duration); measure_seams.py finds the seams in the
// recording itself. For its run it lifts the engine's unfocused-window volume (0 in the editor, so a PIE behind another
// window records silence) to 1, and puts it back after. Development builds only.

#include "Debug/TlsDebugCommon.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Audio/GameAudioSubsystem.h"
#include "Components/AudioComponent.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Run/TheLastShiftSettings.h"
#include "Sound/SoundSubmixSend.h"
#include "Sound/SoundWave.h"
#include "TheLastShift.h"

#if !UE_BUILD_SHIPPING

namespace AudioSeam
{
	using TimeStateDebug::ResolveGameWorld;

	struct FRecording
	{
		bool bRunning = false;
		FString Name;
		double StartReal = 0.0;
		float Seconds = 0.f;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UAudioComponent> Probe;
		TWeakObjectPtr<UAudioComponent> Watched;
		/** The engine's volume for an unfocused window (0 in the editor: PIE goes silent behind another window), put back after. */
		float SavedUnfocused = 0.f;
		FTSTicker::FDelegateHandle Ticker;
	};
	static FRecording GRec;

	static FString Folder()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Brief54"), TEXT("Recordings")));
	}

	static FString DescribeWave(const USoundBase* Sound)
	{
		const USoundWave* Wave = Cast<USoundWave>(Sound);
		if (!Wave)
		{
			return Sound ? FString::Printf(TEXT("%s (not a sound wave)"), *Sound->GetName()) : FString(TEXT("none"));
		}
		const UEnum* Compression = StaticEnum<ESoundAssetCompressionType>();
		const UEnum* Loading = StaticEnum<ESoundWaveLoadingBehavior>();
		return FString::Printf(TEXT("%s: compression %s, loading %s, looping %d, %.4f s (%.0f frames), %d ch, %d Hz, virtualization %d"), *Wave->GetName(),
			Compression ? *Compression->GetNameStringByValue(static_cast<int64>(Wave->GetSoundAssetCompressionType())) : TEXT("?"),
			Loading ? *Loading->GetNameStringByValue(static_cast<int64>(Wave->GetLoadingBehavior())) : TEXT("?"), Wave->bLooping ? 1 : 0, Wave->Duration, static_cast<double>(Wave->TotalSamples),
			Wave->NumChannels, static_cast<int32>(Wave->GetSampleRateForCurrentPlatform()), static_cast<int32>(Wave->VirtualizationMode));
	}


	static bool Tick(float)
	{
		if (!GRec.bRunning)
		{
			return false;
		}
		if (FPlatformTime::Seconds() - GRec.StartReal < GRec.Seconds)
		{
			return true;
		}
		GRec.bRunning = false;
		UWorld* World = GRec.World.Get();
		IFileManager::Get().MakeDirectory(*Folder(), true);
		FApp::SetUnfocusedVolumeMultiplier(GRec.SavedUnfocused);
		if (World)
		{
			UAudioMixerBlueprintLibrary::StopRecordingOutput(World, EAudioRecordingExportType::WavFile, GRec.Name, Folder());
		}
		if (UAudioComponent* Probe = GRec.Probe.Get())
		{
			Probe->Stop();
			Probe->DestroyComponent();
		}
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: %.2f s recorded to %s/%s.wav."), FPlatformTime::Seconds() - GRec.StartReal, *Folder(), *GRec.Name);
		GRec.Ticker.Reset();
		return false;
	}

	static void Start(const TArray<FString>& Args, UWorld* InWorld)
	{
		UWorld* World = ResolveGameWorld(InWorld);
		UGameAudioSubsystem* Sub = UGameAudioSubsystem::Get(World);
		if (GRec.bRunning || !World || !Sub || Args.Num() < 2)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Audio.Record: usage: tls.Audio.Record <Seconds> <Name> [Slot [Pitch]] in a game world, one recording at a time."));
			return;
		}
		GRec = FRecording();
		GRec.Seconds = FMath::Clamp(FCString::Atof(*Args[0]), 1.f, 600.f);
		GRec.Name = Args[1];
		GRec.World = World;
		const FGameAudio& Audio = UTheLastShiftSettings::Get()->Audio;
		UAudioComponent* Watched = nullptr;
		if (Args.Num() > 2)
		{
			EGameSound Slot = EGameSound::Count;
			for (int32 I = 0; I < static_cast<int32>(EGameSound::Count); ++I)
			{
				if (Args[2].Equals(LexToString(static_cast<EGameSound>(I)), ESearchCase::IgnoreCase))
				{
					Slot = static_cast<EGameSound>(I);
				}
			}
			const float Pitch = Args.Num() > 3 ? FCString::Atof(*Args[3]) : 1.f;
			UAudioComponent* Probe = Slot != EGameSound::Count ? Sub->PlayProbe(Slot, Pitch, TEXT("tls.Audio.Record probe")) : nullptr;
			GRec.Probe = Probe;
			Watched = Probe;
			UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: the probe %s at pitch %.3f: %s."), *Args[2], Pitch, Probe ? *DescribeWave(Probe->Sound) : TEXT("NOT PLAYED (unknown or empty slot)"));
		}
		else if (UAudioComponent* Hum = Sub->GetHumComponent())
		{
			Watched = Hum;
			UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: the hall's hum (volume %.3f, pitch %.3f): %s."), Sub->GetHumVolume(), Sub->GetHumPitch(), *DescribeWave(Hum->Sound));
		}
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: the menu's music: %s."), *DescribeWave(Audio.MenuMusic.LoadSynchronous()));
		for (const EGameSound Each : { EGameSound::Motion, EGameSound::Interruption, EGameSound::ChamberHum })
		{
			UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: %s: %s."), LexToString(Each), *DescribeWave(Audio.GetSound(Each).LoadSynchronous()));
		}
		GRec.Watched = Watched;
		// The game's output as the player hears it with the game's window in front: the unfocused window's mute lifted for the run.
		GRec.SavedUnfocused = FApp::GetUnfocusedVolumeMultiplier();
		FApp::SetUnfocusedVolumeMultiplier(1.f);
		UAudioMixerBlueprintLibrary::StartRecordingOutput(World, GRec.Seconds);
		GRec.StartReal = FPlatformTime::Seconds();
		GRec.bRunning = true;
		GRec.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Record: recording the game's output for %.1f s as %s."), GRec.Seconds, *GRec.Name);
	}

	static FAutoConsoleCommandWithWorldAndArgs GRecordCommand(
		TEXT("tls.Audio.Record"),
		TEXT("tls.Audio.Record <Seconds> <Name> [Slot [Pitch]]: records the game's own output (the master submix) to Saved/Brief54/Recordings/<Name>.wav; with a Slot, plays it as the suit's, looping, for the recording; logs the loops' sound wave settings; the editor's unfocused mute lifted for the run."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Start));
}

#endif // !UE_BUILD_SHIPPING
