// SPDX-License-Identifier: MIT

// tls.LegendCheck [Quit | restart] (Briefs 32, 56): the colour legend, a page of the pause menu, and the player's colours
// chosen on it. Development builds only. Run it in PIE in a window of its own (a shot then holds the game's interface), on a
// fresh session.
//  - In an area map (Area1_Hull in the report): the pause menu's entries in order (Resume, Archive, Legend, Settings, Main
//    menu, Quit, with their labels), Legend reached with the keys (Down from Resume) and opened with Enter, the run
//    standing still behind the page, the first row focused as it opens, the back key closing it to the pause menu, the mouse
//    opening it and its back entry closing it; the entity not found: three rows in order (Scan, Residue, Interactable),
//    each patch's lit pixels within 12 degrees of hue of its colour and their core within 20 levels of it, each label the
//    owner's, in the style's font and inside its row, the Reset entry and the back entry, no pixel of the entity's colour
//    on the page, and the keys going from the last row to Reset (nothing to pick for the entity). Brief 56: the keys reach
//    every row, Reset and Back (Down and Up), a row picked with Enter shows its three sliders under it with the focus on
//    the first, Down and Up go through them and on to the next row, Left and Right change the focused slider (its value, the
//    player's choice and the patch on the first shot after the key), brightness stops at LegendMinBrightness, a real mouse
//    drag changes a slider, a click picks another row, two rows given one colour both kept; the entity found: a fourth row,
//    picked with the keys like the others; one owner: ScanColors.Residue changed for the session changes the residue's
//    patch and no other; the four colours changed to hues at least 90 degrees from their own: the page, the file on disk
//    (a copy read back), and a Stop with a scan after the menu has closed: the scan's points, a residue, a terminal's body
//    and the entity's figure (found) each within 12 degrees of its chosen hue where it stands on the shot (the same scene
//    with the game's colours first, as the control); home's tint (the interface's accent on the focused entry), the ready
//    cue and the home AI's text on the channel within 3 levels on shots before and after; "Reset": every colour the game's
//    again, on the page, in a scan and in the file; a settings file of before (Saved/Brief39) loads with its volumes, video
//    options and the game's colours; nothing new kept in the run's save; tls.Run.ClearSave and a new run leave the colours.
//    It ends with the four colours changed and written, and Saved/Brief56/LegendCheck_Restart.txt naming them and the
//    player's colours as it found them.
//  - tls.LegendCheck restart (Area1_Hull, a fresh PIE session after the main run): the colours the file holds at the
//    session's first scan and on the page, then the player's colours put back as the main run found them, in memory and in
//    the file, and the marker removed.
//  - In Prologue_Home (its departure state) or Prologue_Arrival: the pause menu has no Legend entry, its other entries as before.
// It puts back the entity's found state, the archive, the run's save file, ScanColors and (main run without a restart, or
// the restart run) the player's colours, and closes the pause menu. Shots to Saved/Screenshots/Brief56.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Area/AreaGenerator.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CapsuleComponent.h"
#include "Components/PanelWidget.h"
#include "Components/Slider.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Debug/EntityFormTestScope.h"
#include "Energy/PowerTerminal.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/Entity.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/StdPlayerController.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Residue/Residue.h"
#include "Run/ArchiveScreenWidget.h"
#include "Run/LegendScreenWidget.h"
#include "Run/RunPauseMenuWidget.h"
#include "Run/RunSaveGame.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TextChannelWidget.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanColorChoice.h"
#include "Scan/ScanCueWidget.h"
#include "Scan/ScanDirectorComponent.h"
#include "Settings/StdUserSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "TextChannel/TextTokens.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "TlsDebugCommon.h"
#include "UI/StdPauseMenuWidget.h"
#include "UI/StdUIStyle.h"
#include "UnrealClient.h"
#include "UObject/UnrealType.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace LegendCheck
{
	struct FStep
	{
		FString Label;
		TFunction<float()> Run;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	struct FShot
	{
		int32 Width = 0;
		int32 Height = 0;
		uint64 Frame = 0;
		TArray<FColor> Pixels;
	};

	/** A patch read on a shot. */
	struct FPatchRead
	{
		int32 Pixels = 0;
		int32 Lit = 0;
		int32 OffHue = 0;
		int32 Core = 0;
		double MaxHueDiff = 0.0;
		double Mean[3] = { 0.0, 0.0, 0.0 };
		FColor Want;
		bool bOk = false;
	};

	/** The scene of a scan: where its four items stand on the shot. */
	struct FScene
	{
		TWeakObjectPtr<APowerTerminal> Terminal;
		TWeakObjectPtr<AResidue> Residue;
		FVector ResidueHome = FVector::ZeroVector;
		FVector Eye = FVector::ZeroVector;
		FVector Feet = FVector::ZeroVector;
		bool bPlaced = false;
		bool bFigure = false;
		double BatteryBefore = 0.0;
		double HomeBefore = 0.0;
	};

	struct FRun
	{
		TArray<FStep> Steps;
		int32 Next = 0;
		double WaitUntil = 0.0;
		double StepStarted = -1.0;
		int32 Passed = 0;
		int32 Failed = 0;
		bool bQuit = false;
		bool bRestart = false;
		FString Map;
		FTSTicker::FDelegateHandle Ticker;
		FDelegateHandle ShotHandle;
		FString ShotName;
		bool bShotReady = false;
		TMap<FString, FShot> Shots;
		// what is put back
		bool bSaved = false;
		bool bSavedFound = false;
		FSuitArchive SavedArchive;
		FScanColors SavedColors;
		bool bColorsChanged = false;
		bool bChoiceSaved = false;
		TMap<FString, FString> SavedChoice;
		bool bRestartPending = false;
		bool bRunFileSaved = false;
		bool bHadRunFile = false;
		TArray<uint8> RunFileBytes;
		bool bScopes = false;
		bool bTravelAllowed = false;
		// between steps
		double RunSecondsMark = 0.0;
		TMap<FName, FPatchRead> Before;
		float ValueMark = 0.f;
		uint64 KeyFrame = 0;
		FScene Scene;
		FColor AccentBefore;
		bool bAccentBefore = false;
		FColor RingBefore;
		bool bRingBefore = false;
		FColor TextBefore;
		bool bTextBefore = false;
		FScanColorHSV ScanHSVMark;
		TMap<FName, FScanColorHSV> Targets;
	};
	static FRun G;

	static const TCHAR* ShotFolder = TEXT("Brief56");

	static UWorld* W() { return TimeStateDebug::ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static AStdPlayerController* StdPC() { return Cast<AStdPlayerController>(PC()); }
	static APawn* Pawn() { const APlayerController* C = PC(); return C ? C->GetPawn() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UStdScreenWidget* Top() { return TimeStateDebug::TopScreen(W()); }
	static URunPauseMenuWidget* Menu() { const AStdPlayerController* C = StdPC(); return C ? Cast<URunPauseMenuWidget>(C->GetPauseMenu()) : nullptr; }
	static ULegendScreenWidget* Legend() { return Cast<ULegendScreenWidget>(Top()); }
	static UScanDirectorComponent* Director() { const APawn* P = Pawn(); return P ? P->FindComponentByClass<UScanDirectorComponent>() : nullptr; }
	static UTextChannelComponent* Channel() { const APawn* P = Pawn(); return P ? P->FindComponentByClass<UTextChannelComponent>() : nullptr; }

	static bool IsTransitioning()
	{
		const UWorld* World = W();
		const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
		const UStdFlowSubsystem* Flow = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
		return Flow && Flow->IsTransitioning();
	}

	static void Note(const FString& Text) { UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck   ..  %s"), *Text); }
	static void Check(bool bOk, const FString& Text)
	{
		(bOk ? G.Passed : G.Failed)++;
		UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck   %s  %s"), bOk ? TEXT("OK  ") : TEXT("FAIL"), *Text);
	}

	static FStep Do(const FString& Label, TFunction<float()> Fn) { FStep S; S.Label = Label; S.Run = MoveTemp(Fn); return S; }
	static FStep WaitFor(const FString& Label, TFunction<bool()> Until, float Timeout)
	{
		FStep S;
		S.Label = Label;
		S.Until = MoveTemp(Until);
		S.Timeout = Timeout;
		S.Run = []() { return 0.f; };
		return S;
	}

	// --- colour ---

	static int32 Level(const FColor& C) { return FMath::Max3(C.R, C.G, C.B); }

	static void Hsv(const FColor& C, double& H, double& S, double& V)
	{
		const double R = C.R / 255.0, Gr = C.G / 255.0, B = C.B / 255.0;
		const double Max = FMath::Max3(R, Gr, B), Min = FMath::Min3(R, Gr, B), D = Max - Min;
		V = Max;
		S = Max > 0.0 ? D / Max : 0.0;
		if (D <= 0.0)
		{
			H = 0.0;
			return;
		}
		if (Max == R) { H = 60.0 * FMath::Fmod((Gr - B) / D, 6.0); }
		else if (Max == Gr) { H = 60.0 * ((B - R) / D + 2.0); }
		else { H = 60.0 * ((R - Gr) / D + 4.0); }
		if (H < 0.0) { H += 360.0; }
	}

	static double HueOf(const FColor& C) { double H, S, V; Hsv(C, H, S, V); return H; }

	static double HueDiff(double A, double B)
	{
		const double D = FMath::Abs(A - B);
		return D > 180.0 ? 360.0 - D : D;
	}

	/** The colour a scan colour shows as on screen (the UI draws a linear colour, shown as sRGB). */
	static FColor OnScreen(const FLinearColor& Color)
	{
		FLinearColor Opaque = Color;
		Opaque.A = 1.f;
		return Opaque.ToFColor(true);
	}

	static FString Describe(const FColor& C) { return FString::Printf(TEXT("(%d, %d, %d)"), C.R, C.G, C.B); }
	static bool Near(const FColor& A, const FColor& B, int32 Tol) { return FMath::Abs(A.R - B.R) <= Tol && FMath::Abs(A.G - B.G) <= Tol && FMath::Abs(A.B - B.B) <= Tol; }

	// --- the player's colours ---

	static UStdUserSettings* Store() { return UStdUserSettings::Get(); }

	static TMap<FString, FString> ReadChoice(const UStdUserSettings& From)
	{
		TMap<FString, FString> Out;
		for (const FName& Entry : UScanColorChoice::GetEntries())
		{
			FString Value;
			if (From.GetProjectValue(UScanColorChoice::GetStoreKey(Entry), Value))
			{
				Out.Add(UScanColorChoice::GetStoreKey(Entry), Value);
			}
		}
		return Out;
	}

	static FString DescribeChoice(const TMap<FString, FString>& Choice)
	{
		TArray<FString> Parts;
		for (const FName& Entry : UScanColorChoice::GetEntries())
		{
			const FString* Value = Choice.Find(UScanColorChoice::GetStoreKey(Entry));
			Parts.Add(FString::Printf(TEXT("%s=%s"), *Entry.ToString(), Value ? **Value : TEXT("(not chosen)")));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	/** Sets the store's four entries to Choice in memory (absent: not chosen), then broadcasts once. */
	static void ApplyChoice(const TMap<FString, FString>& Choice)
	{
		for (const FName& Entry : UScanColorChoice::GetEntries())
		{
			const FString Key = UScanColorChoice::GetStoreKey(Entry);
			if (const FString* Value = Choice.Find(Key))
			{
				Store()->SetProjectValue(Key, *Value);
			}
			else
			{
				Store()->ClearProjectValue(Key);
			}
		}
		UScanColorChoice::OnChanged().Broadcast();
	}

	/** The player's settings file: Saved/Config/<platform>/GameUserSettings.ini (WindowsEditor in the editor, Windows in a package). */
	static FString SettingsFile()
	{
		for (const FString& Platform : { FString(FPlatformProperties::PlatformName()), FString(FPlatformProperties::IniPlatformName()), FString(TEXT("WindowsEditor")) })
		{
			const FString Candidate = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::GeneratedConfigDir(), Platform, TEXT("GameUserSettings.ini")));
			if (IFileManager::Get().FileExists(*Candidate))
			{
				return Candidate;
			}
		}
		return FString();
	}
	static FString CopyPath(const FString& Name) { return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Brief56"), Name + TEXT(".ini"))); }
	static FString RestartPath() { return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Brief56"), TEXT("LegendCheck_Restart.txt"))); }
	static FString OldFilePath() { return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Brief39"), TEXT("GameUserSettings_preBrief39.ini"))); }
	static FString RunSavePath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"), FString(URunSubsystem::SaveSlotName()) + TEXT(".sav")); }

	/** A fresh object loaded from a settings file on disk, as a new process would: every value at its default, then the file. */
	static UStdUserSettings* LoadFromFile(const FString& Path)
	{
		UStdUserSettings* Object = NewObject<UStdUserSettings>(GetTransientPackage());
		Object->ResetToDefaults();
		Object->LoadConfig(nullptr, *Path);
		GConfig->UnloadFile(Path);
		return Object;
	}

	/** The player's settings file as it is on disk now, copied and read back by a fresh object. Logs its lines of the colours. */
	static UStdUserSettings* ReadFileNow(const FString& Name)
	{
		const FString Copy = CopyPath(Name);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Copy), true);
		const bool bCopied = IFileManager::Get().Copy(*Copy, *SettingsFile()) == COPY_OK;
		FString Text;
		FFileHelper::LoadFileToString(Text, *Copy);
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		TArray<FString> Ours;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("ProjectValues")) || Line.StartsWith(TEXT("[/Script/StdCore.StdUserSettings]")))
			{
				Ours.Add(Line);
			}
		}
		Note(FString::Printf(TEXT("the settings file %s copied to %s (%s): %s"), *SettingsFile(), *Copy, bCopied ? TEXT("copied") : TEXT("NOT copied"), *FString::Join(Ours, TEXT(" | "))));
		return bCopied ? LoadFromFile(Copy) : nullptr;
	}

	static void SaveRunFile()
	{
		G.bRunFileSaved = true;
		G.bHadRunFile = FFileHelper::LoadFileToArray(G.RunFileBytes, *RunSavePath());
		Note(FString::Printf(TEXT("the run's save %s: %s (%d bytes); put back at the end"), *RunSavePath(), G.bHadRunFile ? TEXT("found") : TEXT("none"), G.RunFileBytes.Num()));
	}

	static void RestoreRunFile()
	{
		if (!G.bRunFileSaved)
		{
			return;
		}
		G.bRunFileSaved = false;
		if (G.bHadRunFile)
		{
			Check(FFileHelper::SaveArrayToFile(G.RunFileBytes, *RunSavePath()), FString::Printf(TEXT("the run's save written back as found (%d bytes)"), G.RunFileBytes.Num()));
		}
		else
		{
			IFileManager::Get().Delete(*RunSavePath());
			Check(!IFileManager::Get().FileExists(*RunSavePath()), TEXT("the run's save removed again: there was none"));
		}
	}

	// --- shots ---

	static FString ShotPath(const FString& Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), ShotFolder, G.Map + TEXT("_") + Name + TEXT(".png")));
	}

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		FShot Shot;
		Shot.Width = Width;
		Shot.Height = Height;
		Shot.Frame = GFrameCounter;
		Shot.Pixels = Pixels;
		for (FColor& C : Shot.Pixels)
		{
			C.A = 255;
		}
		if (!G.ShotName.StartsWith(TEXT("_")))
		{
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Shot.Pixels.GetData(), Shot.Pixels.Num()), Png);
			const FString Path = ShotPath(G.ShotName);
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			FFileHelper::SaveArrayToFile(Png, *Path);
			Note(FString::Printf(TEXT("shot %s (%d x %d): %s"), *G.ShotName, Width, Height, *Path));
		}
		G.Shots.Add(G.ShotName, MoveTemp(Shot));
		G.bShotReady = true;
	}

	static void RequestShot(const FString& Name)
	{
		if (!G.ShotHandle.IsValid())
		{
			G.ShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
		}
		G.ShotName = Name;
		G.bShotReady = false;
		FScreenshotRequest::RequestScreenshot(FString(), true, false);
	}

	/** A shot of the game's window with its interface (PIE in a window of its own); a name starting with _ is not saved. */
	static void AddShot(TArray<FStep>& S, const FString& Name, float Settle = 0.4f)
	{
		if (Settle > 0.f)
		{
			S.Add(Do(Name + TEXT(": settle"), [Settle]() { return Settle; }));
		}
		S.Add(Do(Name + TEXT(": shot"), [Name]() { RequestShot(Name); return 0.f; }));
		S.Add(WaitFor(Name + TEXT(": shot taken"), []() { return G.bShotReady; }, 5.f));
	}

	static const FShot* ShotOf(const FString& Name) { return G.Shots.Find(Name); }

	/** A point in desktop (Slate absolute) coordinates as a pixel of a shot taken with the interface (the game's window). */
	static FVector2D ToShotPixel(const FVector2D& Absolute)
	{
		const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
		return Window.IsValid() ? Absolute - FVector2D(Window->GetPositionInScreen()) : Absolute;
	}

	static FBox2D ShotRect(const UWidget* Widget)
	{
		if (!Widget)
		{
			return FBox2D(ForceInit);
		}
		const FGeometry& Geo = Widget->GetCachedGeometry();
		return FBox2D(ToShotPixel(Geo.LocalToAbsolute(FVector2D::ZeroVector)), ToShotPixel(Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize()))));
	}

	static FString DescribeRect(const FBox2D& R) { return FString::Printf(TEXT("(%.0f, %.0f)-(%.0f, %.0f)"), R.Min.X, R.Min.Y, R.Max.X, R.Max.Y); }

	/** A world point as a pixel of a shot (the game's viewport inside the window); false when behind the camera. */
	static bool WorldToShot(const FVector& World, FVector2D& Out)
	{
		APlayerController* C = PC();
		FVector2D Pixel;
		if (!C || !GEngine || !GEngine->GameViewport || !C->ProjectWorldLocationToScreen(World, Pixel, false))
		{
			return false;
		}
		const TSharedPtr<SViewport> Viewport = GEngine->GameViewport->GetGameViewportWidget();
		FVector2D Size;
		GEngine->GameViewport->GetViewportSize(Size);
		if (!Viewport.IsValid() || Size.X <= 0.0 || Size.Y <= 0.0)
		{
			return false;
		}
		const FGeometry& Geo = Viewport->GetCachedGeometry();
		const FVector2D Absolute = FVector2D(Geo.GetAbsolutePosition()) + Pixel * (FVector2D(Geo.GetAbsoluteSize()) / Size);
		Out = ToShotPixel(Absolute);
		return true;
	}

	static FBox2D ProjectBox(const FBox& Box)
	{
		FBox2D Out(ForceInit);
		for (int32 I = 0; I < 8; ++I)
		{
			const FVector Corner((I & 1) ? Box.Max.X : Box.Min.X, (I & 2) ? Box.Max.Y : Box.Min.Y, (I & 4) ? Box.Max.Z : Box.Min.Z);
			FVector2D P;
			if (WorldToShot(Corner, P))
			{
				Out += P;
			}
		}
		return Out;
	}

	/**
	 * A patch's pixels on a shot: lit (at least half its colour's level), every lit one within 12 degrees of its colour's
	 * hue; its core (at least 90% of the level), at least half of the lit pixels, whose mean is within 20 levels of the
	 * colour on each channel. Edge pixels of a point, half lit, count as lit (their hue) and not as core (their level).
	 * Brief 56: the whole pixels inside the patch's rectangle (before: every pixel it touched); a row is a button now, and a
	 * focused row's fill borders the patch.
	 */
	static FPatchRead ReadPatch(const FShot& Shot, const UWidget* Patch, const FLinearColor& Color)
	{
		FPatchRead R;
		R.Want = OnScreen(Color);
		const FBox2D Box = ShotRect(Patch);
		double WantH, WantS, WantV;
		Hsv(R.Want, WantH, WantS, WantV);
		const int32 WantLevel = Level(R.Want);
		double Sum[3] = { 0.0, 0.0, 0.0 };
		for (int32 Y = FMath::Max(0, FMath::CeilToInt(Box.Min.Y)); Y < FMath::Min(Shot.Height, FMath::FloorToInt(Box.Max.Y)); ++Y)
		{
			for (int32 X = FMath::Max(0, FMath::CeilToInt(Box.Min.X)); X < FMath::Min(Shot.Width, FMath::FloorToInt(Box.Max.X)); ++X)
			{
				const FColor& C = Shot.Pixels[Y * Shot.Width + X];
				++R.Pixels;
				const int32 L = Level(C);
				if (L * 2 < WantLevel)
				{
					continue;
				}
				++R.Lit;
				double H, S, V;
				Hsv(C, H, S, V);
				const double D = HueDiff(H, WantH);
				R.MaxHueDiff = FMath::Max(R.MaxHueDiff, D);
				R.OffHue += D > 12.0 ? 1 : 0;
				if (L * 10 >= WantLevel * 9)
				{
					++R.Core;
					Sum[0] += C.R;
					Sum[1] += C.G;
					Sum[2] += C.B;
				}
			}
		}
		if (R.Core > 0)
		{
			for (int32 I = 0; I < 3; ++I)
			{
				R.Mean[I] = Sum[I] / R.Core;
			}
		}
		const bool bLevels = R.Core > 0 && FMath::Abs(R.Mean[0] - R.Want.R) <= 20.0 && FMath::Abs(R.Mean[1] - R.Want.G) <= 20.0 && FMath::Abs(R.Mean[2] - R.Want.B) <= 20.0;
		// 24 points of at least 2 x 2 pixels.
		R.bOk = R.Lit >= 96 && R.OffHue == 0 && R.Core * 2 >= R.Lit && bLevels;
		return R;
	}

	static FString DescribeRead(const FPatchRead& R)
	{
		return FString::Printf(TEXT("%d pixels, %d lit (%d off its hue by more than 12 degrees, the largest %.1f), core %d with mean (%.1f, %.1f, %.1f) against %s"),
			R.Pixels, R.Lit, R.OffHue, R.MaxHueDiff, R.Core, R.Mean[0], R.Mean[1], R.Mean[2], *Describe(R.Want));
	}

	/** Pixels of a shot in the entity's colour: within 12 degrees of its hue, at least half its saturation and half its level. */
	static int32 EntityPixels(const FShot& Shot)
	{
		const FColor Want = OnScreen(UScanColorChoice::GetColor(UScanColorChoice::Entity));
		double WH, WS, WV;
		Hsv(Want, WH, WS, WV);
		int32 Count = 0;
		for (const FColor& C : Shot.Pixels)
		{
			double H, S, V;
			Hsv(C, H, S, V);
			if (V * 2.0 >= WV && S * 2.0 >= WS && HueDiff(H, WH) <= 12.0)
			{
				++Count;
			}
		}
		return Count;
	}

	/** Per-channel median of the pixels of a shot inside Box (shrunk by Inset) that Filter keeps; false with fewer than MinCount. */
	static bool MedianIn(const FShot& Shot, const FBox2D& Box, int32 Inset, TFunctionRef<bool(const FColor&)> Filter, FColor& Out, int32& Count, int32 MinCount)
	{
		TArray<uint8> Ch[3];
		Count = 0;
		if (!Box.bIsValid)
		{
			return false;
		}
		for (int32 Y = FMath::Max(0, FMath::FloorToInt(Box.Min.Y) + Inset); Y < FMath::Min(Shot.Height, FMath::CeilToInt(Box.Max.Y) - Inset); ++Y)
		{
			for (int32 X = FMath::Max(0, FMath::FloorToInt(Box.Min.X) + Inset); X < FMath::Min(Shot.Width, FMath::CeilToInt(Box.Max.X) - Inset); ++X)
			{
				const FColor& C = Shot.Pixels[Y * Shot.Width + X];
				if (Filter(C))
				{
					Ch[0].Add(C.R); Ch[1].Add(C.G); Ch[2].Add(C.B);
					++Count;
				}
			}
		}
		if (Count < MinCount)
		{
			return false;
		}
		for (TArray<uint8>& A : Ch) { A.Sort(); }
		Out = FColor(Ch[0][Count / 2], Ch[1][Count / 2], Ch[2][Count / 2]);
		return true;
	}

	// --- input ---

	static void SlateKey(const FKey& Key)
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
		}
	}

	static FVector2D WidgetPoint(const UWidget* Widget, double ShareX = 0.5)
	{
		if (!Widget)
		{
			return FVector2D::ZeroVector;
		}
		const FGeometry& Geo = Widget->GetCachedGeometry();
		return FVector2D(Geo.GetAbsolutePosition()) + FVector2D(Geo.GetAbsoluteSize()) * FVector2D(ShareX, 0.5);
	}

	static FWidgetPath PathAt(const FVector2D& Position)
	{
		const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
		if (!Window.IsValid() || !FSlateApplication::IsInitialized())
		{
			return FWidgetPath();
		}
		const TArray<TSharedRef<SWindow>> Windows = { Window.ToSharedRef() };
		return FSlateApplication::Get().LocateWindowUnderMouse(Position, Windows, false, FSlateApplication::CursorUserIndex);
	}

	static void PointerMove(const FVector2D& Position, const TSet<FKey>& Pressed)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.SetCursorPos(Position);
		const FPointerEvent Event(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position, Pressed, EKeys::Invalid, 0.f, FModifierKeysState());
		if (Slate.HasUserMouseCapture(FSlateApplication::CursorUserIndex))
		{
			Slate.ProcessMouseMoveEvent(Event);
		}
		else
		{
			Slate.RoutePointerMoveEvent(PathAt(Position), Event, false);
		}
	}

	/** A real click of the mouse on Widget's middle: the pointer moved there, pressed and released. */
	static bool Click(const UWidget* Widget)
	{
		if (!Widget || !FSlateApplication::IsInitialized())
		{
			return false;
		}
		const FVector2D Position = WidgetPoint(Widget);
		FSlateApplication& Slate = FSlateApplication::Get();
		if (const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr)
		{
			Window->BringToFront(true);
		}
		PointerMove(Position, TSet<FKey>());
		Slate.RoutePointerDownEvent(PathAt(Position), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position,
			TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		Slate.RoutePointerUpEvent(PathAt(Position), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position,
			TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		return true;
	}

	static bool IsFocused(const UWidget* Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		if (!Slate.IsValid() || !FSlateApplication::IsInitialized())
		{
			return false;
		}
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetUserFocusedWidget(0);
		return Focused == Slate || (Widget && Widget->HasFocusedDescendants());
	}

	// --- the pause menu ---

	/** The pause menu's buttons in their order, with their labels and whether each is shown: "Button_Resume=Resume, ...". */
	static FString DescribeMenu(bool bShownOnly)
	{
		const URunPauseMenuWidget* M = Menu();
		const UTextBlock* Title = M ? M->GetTitleText() : nullptr;
		const UPanelWidget* Box = Title ? Title->GetParent() : nullptr;
		TArray<FString> Out;
		for (int32 I = 0; Box && I < Box->GetChildrenCount(); ++I)
		{
			const UButton* Button = Cast<UButton>(Box->GetChildAt(I));
			if (!Button)
			{
				continue;
			}
			const bool bShown = Button->GetVisibility() != ESlateVisibility::Collapsed && Button->GetVisibility() != ESlateVisibility::Hidden;
			if (bShownOnly && !bShown)
			{
				continue;
			}
			const UTextBlock* Text = Cast<UTextBlock>(Button->GetContent());
			Out.Add(FString::Printf(TEXT("%s=%s%s"), *Button->GetName(), Text ? *Text->GetText().ToString() : TEXT("?"), bShown ? TEXT("") : TEXT(" (collapsed)")));
		}
		return FString::Join(Out, TEXT(", "));
	}

	static bool OpenMenu()
	{
		AStdPlayerController* C = StdPC();
		return C && (C->IsPausedByMenu() || C->PauseGame());
	}

	static void CloseMenu()
	{
		if (AStdPlayerController* C = StdPC())
		{
			if (C->IsPausedByMenu())
			{
				C->ResumeGame();
			}
		}
	}

	// --- the page ---

	/** The page's rows read on a shot, with the labels' checks; Expected the rows in their order. */
	static void CheckPage(const FString& Shot, const TArray<FName>& Expected, const TCHAR* What)
	{
		const ULegendScreenWidget* L = Legend();
		const FShot* S = ShotOf(Shot);
		TArray<FString> Names;
		for (int32 I = 0; L && I < L->GetRowCount(); ++I)
		{
			Names.Add(L->GetRowName(I).ToString());
		}
		TArray<FString> Want;
		for (const FName& Row : Expected)
		{
			Want.Add(Row.ToString());
		}
		Check(L && S && Names == Want, FString::Printf(TEXT("%s: %d rows in order %s (want %s)"), What, Names.Num(), *FString::Join(Names, TEXT(", ")), *FString::Join(Want, TEXT(", "))));
		if (!L || !S)
		{
			return;
		}
		const UTextBlock* Title = Cast<UTextBlock>(L->WidgetTree->FindWidget(TEXT("Text_Title")));
		Check(Title && Title->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(TEXT("Title"))) && StdUIStyle::GetFontObject() && Title->GetFont().FontObject.Get() == StdUIStyle::GetFontObject(),
			FString::Printf(TEXT("%s: the title \"%s\" in the style's font"), What, Title ? *Title->GetText().ToString() : TEXT("-")));
		const UButton* Back = L->GetEntryButton(INDEX_NONE);
		const UTextBlock* BackText = Back ? Cast<UTextBlock>(Back->GetContent()) : nullptr;
		const UButton* Reset = L->GetResetButton();
		const UTextBlock* ResetText = Reset ? Cast<UTextBlock>(Reset->GetContent()) : nullptr;
		// Brief 56: the page's one entry is Reset (before: none but the back entry).
		Check(L->GetEntryCount() == 1 && Reset && Reset->IsVisible() && ResetText && ResetText->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(TEXT("Reset")))
			&& Back && Back->IsVisible() && BackText && BackText->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(TEXT("Back"))),
			FString::Printf(TEXT("%s: the entries are \"%s\" and the back entry \"%s\""), What, ResetText ? *ResetText->GetText().ToString() : TEXT("-"), BackText ? *BackText->GetText().ToString() : TEXT("-")));
		for (int32 I = 0; I < L->GetRowCount(); ++I)
		{
			const FName Row = L->GetRowName(I);
			const ULegendPatchWidget* Patch = L->GetPatch(I);
			const FLinearColor Color = ULegendScreenWidget::GetRowColor(Row);
			const FPatchRead R = ReadPatch(*S, Patch, Color);
			G.Before.Add(Row, R);
			Check(R.bOk, FString::Printf(TEXT("%s: row %d (%s), its patch in its colour %s at %s: %s"), What, I + 1, *Row.ToString(), *Color.ToString(),
				*DescribeRect(ShotRect(Patch)), *DescribeRead(R)));
			const UTextBlock* Label = L->GetLabel(I);
			const FBox2D LabelBox = ShotRect(Label);
			const FBox2D RowBox = ShotRect(L->GetRowWidget(I));
			const FBox2D PatchBox = ShotRect(Patch);
			const bool bInside = LabelBox.bIsValid && RowBox.bIsValid && LabelBox.Min.X >= RowBox.Min.X - 0.5 && LabelBox.Min.Y >= RowBox.Min.Y - 0.5 && LabelBox.Max.X <= RowBox.Max.X + 0.5
				&& LabelBox.Max.Y <= RowBox.Max.Y + 0.5 && LabelBox.Min.X >= PatchBox.Max.X && LabelBox.Max.X <= S->Width && LabelBox.Max.Y <= S->Height && LabelBox.GetSize().X > 4.0;
			const bool bFont = Label && StdUIStyle::GetFontObject() && Label->GetFont().FontObject.Get() == StdUIStyle::GetFontObject();
			Check(Label && Label->IsVisible() && Label->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(Row)) && bFont && bInside,
				FString::Printf(TEXT("%s: row %d's label \"%s\" (URunSceneSubsystem::GetLegendLabel(%s)), in %s, at %s inside its row %s, right of its patch"), What, I + 1,
					Label ? *Label->GetText().ToString() : TEXT("-"), *Row.ToString(), Label ? *StdUIStyle::DescribeFont(Label->GetFont()) : TEXT("-"), *DescribeRect(LabelBox), *DescribeRect(RowBox)));
		}
	}

	/** Every patch of the page on Shot in the colour its row shows now. */
	static void CheckPatchesNow(const FString& Shot, const TCHAR* What)
	{
		const ULegendScreenWidget* L = Legend();
		const FShot* S = ShotOf(Shot);
		Check(L && S, FString::Printf(TEXT("%s: the page and its shot"), What));
		for (int32 I = 0; L && S && I < L->GetRowCount(); ++I)
		{
			const FName Row = L->GetRowName(I);
			const FLinearColor Color = ULegendScreenWidget::GetRowColor(Row);
			const FPatchRead R = ReadPatch(*S, L->GetPatch(I), Color);
			Check(R.bOk, FString::Printf(TEXT("%s: %s's patch in %s (chosen %d): %s"), What, *Row.ToString(), *Describe(OnScreen(Color)), UScanColorChoice::HasChosen(Row) ? 1 : 0, *DescribeRead(R)));
		}
	}

	/** Steps: the key, then whether Want (by name) holds the focus. */
	static void AddKey(TArray<FStep>& S, const FKey& Key, const FString& WantName, TFunction<UWidget*()> Want)
	{
		S.Add(Do(FString::Printf(TEXT("keys: %s"), *Key.ToString()), [Key]() { SlateKey(Key); return 0.15f; }));
		S.Add(Do(FString::Printf(TEXT("keys: %s focused"), *WantName), [Key, WantName, Want]()
		{
			UWidget* Widget = Want();
			Check(Widget && IsFocused(Widget), FString::Printf(TEXT("keys: %s reaches %s"), *Key.ToString(), *WantName));
			return 0.f;
		}));
	}

	static UWidget* RowButton(int32 I) { const ULegendScreenWidget* L = Legend(); return L ? L->GetRowButton(I) : nullptr; }
	static USlider* SliderOf(int32 I) { const ULegendScreenWidget* L = Legend(); return L ? L->GetSlider(I) : nullptr; }
	static UWidget* ResetEntry() { const ULegendScreenWidget* L = Legend(); return L ? L->GetResetButton() : nullptr; }
	static UWidget* BackEntry() { const ULegendScreenWidget* L = Legend(); return L ? L->GetEntryButton(INDEX_NONE) : nullptr; }

	static FScanColorHSV HSV(float H, float Sat, float V) { FScanColorHSV Out; Out.Hue = H; Out.Saturation = Sat; Out.Brightness = V; return Out; }

	/** The four hues the colours are changed to: each at least 90 degrees from its own, and far apart from one another. */
	static void MakeTargets()
	{
		G.Targets.Reset();
		G.Targets.Add(UScanColorChoice::Scan, HSV(300.f, 1.f, 1.f));
		G.Targets.Add(UScanColorChoice::Residue, HSV(60.f, 1.f, 1.f));
		G.Targets.Add(UScanColorChoice::Interactable, HSV(240.f, 1.f, 1.f));
		G.Targets.Add(UScanColorChoice::Entity, HSV(165.f, 1.f, 1.f));
	}

	static void ApplyTargets()
	{
		for (const TPair<FName, FScanColorHSV>& T : G.Targets)
		{
			UScanColorChoice::SetHSV(T.Key, T.Value);
		}
	}

	static TMap<FString, FString> TargetChoice()
	{
		TMap<FString, FString> Out;
		for (const TPair<FName, FScanColorHSV>& T : G.Targets)
		{
			Out.Add(UScanColorChoice::GetStoreKey(T.Key), UScanColorChoice::Format(UScanColorChoice::Clamped(T.Value)));
		}
		return Out;
	}

	/** Each of the four entries in Store shows Want's colour (absent: the game's). */
	static bool StoreShows(const UStdUserSettings* From, const TMap<FString, FString>& Want, FString& Out)
	{
		if (!From)
		{
			Out = TEXT("no file read");
			return false;
		}
		UStdUserSettings* Expected = NewObject<UStdUserSettings>(GetTransientPackage());
		for (const TPair<FString, FString>& P : Want)
		{
			Expected->SetProjectValue(P.Key, P.Value);
		}
		bool bOk = true;
		TArray<FString> Parts;
		for (const FName& Entry : UScanColorChoice::GetEntries())
		{
			const FLinearColor Have = UScanColorChoice::GetColorIn(*From, Entry);
			const FLinearColor Should = UScanColorChoice::GetColorIn(*Expected, Entry);
			const bool bSame = Have.Equals(Should, 1.e-3f) && From->HasProjectValue(UScanColorChoice::GetStoreKey(Entry)) == Expected->HasProjectValue(UScanColorChoice::GetStoreKey(Entry));
			bOk &= bSame;
			Parts.Add(FString::Printf(TEXT("%s %s%s"), *Entry.ToString(), *Describe(OnScreen(Have)), bSame ? TEXT("") : *FString::Printf(TEXT(" (want %s)"), *Describe(OnScreen(Should)))));
		}
		Out = FString::Join(Parts, TEXT(", ")) + TEXT("; ") + DescribeChoice(ReadChoice(*From));
		return bOk;
	}

	/** One check: Store shows Want's colours (StoreShows evaluated before the line is written). */
	static void CheckStore(const UStdUserSettings* From, const TMap<FString, FString>& Want, const TCHAR* What)
	{
		FString Got;
		const bool bOk = StoreShows(From, Want, Got);
		Check(bOk, FString::Printf(TEXT("%s: %s"), What, *Got));
	}

	// --- the scene of a scan ---

	static AEntity* FindEntity()
	{
		UWorld* World = W();
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<AEntity> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static UStaticMeshComponent* BodyOf(const APowerTerminal* T)
	{
		TArray<UStaticMeshComponent*> Meshes;
		if (T)
		{
			T->GetComponents(Meshes);
		}
		for (UStaticMeshComponent* M : Meshes)
		{
			if (M && M->IsVisible() && M->bRenderCustomDepth && M->GetStaticMesh())
			{
				return M;
			}
		}
		return Meshes.Num() > 0 ? Meshes[0] : nullptr;
	}

	/** Stands the pawn D cm in front of the nearest terminal, looking at it, where a floor is and nothing hides it. */
	static bool PlaceScene()
	{
		FScene& Sc = G.Scene;
		Sc.bPlaced = false;
		UWorld* World = W();
		ACharacter* Character = Cast<ACharacter>(Pawn());
		APlayerController* C = PC();
		if (!World || !Character || !C)
		{
			return false;
		}
		APowerTerminal* Best = nullptr;
		double BestDist = TNumericLimits<double>::Max();
		for (TActorIterator<APowerTerminal> It(World); It; ++It)
		{
			const double D = FVector::DistSquared(It->GetActorLocation(), Character->GetActorLocation());
			if (BodyOf(*It) && D < BestDist)
			{
				Best = *It;
				BestDist = D;
			}
		}
		if (!Best)
		{
			return false;
		}
		const float Half = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const FVector Fwd = FVector(Best->GetActorForwardVector().X, Best->GetActorForwardVector().Y, 0.f).GetSafeNormal();
		const FVector Target = Best->GetActorLocation() + FVector(0.f, 0.f, 80.f);
		for (const float D : { 500.f, 450.f, 400.f, 350.f, 300.f })
		{
			const FVector Above = Best->GetActorLocation() + Fwd * D + FVector(0.f, 0.f, 150.f);
			FHitResult Floor;
			FCollisionQueryParams Params(TEXT("LegendCheckFloor"), false, Character);
			if (!World->LineTraceSingleByChannel(Floor, Above, Above - FVector(0.f, 0.f, 600.f), ECC_Visibility, Params) || Floor.ImpactNormal.Z < 0.7)
			{
				continue;
			}
			const FVector Eye = Floor.ImpactPoint + FVector(0.f, 0.f, 2.f * Half - 20.f);
			FHitResult Sight;
			const bool bHit = World->LineTraceSingleByChannel(Sight, Eye, Target, ECC_Visibility, Params);
			if (bHit && Sight.GetActor() != Best)
			{
				continue;
			}
			Character->SetActorLocation(Floor.ImpactPoint + FVector(0.f, 0.f, Half + 2.f), false, nullptr, ETeleportType::ResetPhysics);
			if (UCharacterMovementComponent* Move = Character->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}
			C->SetControlRotation((Target - Eye).Rotation());
			Sc.Terminal = Best;
			Sc.Feet = Floor.ImpactPoint;
			Sc.Eye = Eye;
			Sc.bPlaced = true;
			break;
		}
		if (!Sc.bPlaced)
		{
			return false;
		}
		// A residue beside the terminal, in the air in front of the wall.
		AResidue* Residue = Sc.Residue.Get();
		if (!Residue)
		{
			for (TActorIterator<AResidue> It(World); It; ++It)
			{
				if (It->GetState() == EResidueState::Available)
				{
					Residue = *It;
					Sc.ResidueHome = Residue->GetActorLocation();
					break;
				}
			}
		}
		Sc.Residue = Residue;
		if (Residue)
		{
			const FVector Right = FVector::CrossProduct(FVector::UpVector, Fwd);
			Residue->SetActorLocation(Best->GetActorLocation() + Fwd * 110.f + Right * 120.f + FVector(0.f, 0.f, 120.f));
		}
		Note(FString::Printf(TEXT("scene: the pawn %.0f cm in front of %s, the residue %s beside it"), FVector::Dist2D(Sc.Feet, Best->GetActorLocation()), *Best->GetName(), *GetNameSafe(Residue)));
		return true;
	}

	/** While Stopped: the entity awake, its figure standing in sight beside the terminal, farther than GrazeRadius from the pawn. */
	static bool PlaceFigure()
	{
		FScene& Sc = G.Scene;
		Sc.bFigure = false;
		AEntity* E = FindEntity();
		const APowerTerminal* T = Sc.Terminal.Get();
		const UNavigationSystemV1* Nav = W() ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(W()) : nullptr;
		if (!E || !T || !Nav)
		{
			return false;
		}
		E->Awaken();
		if (!E->IsManifested() && !E->SpawnNow(800.f))
		{
			return false;
		}
		const FVector Fwd = FVector(T->GetActorForwardVector().X, T->GetActorForwardVector().Y, 0.f).GetSafeNormal();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, Fwd);
		for (const float K : { 60.f, 120.f, 180.f })
		{
			for (const float L : { -140.f, -100.f, -180.f, 140.f })
			{
				FNavLocation Location;
				if (!Nav->ProjectPointToNavigation(T->GetActorLocation() + Fwd * K + Right * L, Location, FVector(80.f, 80.f, 300.f)))
				{
					continue;
				}
				if (FVector::Dist2D(Location.Location, Sc.Feet) < E->GrazeRadius + 40.f || !E->CanBeSeenFrom(Sc.Eye, Location.Location))
				{
					continue;
				}
				E->PlaceFigure(Location.Location, true);
				Sc.bFigure = true;
				Note(FString::Printf(TEXT("scene: the figure %.0f cm from the pawn (graze radius %.0f) at %s"), FVector::Dist2D(Location.Location, Sc.Feet), E->GrazeRadius, *Location.Location.ToString()));
				return true;
			}
		}
		return false;
	}

	/**
	 * Where each item stands on Shot, and its pixels' hues: an item's pixels are the lit, saturated pixels of its rectangle
	 * whose hue is nearer to its expected hue than to any other shown hue and to its own game hue; within 12 degrees, at
	 * least 80% of them; nearer to its game hue (when it differs), at most 5%.
	 */
	static void MeasureScene(const FString& ShotName, const TCHAR* What)
	{
		const FShot* Shot = ShotOf(ShotName);
		FScene& Sc = G.Scene;
		AEntity* E = FindEntity();
		const APowerTerminal* T = Sc.Terminal.Get();
		const AResidue* R = Sc.Residue.Get();
		Check(Shot && T, FString::Printf(TEXT("%s: the shot and the scene"), What));
		if (!Shot || !T)
		{
			return;
		}
		struct FItem { FName Entry; FName Shown; FBox2D Rect; int32 MinPixels; };
		TArray<FItem> Items;
		const UStaticMeshComponent* Body = BodyOf(T);
		Items.Add({ UScanColorChoice::Interactable, UScanColorChoice::Interactable, Body ? ProjectBox(Body->Bounds.GetBox()) : FBox2D(ForceInit), 80 });
		if (R)
		{
			FVector2D Center;
			const FVector Loc = R->GetActorLocation();
			FBox2D Box(ForceInit);
			if (WorldToShot(Loc, Center))
			{
				Box = ProjectBox(FBox(Loc - FVector(45.f), Loc + FVector(45.f)));
			}
			Items.Add({ UScanColorChoice::Residue, UScanColorChoice::Residue, Box, 30 });
		}
		if (E && Sc.bFigure)
		{
			TArray<FVector> Points;
			E->BuildFigurePoints(Points);
			FBox2D Box(ForceInit);
			for (const FVector& P : Points)
			{
				FVector2D Px;
				if (WorldToShot(P, Px))
				{
					Box += Px;
				}
			}
			const bool bFound = E->IsFound();
			Items.Add({ UScanColorChoice::Entity, bFound ? UScanColorChoice::Entity : UScanColorChoice::Scan, Box, 60 });
		}
		// The scan's own points: everything else on the shot, the ring's corner left out.
		Items.Add({ UScanColorChoice::Scan, UScanColorChoice::Scan, FBox2D(FVector2D(0, 0), FVector2D(Shot->Width, Shot->Height)), 500 });

		TArray<double> ShownHues;
		for (const FName& Entry : UScanColorChoice::GetEntries())
		{
			ShownHues.Add(HueOf(OnScreen(UScanColorChoice::GetColor(Entry))));
		}
		const FBox2D RingCorner(FVector2D(Shot->Width * 0.5 - 90, Shot->Height - 180), FVector2D(Shot->Width * 0.5 + 90, Shot->Height));
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			const FItem& It = Items[I];
			const double Want = HueOf(OnScreen(UScanColorChoice::GetColor(It.Shown)));
			const double Game = HueOf(OnScreen(UScanColorChoice::GetGameColor(It.Shown)));
			const bool bGameDiffers = HueDiff(Want, Game) > 1.0;
			int32 Mine = 0, Within = 0, Old = 0, Lit = 0;
			if (It.Rect.bIsValid)
			{
				for (int32 Y = FMath::Max(0, FMath::FloorToInt(It.Rect.Min.Y)); Y < FMath::Min(Shot->Height, FMath::CeilToInt(It.Rect.Max.Y)); ++Y)
				{
					for (int32 X = FMath::Max(0, FMath::FloorToInt(It.Rect.Min.X)); X < FMath::Min(Shot->Width, FMath::CeilToInt(It.Rect.Max.X)); ++X)
					{
						const FVector2D P(X, Y);
						if (RingCorner.IsInside(P))
						{
							continue;
						}
						// The scan's points are judged outside the other items' rectangles.
						bool bInOther = false;
						for (int32 J = 0; It.Entry == UScanColorChoice::Scan && J < Items.Num(); ++J)
						{
							bInOther |= J != I && Items[J].Rect.bIsValid && Items[J].Rect.ExpandBy(20.0).IsInside(P);
						}
						if (bInOther)
						{
							continue;
						}
						const FColor& C = Shot->Pixels[Y * Shot->Width + X];
						double H, Sat, V;
						Hsv(C, H, Sat, V);
						if (V * 255.0 < 70.0 || Sat < 0.35)
						{
							continue;
						}
						++Lit;
						const double Nearest = HueDiff(H, Want);
						bool bOther = false;
						double NearestShown = Nearest;
						for (const double Other : ShownHues)
						{
							NearestShown = FMath::Min(NearestShown, HueDiff(H, Other));
							if (HueDiff(Other, Want) > 1.0 && HueDiff(H, Other) < Nearest)
							{
								bOther = true;
							}
						}
						// Nearer to its own game hue than to every hue shown now: the item still in its old colour.
						if (bGameDiffers && HueDiff(H, Game) < NearestShown)
						{
							++Old;
							continue;
						}
						if (bOther || Nearest > 45.0)
						{
							continue;
						}
						++Mine;
						Within += Nearest <= 12.0 ? 1 : 0;
					}
				}
			}
			const bool bOk = It.Rect.bIsValid && Mine >= It.MinPixels && Within * 10 >= Mine * 8 && Old * 20 <= FMath::Max(Mine, 60);
			Check(bOk, FString::Printf(TEXT("%s: %s (shown as %s, hue %.0f; the game's %.0f) at %s: %d lit, %d its own (%d within 12 degrees, %.0f%%), %d nearer its game hue"),
				What, *It.Entry.ToString(), *It.Shown.ToString(), Want, Game, *DescribeRect(It.Rect), Lit, Mine, Within, Mine > 0 ? 100.0 * Within / Mine : 0.0, Old));
		}
	}

	static UUserWidget* FindWidgetOf(UClass* Class)
	{
		TArray<UUserWidget*> Found;
		if (UWorld* World = W())
		{
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Found, Class, false);
		}
		return Found.Num() > 0 ? Found[0] : nullptr;
	}

	static bool MeasureRing(const FString& ShotName, FColor& Out, int32& Count)
	{
		const FShot* Shot = ShotOf(ShotName);
		const UUserWidget* Cue = FindWidgetOf(UScanCueWidget::StaticClass());
		const UWidget* Ring = Cue && Cue->WidgetTree ? Cue->WidgetTree->FindWidget(TEXT("Ring")) : nullptr;
		Count = 0;
		return Shot && Ring && MedianIn(*Shot, ShotRect(Ring), 0, [](const FColor& C) { double H, S, V; Hsv(C, H, S, V); return S < 0.08 && V * 255.0 >= 150.0; }, Out, Count, 20);
	}

	static bool MeasureText(const FString& ShotName, FColor& Out, int32& Count)
	{
		const FShot* Shot = ShotOf(ShotName);
		const UTextChannelWidget* Widget = Cast<UTextChannelWidget>(FindWidgetOf(UTextChannelWidget::StaticClass()));
		Count = 0;
		if (!Shot || !Widget)
		{
			return false;
		}
		FBox2D Box = Widget->GetShownRect();
		if (!Box.bIsValid)
		{
			return false;
		}
		Box = FBox2D(ToShotPixel(Box.Min), ToShotPixel(Box.Max));
		// The glyphs' cores: the brightest pixels of the box (92% of its brightest luma).
		auto Lum = [](const FColor& C) { return C.R * 2 + C.G * 5 + C.B; };
		int32 MaxLum = 0;
		FColor Unused;
		int32 All = 0;
		MedianIn(*Shot, Box, 2, [&MaxLum, &Lum](const FColor& C) { MaxLum = FMath::Max(MaxLum, Lum(C)); return false; }, Unused, All, 1);
		return MaxLum > 0 && MedianIn(*Shot, Box, 2, [MaxLum, &Lum](const FColor& C) { return Lum(C) * 100 >= MaxLum * 92; }, Out, Count, 10);
	}

	static bool MeasureAccent(const FString& ShotName, FColor& Out, int32& Count)
	{
		const FShot* Shot = ShotOf(ShotName);
		const URunPauseMenuWidget* M = Menu();
		Count = 0;
		return Shot && M && MedianIn(*Shot, ShotRect(M->GetLegendButton()), 3, [](const FColor&) { return true; }, Out, Count, 50);
	}

	/** Steps: a Stop with the scene, its automatic scan measured, the ready cue (bRing) shot, then back to Normal time. */
	static void AddScanScene(TArray<FStep>& S, const FString& Tag, bool bRing, bool bSaveShot)
	{
		S.Add(Do(Tag + TEXT(": the scene, then Stop"), [Tag]()
		{
			Check(PlaceScene(), FString::Printf(TEXT("%s: the pawn stands in front of a terminal with a residue beside it"), *Tag));
			const UHomeStateSubsystem* Home = UHomeStateSubsystem::Get(W());
			G.Scene.BatteryBefore = Home ? Home->GetBatteryFraction() : -1.0;
			G.Scene.HomeBefore = Home ? Home->GetHomeSecondsElapsed() : -1.0;
			return 0.4f;
		}));
		S.Add(Do(Tag + TEXT(": Stop, the figure placed"), [Tag]()
		{
			if (UTimeStateSubsystem* T = TS())
			{
				T->Stop();
			}
			Check(PlaceFigure(), FString::Printf(TEXT("%s: the entity's figure stands in sight beside the terminal, out of its graze radius"), *Tag));
			return 0.f;
		}));
		S.Add(WaitFor(Tag + TEXT(": the automatic scan"), []() { const UScanDirectorComponent* D = Director(); return D && D->GetScansThisStop() >= 1; }, 6.f));
		const FString Shot = bSaveShot ? Tag : TEXT("_") + Tag;
		AddShot(S, Shot, 1.2f);
		S.Add(Do(Tag + TEXT(": measured"), [Shot, Tag]()
		{
			MeasureScene(Shot, *Tag);
			return 0.f;
		}));
		if (bRing)
		{
			S.Add(WaitFor(Tag + TEXT(": the ready cue"), []() { const UScanDirectorComponent* D = Director(); return D && D->IsScanReady(); }, 8.f));
			AddShot(S, TEXT("_Ring_") + Tag, 0.3f);
			S.Add(Do(Tag + TEXT(": the ready cue measured"), [Tag]()
			{
				FColor Ring;
				int32 Count = 0;
				const bool bOk = MeasureRing(TEXT("_Ring_") + Tag, Ring, Count);
				if (!G.bRingBefore)
				{
					G.bRingBefore = bOk;
					G.RingBefore = Ring;
					Check(bOk, FString::Printf(TEXT("%s: the ready cue before: %d pixels, median %s"), *Tag, Count, *Describe(Ring)));
				}
				else
				{
					Check(bOk && Near(Ring, G.RingBefore, 3), FString::Printf(TEXT("%s: the ready cue after: %d pixels, median %s against %s before (3 levels)"), *Tag, Count, *Describe(Ring), *Describe(G.RingBefore)));
				}
				return 0.f;
			}));
		}
		S.Add(Do(Tag + TEXT(": back to Normal time"), [Tag]()
		{
			if (UTimeStateSubsystem* T = TS())
			{
				T->Resume(EStopExitReason::Resumed);
			}
			if (AResidue* R = G.Scene.Residue.Get())
			{
				R->SetActorLocation(G.Scene.ResidueHome);
			}
			return 0.5f;
		}));
		S.Add(Do(Tag + TEXT(": no jump"), [Tag]()
		{
			const UHomeStateSubsystem* Home = UHomeStateSubsystem::Get(W());
			Check(Home && Home->GetBatteryFraction() == G.Scene.BatteryBefore && Home->GetHomeSecondsElapsed() == G.Scene.HomeBefore && TS() && !TS()->IsStopped(),
				FString::Printf(TEXT("%s: back to Normal time with no jump (battery %.3f, home %.1f s)"), *Tag, Home ? Home->GetBatteryFraction() : -1.0, Home ? Home->GetHomeSecondsElapsed() : -1.0));
			return 0.f;
		}));
	}

	/** Steps: a line of the home AI on the channel in Normal time, its glyphs measured (before, then against before). */
	static void AddTextShot(TArray<FStep>& S, const FString& Tag)
	{
		S.Add(Do(Tag + TEXT(": a line on the channel"), []()
		{
			if (UTextChannelComponent* C = Channel())
			{
				C->ClearAll();
				FTextChannelContext Context;
				Context.BatteryFraction = 1.0;
				C->PushText(TEXT("LEGENDCHECK 0123456789 ABCDEFGHIJ"), Context);
			}
			return 0.2f;
		}));
		S.Add(WaitFor(Tag + TEXT(": typed out"), []() { const UTextChannelComponent* C = Channel(); return C && C->IsVisible() && C->IsTypedOut(); }, 15.f));
		AddShot(S, TEXT("_Text_") + Tag, 0.2f);
		S.Add(Do(Tag + TEXT(": measured"), [Tag]()
		{
			FColor Text;
			int32 Count = 0;
			const bool bOk = MeasureText(TEXT("_Text_") + Tag, Text, Count);
			if (!G.bTextBefore)
			{
				G.bTextBefore = bOk;
				G.TextBefore = Text;
				Check(bOk, FString::Printf(TEXT("%s: the home AI's text before: %d glyph pixels, median %s"), *Tag, Count, *Describe(Text)));
			}
			else
			{
				Check(bOk && Near(Text, G.TextBefore, 3), FString::Printf(TEXT("%s: the home AI's text after: %d glyph pixels, median %s against %s before (3 levels)"), *Tag, Count, *Describe(Text), *Describe(G.TextBefore)));
			}
			if (UTextChannelComponent* C = Channel())
			{
				C->ClearAll();
			}
			return 0.f;
		}));
	}

	// --- the run ---

	static void PutBack()
	{
		if (G.bColorsChanged)
		{
			GetMutableDefault<UTheLastShiftSettings>()->ScanColors = G.SavedColors;
			G.bColorsChanged = false;
		}
		if (G.bChoiceSaved && !G.bRestartPending)
		{
			ApplyChoice(G.SavedChoice);
			UScanColorChoice::Save();
			G.bChoiceSaved = false;
			Note(FString::Printf(TEXT("the player's colours put back as found: %s"), *DescribeChoice(G.SavedChoice)));
		}
		URunSubsystem* R = Run();
		if (R && G.bSaved)
		{
			R->SetEntityFound(G.bSavedFound, TEXT("tls.LegendCheck: put back"));
			R->ClearArchive();
			R->StoreLogEntries(G.SavedArchive.LogOrders);
			for (int32 Part = 1; Part <= G.SavedArchive.TwinPartsPlayed; ++Part)
			{
				R->StoreTwinPart(Part);
			}
			G.bSaved = false;
		}
		if (G.bScopes)
		{
			EntityWallsTest::Restore(TEXT("tls.LegendCheck"));
			EntityMotionTest::Restore(TEXT("tls.LegendCheck"));
			G.bScopes = false;
		}
		RestoreRunFile();
		CloseMenu();
	}

	static void Finish()
	{
		PutBack();
		if (G.ShotHandle.IsValid())
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(G.ShotHandle);
			G.ShotHandle.Reset();
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck summary (%s%s, %s): %d checks passed, %d failed."), *G.Map, G.bRestart ? TEXT(", restart") : TEXT(""), G.Failed ? TEXT("FAIL") : TEXT("PASS"), G.Passed, G.Failed);
		if (G.bQuit)
		{
			FPlatformMisc::RequestExit(false, TEXT("tls.LegendCheck"));
		}
	}

	static bool Tick(float)
	{
		if (FPlatformTime::Seconds() < G.WaitUntil)
		{
			return true;
		}
		// The run stops when its world is gone or is another map than the one it runs in (the planned new run excepted).
		const UWorld* World = W();
		const FString MapNow = World ? FPackageName::GetShortName(UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())) : FString();
		if (G.Steps.IsValidIndex(G.Next) && !G.bTravelAllowed && (!World || MapNow != G.Map))
		{
			Check(false, FString::Printf(TEXT("the run's map is gone (%s, not %s): the run stops at step \"%s\""), World ? *MapNow : TEXT("no world"), *G.Map, *G.Steps[G.Next].Label));
			G.Next = G.Steps.Num();
		}
		if (!G.Steps.IsValidIndex(G.Next))
		{
			Finish();
			G.Ticker.Reset();
			return false;
		}
		FStep& Step = G.Steps[G.Next];
		if (Step.Until)
		{
			if (G.StepStarted < 0.0)
			{
				G.StepStarted = FPlatformTime::Seconds();
			}
			if (!Step.Until())
			{
				if (FPlatformTime::Seconds() - G.StepStarted > Step.Timeout)
				{
					Check(false, Step.Label + TEXT(" (timed out)"));
					G.StepStarted = -1.0;
					++G.Next;
				}
				return true;
			}
			G.StepStarted = -1.0;
		}
		++G.Next;
		const float Wait = Step.Run ? Step.Run() : 0.f;
		G.WaitUntil = FPlatformTime::Seconds() + Wait;
		return true;
	}

	static FString FieldNames(const UStruct* Struct)
	{
		TArray<FString> Names;
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			Names.Add(It->GetName());
		}
		return FString::Join(Names, TEXT(","));
	}

	static void AddReady(TArray<FStep>& S, bool bArea)
	{
		S.Add(WaitFor(TEXT("the map is ready (pawn, no transition, the area built)"), [bArea]()
		{
			return Pawn() && StdPC() && TS() && !IsTransitioning() && (!bArea || AAreaGenerator::IsAreaReady(W()));
		}, 60.f));
		S.Add(Do(TEXT("settle"), []() { return 1.0f; }));
	}

	static void AddOpenLegend(TArray<FStep>& S, const FString& Tag)
	{
		S.Add(Do(Tag + TEXT(": the pause menu"), [Tag]() { Check(OpenMenu(), Tag + TEXT(": the pause menu opens")); return 0.8f; }));
		S.Add(Do(Tag + TEXT(": Legend"), [Tag]()
		{
			const URunPauseMenuWidget* M = Menu();
			Check(Click(M ? M->GetLegendButton() : nullptr), Tag + TEXT(": a click on Legend"));
			return 0.8f;
		}));
		S.Add(Do(Tag + TEXT(": the page"), [Tag]() { Check(Legend() != nullptr, FString::Printf(TEXT("%s: the legend is open (top screen %s)"), *Tag, *GetNameSafe(Top()))); return 0.f; }));
	}

	static void BuildArea(TArray<FStep>& S)
	{
		AddReady(S, true);
		S.Add(Do(TEXT("save the run's state and the player's colours; the entity not found; one log in the archive"), []()
		{
			URunSubsystem* R = Run();
			Check(R != nullptr, TEXT("the run subsystem"));
			if (!R)
			{
				return -1.f;
			}
			G.bSaved = true;
			G.bSavedFound = R->IsEntityFound();
			G.SavedArchive = R->GetArchive();
			G.SavedColors = UTheLastShiftSettings::GetScanColors();
			G.SavedChoice = ReadChoice(*Store());
			G.bChoiceSaved = true;
			SaveRunFile();
			// The run starts from the game's colours (in memory; the file is written when the page closes).
			ApplyChoice(TMap<FString, FString>());
			Note(FString::Printf(TEXT("the player's colours as found (put back at the end, or by the restart run): %s"), *DescribeChoice(G.SavedChoice)));
			EntityWallsTest::SwitchOff(TEXT("tls.LegendCheck"));
			EntityMotionTest::HoldStill(TEXT("tls.LegendCheck"));
			G.bScopes = true;
			MakeTargets();
			R->SetEntityFound(false, TEXT("tls.LegendCheck"));
			if (!R->HasArchiveItems())
			{
				R->StoreLogEntries({ 1 });
			}
			Note(FString::Printf(TEXT("the run: act %d, the entity found %d (put back at the end), the archive %d logs and %d parts"), R->GetActIndex(), G.bSavedFound ? 1 : 0,
				G.SavedArchive.LogOrders.Num(), G.SavedArchive.TwinPartsPlayed));
			Check(ULegendScreenWidget::IsOfferedIn(W()), FString::Printf(TEXT("the legend is offered in %s (act %d)"), *G.Map, R->GetActIndex()));
			for (const TPair<FName, FScanColorHSV>& T : G.Targets)
			{
				const double Own = HueOf(OnScreen(UScanColorChoice::GetGameColor(T.Key)));
				Check(HueDiff(Own, T.Value.Hue) >= 90.0, FString::Printf(TEXT("the target hue of %s, %.0f, is %.0f degrees from its own %.0f (at least 90)"), *T.Key.ToString(), T.Value.Hue, HueDiff(Own, T.Value.Hue), Own));
			}
			return 0.2f;
		}));

		// --- the pause menu and its entries ---
		S.Add(Do(TEXT("pause menu: open"), []()
		{
			// The pointer off the menu's column first: a hovered entry takes the focus (StdCore's screens), wherever the
			// desktop's pointer was left.
			if (const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr; Window.IsValid() && FSlateApplication::IsInitialized())
			{
				PointerMove(FVector2D(Window->GetPositionInScreen()) + FVector2D(Window->GetSizeInScreen()) * FVector2D(0.85, 0.5), TSet<FKey>());
			}
			Check(OpenMenu(), TEXT("the pause menu opens"));
			return 0.8f;
		}));
		S.Add(Do(TEXT("pause menu: its entries"), []()
		{
			const FString Want = TEXT("Button_Resume=Resume, Button_Archive=Archive, Button_Legend=Legend, Button_Settings=Settings, Button_MainMenu=Main menu, Button_Quit=Quit");
			const FString Have = DescribeMenu(true);
			Check(Have == Want, FString::Printf(TEXT("pause menu: the entries shown, in order: %s"), *Have));
			const URunPauseMenuWidget* M = Menu();
			const UTextBlock* Title = M ? M->GetTitleText() : nullptr;
			Check(Title && Title->GetText().ToString() == TEXT("Paused"), FString::Printf(TEXT("pause menu: its title \"%s\""), Title ? *Title->GetText().ToString() : TEXT("-")));
			const UButton* LegendButton = M ? M->GetLegendButton() : nullptr;
			const UTextBlock* Label = LegendButton ? Cast<UTextBlock>(LegendButton->GetContent()) : nullptr;
			Check(Label && Label->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(TEXT("Title"))) && StdUIStyle::GetFontObject() && Label->GetFont().FontObject.Get() == StdUIStyle::GetFontObject(),
				FString::Printf(TEXT("pause menu: the Legend entry's label is URunSceneSubsystem::GetLegendLabel(Title), \"%s\", in %s"), Label ? *Label->GetText().ToString() : TEXT("-"),
					Label ? *StdUIStyle::DescribeFont(Label->GetFont()) : TEXT("-")));
			Check(M && M->WidgetTree && IsFocused(M->WidgetTree->FindWidget(TEXT("Button_Resume"))), TEXT("pause menu: Resume focused as it opens"));
			return 0.f;
		}));
		S.Add(Do(TEXT("keys: Down, Down"), []() { SlateKey(EKeys::Down); return 0.15f; }));
		S.Add(Do(TEXT("keys: Down"), []() { SlateKey(EKeys::Down); return 0.3f; }));
		S.Add(Do(TEXT("keys: Legend focused"), []()
		{
			const URunPauseMenuWidget* M = Menu();
			Check(M && IsFocused(M->GetLegendButton()), TEXT("keys: Down twice from Resume reaches Legend, under Archive"));
			return 0.f;
		}));
		AddShot(S, TEXT("PauseMenu_LegendFocused"));
		S.Add(Do(TEXT("home's tint before: the accent of the focused entry"), []()
		{
			int32 Count = 0;
			G.bAccentBefore = MeasureAccent(TEXT("PauseMenu_LegendFocused"), G.AccentBefore, Count);
			Check(G.bAccentBefore, FString::Printf(TEXT("home's tint before: the focused Legend entry's median %s over %d pixels (the accent %s)"), *Describe(G.AccentBefore), Count, *StdUIStyle::GetAccentColor().ToString()));
			return 0.f;
		}));
		S.Add(Do(TEXT("keys: Enter opens the page"), []() { SlateKey(EKeys::Enter); return 0.8f; }));
		S.Add(Do(TEXT("the page: open, the run still"), []()
		{
			Check(Legend() != nullptr, FString::Printf(TEXT("keys: Enter on Legend opens the legend (top screen %s)"), *GetNameSafe(Top())));
			if (!Legend())
			{
				// Keys sent to another screen could press anything: the run stops here.
				Check(false, TEXT("the page is not open: the run stops"));
				G.Next = G.Steps.Num();
				return 0.f;
			}
			const UTimeStateSubsystem* T = TS();
			G.RunSecondsMark = T ? T->GetRunSeconds() : -1.0;
			return 0.6f;
		}));
		S.Add(Do(TEXT("the page: the run stood still"), []()
		{
			const UTimeStateSubsystem* T = TS();
			const AStdPlayerController* C = StdPC();
			Check(T && C && C->IsPausedByMenu() && T->IsRunFrozen() && T->GetRunSeconds() == G.RunSecondsMark,
				FString::Printf(TEXT("the run stands still behind the page: frozen %d, the run's clock %.4f s then %.4f s"), T && T->IsRunFrozen() ? 1 : 0, G.RunSecondsMark, T ? T->GetRunSeconds() : -1.0));
			// Brief 56: every row can be picked; the first row is focused as the page opens (before: its back entry, its only one).
			Check(IsFocused(RowButton(0)), TEXT("the page: its first row focused as it opens"));
			return 0.f;
		}));
		AddShot(S, TEXT("Legend_ThreeRows"));
		S.Add(Do(TEXT("the page: three rows"), []()
		{
			CheckPage(TEXT("Legend_ThreeRows"), { TEXT("Scan"), TEXT("Residue"), TEXT("Interactable") }, TEXT("not found"));
			const FShot* Shot = ShotOf(TEXT("Legend_ThreeRows"));
			const int32 Entity = Shot ? EntityPixels(*Shot) : -1;
			Check(Entity == 0, FString::Printf(TEXT("not found: no pixel of the entity's colour %s anywhere on the page (%d)"), *Describe(OnScreen(UScanColorChoice::GetColor(UScanColorChoice::Entity))), Entity));
			return 0.f;
		}));

		// --- Brief 56: the keys through the rows and the entries ---
		AddKey(S, EKeys::Down, TEXT("the Residue row"), []() { return RowButton(1); });
		AddKey(S, EKeys::Down, TEXT("the Interactable row"), []() { return RowButton(2); });
		AddKey(S, EKeys::Down, TEXT("Reset (not found: no row to pick for the entity)"), []() { return ResetEntry(); });
		AddKey(S, EKeys::Down, TEXT("Back"), []() { return BackEntry(); });
		AddKey(S, EKeys::Up, TEXT("Reset again"), []() { return ResetEntry(); });
		AddKey(S, EKeys::Up, TEXT("the Interactable row again"), []() { return RowButton(2); });
		AddKey(S, EKeys::Up, TEXT("the Residue row again"), []() { return RowButton(1); });
		AddKey(S, EKeys::Up, TEXT("the Scan row again"), []() { return RowButton(0); });
		S.Add(Do(TEXT("not found: nothing to pick for the entity"), []()
		{
			const ULegendScreenWidget* L = Legend();
			Check(L && L->GetRowCount() == 3 && !L->GetRowButton(3) && !UScanColorChoice::HasChosen(UScanColorChoice::Entity),
				FString::Printf(TEXT("not found: %d rows, no entity row and no button for it"), L ? L->GetRowCount() : -1));
			return 0.f;
		}));

		// --- picking a row with the keys; its sliders ---
		S.Add(Do(TEXT("pick: Enter on the Scan row"), []() { SlateKey(EKeys::Enter); return 0.4f; }));
		AddShot(S, TEXT("Legend_RowPicked"), 0.2f);
		S.Add(Do(TEXT("pick: the Scan row's sliders"), []()
		{
			const ULegendScreenWidget* L = Legend();
			Check(L && L->GetPickedIndex() == 0, FString::Printf(TEXT("pick: Enter picks the Scan row (picked %d)"), L ? L->GetPickedIndex() : -2));
			Check(IsFocused(SliderOf(0)), TEXT("pick: the focus on its first slider, Hue"));
			const FBox2D Row0 = ShotRect(L ? L->GetRowWidget(0) : nullptr);
			const FBox2D Row1 = ShotRect(RowButton(1));
			const FScanColorHSV HSV = UScanColorChoice::GetHSV(UScanColorChoice::Scan);
			const TArray<FName>& Names = ULegendScreenWidget::GetSliderNames();
			for (int32 I = 0; L && I < 3; ++I)
			{
				const USlider* Slider = L->GetSlider(I);
				const UTextBlock* Label = L->GetSliderLabel(I);
				const FBox2D Box = ShotRect(L->GetSliderRow(I));
				const float Want = I == 0 ? HSV.Hue : I == 1 ? HSV.Saturation : HSV.Brightness;
				const bool bPlace = Box.bIsValid && Row0.bIsValid && Row1.bIsValid && Box.Min.Y >= Row0.Max.Y - 0.5 && Box.Max.Y <= Row1.Min.Y + 0.5 && Box.GetSize().X > 40.0;
				const bool bFont = Label && StdUIStyle::GetFontObject() && Label->GetFont().FontObject.Get() == StdUIStyle::GetFontObject();
				Check(Slider && Slider->IsVisible() && Label && Label->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(Names[I])) && bFont && bPlace && FMath::IsNearlyEqual(Slider->GetValue(), Want, 0.01f),
					FString::Printf(TEXT("pick: the %s slider \"%s\" in %s at %s, under the Scan row and above the next, at %.3f (the colour's %.3f)"), *Names[I].ToString(),
						Label ? *Label->GetText().ToString() : TEXT("-"), Label ? *StdUIStyle::DescribeFont(Label->GetFont()) : TEXT("-"), *DescribeRect(Box), Slider ? Slider->GetValue() : -1.f, Want));
			}
			Check(UScanColorChoice::GetMinBrightness() == UTheLastShiftSettings::GetLegendMinBrightness() && L && L->GetSlider(2) && FMath::IsNearlyEqual(L->GetSlider(2)->GetMinValue(), UScanColorChoice::GetMinBrightness()),
				FString::Printf(TEXT("pick: the brightness slider's least value is LegendMinBrightness %.2f"), UTheLastShiftSettings::GetLegendMinBrightness()));
			return 0.f;
		}));
		S.Add(Do(TEXT("slider: Right on Hue"), []()
		{
			const USlider* Hue = SliderOf(0);
			G.ValueMark = Hue ? Hue->GetValue() : -1.f;
			SlateKey(EKeys::Right);
			G.KeyFrame = GFrameCounter;
			const FScanColorHSV Now = UScanColorChoice::GetHSV(UScanColorChoice::Scan);
			Check(Hue && FMath::IsNearlyEqual(Hue->GetValue(), FMath::Min(G.ValueMark + 5.f, 360.f), 0.01f) && UScanColorChoice::HasChosen(UScanColorChoice::Scan) && FMath::IsNearlyEqual(Now.Hue, FMath::Fmod(Hue->GetValue(), 360.f), 0.05f),
				FString::Printf(TEXT("slider: Right moves Hue from %.1f to %.1f, the player's choice at once (hue %.2f)"), G.ValueMark, Hue ? Hue->GetValue() : -1.f, Now.Hue));
			RequestShot(TEXT("_Legend_HueRight"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("slider: the shot after the key"), []() { return G.bShotReady; }, 5.f));
		S.Add(Do(TEXT("slider: the patch on the first shot after the key"), []()
		{
			const FShot* Shot = ShotOf(TEXT("_Legend_HueRight"));
			const ULegendScreenWidget* L = Legend();
			const FPatchRead R = Shot && L ? ReadPatch(*Shot, L->GetPatch(0), ULegendScreenWidget::GetRowColor(UScanColorChoice::Scan)) : FPatchRead();
			Check(R.bOk, FString::Printf(TEXT("slider: the Scan patch in the new colour on the shot taken %llu frame(s) after the key (the patch reads its colour at paint): %s"),
				Shot ? Shot->Frame - G.KeyFrame : 0ull, *DescribeRead(R)));
			return 0.f;
		}));
		AddKey(S, EKeys::Down, TEXT("the Saturation slider"), []() { return SliderOf(1); });
		S.Add(Do(TEXT("slider: Left on Saturation"), []()
		{
			const USlider* Sat = SliderOf(1);
			G.ValueMark = Sat ? Sat->GetValue() : -1.f;
			SlateKey(EKeys::Left);
			const float Want = FMath::Max(G.ValueMark - 0.05f, 0.f);
			Check(Sat && FMath::IsNearlyEqual(Sat->GetValue(), Want, 0.001f) && FMath::IsNearlyEqual(UScanColorChoice::GetHSV(UScanColorChoice::Scan).Saturation, Want, 0.001f) && IsFocused(Sat),
				FString::Printf(TEXT("slider: Left moves Saturation from %.3f to %.3f and the focus stays"), G.ValueMark, Sat ? Sat->GetValue() : -1.f));
			return 0.1f;
		}));
		AddKey(S, EKeys::Down, TEXT("the Brightness slider"), []() { return SliderOf(2); });
		S.Add(Do(TEXT("slider: Left 30 times on Brightness"), []()
		{
			for (int32 I = 0; I < 30; ++I)
			{
				SlateKey(EKeys::Left);
			}
			const USlider* V = SliderOf(2);
			const float Floor = UScanColorChoice::GetMinBrightness();
			Check(V && FMath::IsNearlyEqual(V->GetValue(), Floor, 0.001f) && FMath::IsNearlyEqual(UScanColorChoice::GetHSV(UScanColorChoice::Scan).Brightness, Floor, 0.001f) && IsFocused(V),
				FString::Printf(TEXT("floor: Brightness stops at %.3f (LegendMinBrightness %.2f), the choice %.3f, the focus still on it"), V ? V->GetValue() : -1.f, Floor, UScanColorChoice::GetHSV(UScanColorChoice::Scan).Brightness));
			// The owner keeps the floor whatever it is given.
			FScanColorHSV Low = UScanColorChoice::GetHSV(UScanColorChoice::Scan);
			Low.Brightness = 0.05f;
			UScanColorChoice::SetHSV(UScanColorChoice::Scan, Low);
			Check(FMath::IsNearlyEqual(UScanColorChoice::GetHSV(UScanColorChoice::Scan).Brightness, Floor, 0.001f) && FMath::Max3(UScanColorChoice::GetColor(UScanColorChoice::Scan).R, UScanColorChoice::GetColor(UScanColorChoice::Scan).G, UScanColorChoice::GetColor(UScanColorChoice::Scan).B) > 0.05f,
				FString::Printf(TEXT("floor: a brightness of 0.05 given to the owner is kept at %.3f (the colour %s)"), UScanColorChoice::GetHSV(UScanColorChoice::Scan).Brightness, *Describe(OnScreen(UScanColorChoice::GetColor(UScanColorChoice::Scan)))));
			return 0.1f;
		}));
		AddKey(S, EKeys::Down, TEXT("the Residue row, past the sliders"), []() { return RowButton(1); });
		AddKey(S, EKeys::Up, TEXT("the Brightness slider again"), []() { return SliderOf(2); });

		// --- the mouse ---
		S.Add(Do(TEXT("mouse: drag Saturation"), []()
		{
			USlider* Sat = SliderOf(1);
			if (Sat)
			{
				Sat->SetValue(0.1f);
				UScanColorChoice::SetHSV(UScanColorChoice::Scan, HSV(UScanColorChoice::GetHSV(UScanColorChoice::Scan).Hue, 0.1f, UScanColorChoice::GetHSV(UScanColorChoice::Scan).Brightness));
			}
			G.ValueMark = Sat ? Sat->GetValue() : -1.f;
			if (!Sat || !FSlateApplication::IsInitialized())
			{
				Check(false, TEXT("mouse: the Saturation slider"));
				return 0.f;
			}
			FSlateApplication& Slate = FSlateApplication::Get();
			const FVector2D From = WidgetPoint(Sat, 0.12), To = WidgetPoint(Sat, 0.9);
			PointerMove(From, TSet<FKey>());
			Slate.RoutePointerDownEvent(PathAt(From), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, From, From,
				TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
			for (int32 Step = 1; Step <= 8; ++Step)
			{
				PointerMove(FMath::Lerp(From, To, Step / 8.0), TSet<FKey>({ EKeys::LeftMouseButton }));
			}
			const FPointerEvent Up(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
			if (Slate.HasUserMouseCapture(FSlateApplication::CursorUserIndex))
			{
				Slate.ProcessMouseButtonUpEvent(Up);
			}
			else
			{
				Slate.RoutePointerUpEvent(PathAt(To), Up);
			}
			return 0.2f;
		}));
		S.Add(Do(TEXT("mouse: Saturation dragged"), []()
		{
			const USlider* Sat = SliderOf(1);
			const float Now = Sat ? Sat->GetValue() : -1.f;
			Check(Sat && Now > 0.7f && G.ValueMark < 0.2f && FMath::IsNearlyEqual(UScanColorChoice::GetHSV(UScanColorChoice::Scan).Saturation, Now, 0.001f),
				FString::Printf(TEXT("mouse: a real drag moves Saturation from %.3f to %.3f, the player's choice %.3f"), G.ValueMark, Now, UScanColorChoice::GetHSV(UScanColorChoice::Scan).Saturation));
			G.ScanHSVMark = UScanColorChoice::GetHSV(UScanColorChoice::Scan);
			return 0.f;
		}));
		S.Add(Do(TEXT("mouse: click the Residue row"), []() { Check(Click(RowButton(1)), TEXT("mouse: a click on the Residue row")); return 0.4f; }));
		S.Add(Do(TEXT("mouse: the Residue row picked"), []()
		{
			const ULegendScreenWidget* L = Legend();
			const FBox2D Sliders = ShotRect(L ? L->GetSliderRow(0) : nullptr);
			Check(L && L->GetPickedIndex() == 1, FString::Printf(TEXT("mouse: the click picks the Residue row (picked %d)"), L ? L->GetPickedIndex() : -2));
			const USlider* Hue = SliderOf(0);
			Check(Hue && FMath::IsNearlyEqual(Hue->GetValue(), UScanColorChoice::GetHSV(UScanColorChoice::Residue).Hue, 0.05f),
				FString::Printf(TEXT("mouse: the sliders show the residue's colour (hue %.1f)"), Hue ? Hue->GetValue() : -1.f));
			// Two rows given one colour: both accepted.
			UScanColorChoice::SetHSV(UScanColorChoice::Residue, G.ScanHSVMark);
			Check(UScanColorChoice::HasChosen(UScanColorChoice::Residue) && UScanColorChoice::HasChosen(UScanColorChoice::Scan)
				&& UScanColorChoice::GetColor(UScanColorChoice::Residue).Equals(UScanColorChoice::GetColor(UScanColorChoice::Scan), 1.e-4f),
				FString::Printf(TEXT("same colour: the Residue row given the Scan row's colour %s, both kept"), *Describe(OnScreen(UScanColorChoice::GetColor(UScanColorChoice::Scan)))));
			return 0.f;
		}));
		AddShot(S, TEXT("_Legend_SameColour"));
		S.Add(Do(TEXT("same colour: the page"), []() { CheckPatchesNow(TEXT("_Legend_SameColour"), TEXT("same colour")); return 0.f; }));
		S.Add(Do(TEXT("keys: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));
		S.Add(Do(TEXT("keys: back to the pause menu; the file written"), []()
		{
			const AStdPlayerController* C = StdPC();
			Check(Top() == Menu() && Menu() && C && C->IsPausedByMenu(), FString::Printf(TEXT("the back key closes the page to the pause menu (top screen %s, paused %d)"), *GetNameSafe(Top()), C && C->IsPausedByMenu() ? 1 : 0));
			FString Got;
			const bool bOk = StoreShows(ReadFileNow(TEXT("GameUserSettings_TwoChosen")), ReadChoice(*Store()), Got);
			Check(bOk && UScanColorChoice::HasChosen(UScanColorChoice::Scan), FString::Printf(TEXT("written when the page closes: the file holds the colours chosen: %s"), *Got));
			// The game's colours again in memory for the checks of the page as before (not written).
			ApplyChoice(TMap<FString, FString>());
			return 0.f;
		}));

		// --- the mouse, as before ---
		S.Add(Do(TEXT("mouse: click Legend"), []() { const URunPauseMenuWidget* M = Menu(); Check(Click(M ? M->GetLegendButton() : nullptr), TEXT("mouse: a click on Legend")); return 0.8f; }));
		S.Add(Do(TEXT("mouse: the page opened"), []()
		{
			Check(Legend() != nullptr, FString::Printf(TEXT("mouse: the click opens the legend (top screen %s)"), *GetNameSafe(Top())));
			return 0.f;
		}));
		S.Add(Do(TEXT("mouse: click Back"), []() { const ULegendScreenWidget* L = Legend(); Check(Click(L ? L->GetEntryButton(INDEX_NONE) : nullptr), TEXT("mouse: a click on the back entry")); return 0.6f; }));
		S.Add(Do(TEXT("mouse: back to the pause menu"), []()
		{
			Check(Top() == Menu() && Menu(), FString::Printf(TEXT("mouse: the back entry closes the page to the pause menu (top screen %s)"), *GetNameSafe(Top())));
			return 0.f;
		}));

		// --- the archive, as before ---
		S.Add(Do(TEXT("archive: click Archive"), []() { const URunPauseMenuWidget* M = Menu(); Check(Click(M ? M->GetArchiveButton() : nullptr), TEXT("archive: a click on Archive")); return 0.8f; }));
		S.Add(Do(TEXT("archive: its screen"), []()
		{
			const UArchiveScreenWidget* A = Cast<UArchiveScreenWidget>(Top());
			const int32 Items = UArchiveScreenWidget::ListItems(W()).Num();
			const FString Labels = TimeStateDebug::DescribeChoiceList(W());
			Check(A && A->GetEntryCount() == Items && Items > 0 && A->GetEntryButton(INDEX_NONE),
				FString::Printf(TEXT("archive: its screen lists the archive's %d items and Back (%s)"), Items, *Labels));
			return 0.f;
		}));
		S.Add(Do(TEXT("archive: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));
		S.Add(Do(TEXT("archive: back to the pause menu"), []()
		{
			Check(Top() == Menu() && Menu(), FString::Printf(TEXT("archive: the back key closes it to the pause menu (top screen %s)"), *GetNameSafe(Top())));
			return 0.f;
		}));

		// --- the entity found ---
		S.Add(Do(TEXT("found: tls.Run.EntityFound 1"), []()
		{
			if (GEngine)
			{
				GEngine->Exec(W(), TEXT("tls.Run.EntityFound 1"));
			}
			const URunSubsystem* R = Run();
			Check(R && R->IsEntityFound(), TEXT("found: tls.Run.EntityFound 1 sets the run's state"));
			const URunPauseMenuWidget* M = Menu();
			Check(Click(M ? M->GetLegendButton() : nullptr), TEXT("found: a click on Legend"));
			return 0.8f;
		}));
		AddShot(S, TEXT("Legend_FourRows"));
		S.Add(Do(TEXT("found: four rows"), []()
		{
			CheckPage(TEXT("Legend_FourRows"), { TEXT("Scan"), TEXT("Residue"), TEXT("Interactable"), TEXT("Entity") }, TEXT("found"));
			const FShot* Shot = ShotOf(TEXT("Legend_FourRows"));
			Note(FString::Printf(TEXT("found: %d pixels of the entity's colour on the page"), Shot ? EntityPixels(*Shot) : -1));
			return 0.f;
		}));
		S.Add(Do(TEXT("found: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));

		// --- one owner ---
		S.Add(Do(TEXT("one owner: ScanColors.Residue changed for the session"), []()
		{
			UTheLastShiftSettings* Settings = GetMutableDefault<UTheLastShiftSettings>();
			G.bColorsChanged = true;
			Settings->ScanColors.Residue = FLinearColor(1.f, 0.85f, 0.1f, 1.f);
			Note(FString::Printf(TEXT("one owner: ScanColors.Residue %s -> %s for the session"), *G.SavedColors.Residue.ToString(), *Settings->ScanColors.Residue.ToString()));
			const URunPauseMenuWidget* M = Menu();
			Check(Top() == M && Click(M ? M->GetLegendButton() : nullptr), TEXT("one owner: the page opened again"));
			return 0.8f;
		}));
		AddShot(S, TEXT("_Legend_ResidueChanged"));
		S.Add(Do(TEXT("one owner: only the residue's patch changed"), []()
		{
			const ULegendScreenWidget* L = Legend();
			const FShot* Shot = ShotOf(TEXT("_Legend_ResidueChanged"));
			for (int32 I = 0; L && Shot && I < L->GetRowCount(); ++I)
			{
				const FName Row = L->GetRowName(I);
				const FPatchRead Now = ReadPatch(*Shot, L->GetPatch(I), ULegendScreenWidget::GetRowColor(Row));
				if (Row == TEXT("Residue"))
				{
					const FPatchRead Old = ReadPatch(*Shot, L->GetPatch(I), G.SavedColors.Residue);
					Check(Now.bOk && !Old.bOk, FString::Printf(TEXT("one owner: the residue's patch in the new colour: %s; against the old colour: %d lit, %d off its hue"),
						*DescribeRead(Now), Old.Lit, Old.OffHue));
					continue;
				}
				const FPatchRead* Before = G.Before.Find(Row);
				const bool bSame = Before && Now.bOk && FMath::Abs(Now.Mean[0] - Before->Mean[0]) <= 3.0 && FMath::Abs(Now.Mean[1] - Before->Mean[1]) <= 3.0
					&& FMath::Abs(Now.Mean[2] - Before->Mean[2]) <= 3.0 && FMath::Abs(Now.Lit - Before->Lit) <= FMath::Max(4, Before->Lit / 20);
				Check(bSame, FString::Printf(TEXT("one owner: row %s unchanged (lit %d, core mean (%.1f, %.1f, %.1f); before lit %d, (%.1f, %.1f, %.1f))"), *Row.ToString(), Now.Lit,
					Now.Mean[0], Now.Mean[1], Now.Mean[2], Before ? Before->Lit : -1, Before ? Before->Mean[0] : -1.0, Before ? Before->Mean[1] : -1.0, Before ? Before->Mean[2] : -1.0));
			}
			Check(L && Shot && L->GetRowCount() == 4, TEXT("one owner: the page read with its four rows"));
			GetMutableDefault<UTheLastShiftSettings>()->ScanColors = G.SavedColors;
			G.bColorsChanged = false;
			return 0.f;
		}));
		S.Add(Do(TEXT("one owner: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));

		// --- the game's colours in a scan, and the home AI's text (the controls) ---
		S.Add(Do(TEXT("before: close the menu"), []() { CloseMenu(); return 0.6f; }));
		AddTextShot(S, TEXT("Before"));
		AddScanScene(S, TEXT("Scan_GameColours"), true, true);

		// --- the four colours changed on the page ---
		AddOpenLegend(S, TEXT("change"));
		AddKey(S, EKeys::Down, TEXT("the Residue row"), []() { return RowButton(1); });
		AddKey(S, EKeys::Down, TEXT("the Interactable row"), []() { return RowButton(2); });
		AddKey(S, EKeys::Down, TEXT("the Entity row"), []() { return RowButton(3); });
		S.Add(Do(TEXT("found: Enter picks the Entity row; Right on its hue"), []()
		{
			SlateKey(EKeys::Enter);
			const ULegendScreenWidget* L = Legend();
			Check(L && L->GetPickedIndex() == 3 && IsFocused(SliderOf(0)), FString::Printf(TEXT("found: the Entity row picked with the keys like the others (picked %d)"), L ? L->GetPickedIndex() : -2));
			SlateKey(EKeys::Right);
			Check(UScanColorChoice::HasChosen(UScanColorChoice::Entity), TEXT("found: Right on its hue is the player's choice for the entity"));
			// The four colours set to their targets.
			ApplyTargets();
			return 0.2f;
		}));
		AddShot(S, TEXT("Legend_FourChanged"));
		S.Add(Do(TEXT("changed: the page"), []() { CheckPatchesNow(TEXT("Legend_FourChanged"), TEXT("changed")); return 0.f; }));
		S.Add(Do(TEXT("changed: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));
		S.Add(Do(TEXT("changed: the file"), []()
		{
			CheckStore(ReadFileNow(TEXT("GameUserSettings_FourChanged")), TargetChoice(), TEXT("changed: the page closed, a copy of the file on disk holds the four"));
			return 0.f;
		}));
		S.Add(Do(TEXT("changed: keys to Legend"), []()
		{
			// The pause menu focuses its first entry again as the page closes.
			const URunPauseMenuWidget* M = Menu();
			if (M && M->GetLegendButton())
			{
				M->GetLegendButton()->SetFocus();
			}
			return 0.4f;
		}));
		AddShot(S, TEXT("_PauseMenu_After"), 0.2f);
		S.Add(Do(TEXT("home's tint after"), []()
		{
			FColor Now;
			int32 Count = 0;
			const bool bOk = MeasureAccent(TEXT("_PauseMenu_After"), Now, Count);
			Check(bOk && G.bAccentBefore && Near(Now, G.AccentBefore, 3), FString::Printf(TEXT("home's tint: the focused Legend entry's median %s over %d pixels against %s before (3 levels)"), *Describe(Now), Count, *Describe(G.AccentBefore)));
			const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
			Note(FString::Printf(TEXT("home's tint %s, the accent %s, the twin's %s, the ready cue %s, the home AI's text %s: the player's colours touch none of them"),
				*Settings->SurfaceLook.Home.Tint.ToString(), *StdUIStyle::GetAccentColor().ToString(), *Settings->SurfaceLook.Twin.Tint.ToString(), *Settings->ScanColors.ReadyCue.ToString(), *Settings->TextColors.HomeAI.ToString()));
			return 0.f;
		}));
		S.Add(Do(TEXT("changed: close the menu"), []() { CloseMenu(); return 0.6f; }));
		AddScanScene(S, TEXT("Scan_FourChanged"), true, true);
		AddTextShot(S, TEXT("After"));

		// --- Reset ---
		AddOpenLegend(S, TEXT("reset"));
		AddKey(S, EKeys::Down, TEXT("the Residue row"), []() { return RowButton(1); });
		AddKey(S, EKeys::Down, TEXT("the Interactable row"), []() { return RowButton(2); });
		AddKey(S, EKeys::Down, TEXT("the Entity row"), []() { return RowButton(3); });
		AddKey(S, EKeys::Down, TEXT("Reset"), []() { return ResetEntry(); });
		S.Add(Do(TEXT("reset: Enter on Reset"), []() { SlateKey(EKeys::Enter); return 0.3f; }));
		AddShot(S, TEXT("Legend_AfterReset"), 0.2f);
		S.Add(Do(TEXT("reset: the game's colours"), []()
		{
			bool bNone = true;
			for (const FName& Entry : UScanColorChoice::GetEntries())
			{
				bNone &= !UScanColorChoice::HasChosen(Entry) && UScanColorChoice::GetColor(Entry).Equals(UScanColorChoice::GetGameColor(Entry));
			}
			Check(bNone, TEXT("reset: every colour is ScanColors's again, none chosen"));
			CheckPatchesNow(TEXT("Legend_AfterReset"), TEXT("reset"));
			CheckStore(ReadFileNow(TEXT("GameUserSettings_AfterReset")), TMap<FString, FString>(), TEXT("reset: written at once, the file holds no colour"));
			return 0.f;
		}));
		S.Add(Do(TEXT("reset: close the menu"), []() { CloseMenu(); return 0.6f; }));
		AddScanScene(S, TEXT("Scan_AfterReset"), false, false);

		// --- a settings file of before ---
		S.Add(Do(TEXT("a settings file of before"), []()
		{
			const FString Path = OldFilePath();
			const bool bThere = IFileManager::Get().FileExists(*Path);
			const UStdUserSettings* Old = bThere ? LoadFromFile(Path) : nullptr;
			bool bGame = Old != nullptr;
			for (const FName& Entry : UScanColorChoice::GetEntries())
			{
				bGame &= Old && UScanColorChoice::GetColorIn(*Old, Entry).Equals(UScanColorChoice::GetGameColor(Entry));
			}
			Check(Old && FMath::IsNearlyEqual(Old->GetMasterVolume(), 0.35f, 0.001f) && FMath::IsNearlyEqual(Old->GetMusicVolume(), 0.45f, 0.001f) && FMath::IsNearlyEqual(Old->GetSfxVolume(), 0.55f, 0.001f)
				&& !Old->HasChosen(EStdVideoOption::FrameRateLimit) && !Old->HasChosen(EStdVideoOption::AntiAliasing) && !Old->HasChosen(EStdVideoOption::VSync) && Old->GetProjectValueNames().Num() == 0 && bGame,
				FString::Printf(TEXT("%s: its volumes %.2f, %.2f, %.2f, no video option chosen, no colour chosen: the game's colours"), *Path, Old ? Old->GetMasterVolume() : -1.f, Old ? Old->GetMusicVolume() : -1.f, Old ? Old->GetSfxVolume() : -1.f));
			return 0.f;
		}));

		// --- nothing new kept in the run's save ---
		S.Add(Do(TEXT("nothing new kept"), []()
		{
			Check(URunSaveGame::CurrentVersion == 5, FString::Printf(TEXT("the save's version URunSaveGame::CurrentVersion is %d (5 at the commit before)"), URunSaveGame::CurrentVersion));
			const FString Snapshot = FieldNames(FAreaSnapshot::StaticStruct());
			Check(Snapshot == TEXT("ActIndex,BatteryFraction,HomeSecondsElapsed,BankedEnergy,Archive,bEntityFound,bFirstContact"),
				FString::Printf(TEXT("a snapshot's fields are those of the commit before: %s"), *Snapshot));
			const FString Archive = FieldNames(FSuitArchive::StaticStruct());
			const FString Save = FieldNames(URunSaveGame::StaticClass());
			Note(FString::Printf(TEXT("the archive's fields: %s; the save's: %s"), *Archive, *Save));
			Check(Save == TEXT("Version,Snapshots,bHasReturn,Return"), FString::Printf(TEXT("the save's fields are those of the commit before: %s"), *Save));

			FString Line;
			FScanColors Ini;
			const bool bRead = GConfig && GConfig->GetString(TEXT("/Script/TheLastShift.TheLastShiftSettings"), TEXT("ScanColors"), Line, GGameIni)
				&& FScanColors::StaticStruct()->ImportText(*Line, &Ini, nullptr, PPF_None, GLog, TEXT("ScanColors")) != nullptr;
			const FScanColors& Now = UTheLastShiftSettings::GetScanColors();
			const bool bSame = bRead && Now.Scan.Equals(Ini.Scan) && Now.ReadyCue.Equals(Ini.ReadyCue) && Now.Residue.Equals(Ini.Residue) && Now.Entity.Equals(Ini.Entity)
				&& Now.Interactable.Equals(Ini.Interactable);
			Check(bSame, FString::Printf(TEXT("every colour of ScanColors is the ini's (put back after the session's change): %s"), *Line));
			return 0.f;
		}));

		// --- kept: tls.Run.ClearSave and a new run; the restart run next ---
		S.Add(Do(TEXT("kept: the four changed again and written; tls.Run.ClearSave"), []()
		{
			ApplyTargets();
			UScanColorChoice::Save();
			const FString Marker = FString::Printf(TEXT("Saved=%s\nTarget=%s\n"), *DescribeChoice(G.SavedChoice).Replace(TEXT("\n"), TEXT(" ")), *DescribeChoice(TargetChoice()));
			TArray<FString> Lines;
			for (const FName& Entry : UScanColorChoice::GetEntries())
			{
				const FString Key = UScanColorChoice::GetStoreKey(Entry);
				const FString* Saved = G.SavedChoice.Find(Key);
				Lines.Add(FString::Printf(TEXT("Saved|%s|%s"), *Key, Saved ? **Saved : TEXT("-")));
				Lines.Add(FString::Printf(TEXT("Target|%s|%s"), *Key, *TargetChoice().FindRef(Key)));
			}
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(RestartPath()), true);
			const bool bWrote = FFileHelper::SaveStringArrayToFile(Lines, *RestartPath());
			G.bRestartPending = bWrote;
			Check(bWrote, FString::Printf(TEXT("kept: %s written for the restart run (%s)"), *RestartPath(), *Marker.Replace(TEXT("\n"), TEXT("; "))));
			if (GEngine)
			{
				GEngine->Exec(W(), TEXT("tls.Run.ClearSave"));
			}
			CheckStore(Store(), TargetChoice(), TEXT("kept: tls.Run.ClearSave leaves them in memory"));
			CheckStore(ReadFileNow(TEXT("GameUserSettings_AfterClearSave")), TargetChoice(), TEXT("kept: tls.Run.ClearSave leaves them in the file"));
			URunSubsystem* R = Run();
			G.bTravelAllowed = true;
			Check(R && R->StartNewRun(), TEXT("kept: a new run starts (travel to the first area)"));
			return 2.0f;
		}));
		AddReady(S, true);
		S.Add(Do(TEXT("kept: after the new run"), []()
		{
			const URunSubsystem* R = Run();
			Check(R && R->GetActIndex() == 1 && !R->IsEntityFound(), FString::Printf(TEXT("kept: the new run in area 1 (act %d), the entity not found"), R ? R->GetActIndex() : -1));
			CheckStore(Store(), TargetChoice(), TEXT("kept: a new run leaves them in memory"));
			CheckStore(ReadFileNow(TEXT("GameUserSettings_AfterNewRun")), TargetChoice(), TEXT("kept: a new run leaves them in the file"));
			const UScanDirectorComponent* D = Director();
			const ULidarScanComponent* Lidar = D ? D->GetLidarScan() : nullptr;
			Check(Lidar && Lidar->PointColor.Equals(UScanColorChoice::GetColor(UScanColorChoice::Scan), 1.e-4f),
				FString::Printf(TEXT("kept: the new map's director pushes the chosen scan colour %s"), Lidar ? *Lidar->PointColor.ToString() : TEXT("-")));
			return 0.f;
		}));
	}

	static void BuildRestart(TArray<FStep>& S)
	{
		AddReady(S, true);
		S.Add(Do(TEXT("restart: the marker and the colours the file holds"), []()
		{
			TArray<FString> Lines;
			const bool bRead = FFileHelper::LoadFileToStringArray(Lines, *RestartPath());
			TMap<FString, FString> Target;
			G.SavedChoice.Reset();
			for (const FString& Line : Lines)
			{
				TArray<FString> Parts;
				Line.ParseIntoArray(Parts, TEXT("|"), false);
				if (Parts.Num() == 3 && Parts[2] != TEXT("-"))
				{
					(Parts[0] == TEXT("Saved") ? G.SavedChoice : Target).Add(Parts[1], Parts[2]);
				}
			}
			G.bChoiceSaved = bRead;
			Check(bRead && Target.Num() == 4, FString::Printf(TEXT("restart: %s read (%d lines), the four targets and the player's colours as the main run found them: %s"), *RestartPath(), Lines.Num(), *DescribeChoice(G.SavedChoice)));
			CheckStore(Store(), Target, TEXT("restart: a fresh session holds the four from the file"));
			URunSubsystem* R = Run();
			G.bSaved = R != nullptr;
			G.bSavedFound = R && R->IsEntityFound();
			G.SavedArchive = R ? R->GetArchive() : FSuitArchive();
			G.SavedColors = UTheLastShiftSettings::GetScanColors();
			if (R)
			{
				R->SetEntityFound(true, TEXT("tls.LegendCheck restart"));
			}
			EntityWallsTest::SwitchOff(TEXT("tls.LegendCheck"));
			EntityMotionTest::HoldStill(TEXT("tls.LegendCheck"));
			G.bScopes = true;
			const UScanDirectorComponent* D = Director();
			Check(D && D->GetLidarScan() && D->GetLidarScan()->GetScanCount() == 0, FString::Printf(TEXT("restart: no scan yet in this session (%d)"), D && D->GetLidarScan() ? D->GetLidarScan()->GetScanCount() : -1));
			return 0.f;
		}));
		AddScanScene(S, TEXT("Restart_FirstScan"), false, true);
		AddOpenLegend(S, TEXT("restart"));
		AddShot(S, TEXT("_Restart_Page"));
		S.Add(Do(TEXT("restart: the page"), []() { CheckPatchesNow(TEXT("_Restart_Page"), TEXT("restart: the page")); return 0.f; }));
		S.Add(Do(TEXT("restart: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));
		S.Add(Do(TEXT("restart: the player's colours put back"), []()
		{
			ApplyChoice(G.SavedChoice);
			UScanColorChoice::Save();
			G.bChoiceSaved = false;
			CheckStore(Store(), G.SavedChoice, TEXT("restart: the player's colours put back in memory"));
			CheckStore(ReadFileNow(TEXT("GameUserSettings_PutBack")), G.SavedChoice, TEXT("restart: and in the file"));
			IFileManager::Get().Delete(*RestartPath());
			Check(!IFileManager::Get().FileExists(*RestartPath()), TEXT("restart: the marker removed"));
			CloseMenu();
			return 0.3f;
		}));
	}

	static void BuildPrologue(TArray<FStep>& S)
	{
		AddReady(S, false);
		S.Add(Do(TEXT("prologue: the map's state"), []()
		{
			Check(!URunSubsystem::IsReturnStateOf(W()) && URunSubsystem::GetPrologueStageOf(W()) != 0,
				FString::Printf(TEXT("prologue: %s, stage %d, not in its return state"), *G.Map, URunSubsystem::GetPrologueStageOf(W())));
			Check(!ULegendScreenWidget::IsOfferedIn(W()), TEXT("prologue: the legend is not offered"));
			Check(OpenMenu(), TEXT("prologue: the pause menu opens"));
			return 0.8f;
		}));
		S.Add(Do(TEXT("prologue: no Legend entry"), []()
		{
			const URunPauseMenuWidget* M = Menu();
			const UButton* LegendButton = M ? M->GetLegendButton() : nullptr;
			Check(LegendButton && LegendButton->GetVisibility() == ESlateVisibility::Collapsed, FString::Printf(TEXT("prologue: the pause menu has no Legend entry (all its entries: %s)"), *DescribeMenu(false)));
			const FString Shown = DescribeMenu(true);
			const URunSubsystem* R = Run();
			const FString Want = R && R->HasArchiveItems()
				? TEXT("Button_Resume=Resume, Button_Archive=Archive, Button_Settings=Settings, Button_MainMenu=Main menu, Button_Quit=Quit")
				: TEXT("Button_Resume=Resume, Button_Settings=Settings, Button_MainMenu=Main menu, Button_Quit=Quit");
			Check(Shown == Want, FString::Printf(TEXT("prologue: its other entries as before: %s"), *Shown));
			CloseMenu();
			return 0.5f;
		}));
	}

	static void Start(bool bQuit, bool bRestart)
	{
		if (G.Ticker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(G.Ticker);
		}
		G = FRun();
		G.bQuit = bQuit;
		G.bRestart = bRestart;
		UWorld* World = W();
		G.Map = World ? FPackageName::GetShortName(UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())) : FString(TEXT("none"));
		if (World && URunSubsystem::GetPrologueStageOf(World) != 0 && !URunSubsystem::IsReturnStateOf(World))
		{
			BuildPrologue(G.Steps);
		}
		else if (World && URunSubsystem::GetActIndexOf(World) > 0)
		{
			if (bRestart)
			{
				BuildRestart(G.Steps);
			}
			else
			{
				BuildArea(G.Steps);
			}
		}
		else
		{
			Check(false, FString::Printf(TEXT("tls.LegendCheck runs in an area map or in a prologue map before area 1 (here: %s)"), *G.Map));
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck: %s%s, %d steps."), *G.Map, bRestart ? TEXT(" (restart)") : TEXT(""), G.Steps.Num());
		G.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsLegendCheckCommand(
	TEXT("tls.LegendCheck"),
	TEXT("tls.LegendCheck [Quit=0 | restart]: (PIE in a window of its own, a fresh session) the colour legend of the pause menu and the player's colours chosen on it. In an area map: the entries, Legend reached with the keys and the mouse, the run still behind the page, the rows, the keys through rows, sliders and entries, a row picked, Left and Right on its sliders, the brightness floor, a mouse drag, one colour for two rows, the entity's row once found, one owner, the four colours changed: the page, the file, a scan; home's tint, the ready cue and the home AI's text unchanged; Reset; a settings file of before; the run's save unchanged; tls.Run.ClearSave and a new run keep them. 'restart' (a fresh session after it): the colours at the first scan and on the page, then the player's colours put back. In a prologue map before area 1: no Legend entry. Shots to Saved/Screenshots/Brief56."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*)
	{
		const bool bRestart = Args.Num() > 0 && Args[0].Equals(TEXT("restart"), ESearchCase::IgnoreCase);
		LegendCheck::Start(!bRestart && Args.Num() > 0 && FCString::Atoi(*Args[0]) != 0, bRestart);
	}));

#endif // !UE_BUILD_SHIPPING
