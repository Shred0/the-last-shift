// SPDX-License-Identifier: MIT

// tls.LegendCheck [Quit] (Brief 32): the colour legend, a page of the pause menu. Development builds only. Run it in PIE in
// a window of its own (a shot then holds the game's interface), on a fresh session.
//  - In an area map (Area1_Hull in the report): the pause menu's entries in order (Resume, Archive, Legend, Settings, Main
//    menu, Quit, with their labels), Legend reached with the keys (Down from Resume) and opened with Enter, the run
//    standing still behind the page, the back key closing it to the pause menu, the mouse opening it and its back entry
//    closing it; the entity not found: three rows in order (Scan, Residue, Interactable), each patch's lit pixels within
//    12 degrees of hue of its colour in ScanColors and their core within 20 levels of it, each label the owner's, in the
//    style's font and inside its row, no pixel of the entity's colour on the page; the entity found (tls.Run.EntityFound 1):
//    a fourth row, its patch in the entity's colour; one owner: ScanColors.Residue changed for the session changes the
//    residue's patch on the page opened again and no other; nothing new kept: the save's version and the fields of a
//    snapshot, of the archive and of the save as they were; the archive's entry and screen as before; ScanColors as the
//    ini holds them. Shots to Saved/Screenshots/Brief32: the pause menu with Legend focused, the page with three rows and
//    with four.
//  - In Prologue_Home (its departure state) or Prologue_Arrival: the pause menu has no Legend entry, its other entries as before.
// It puts back the entity's found state, the archive and the colours, and closes the pause menu.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Area/AreaGenerator.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/StdPlayerController.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Run/ArchiveScreenWidget.h"
#include "Run/LegendScreenWidget.h"
#include "Run/RunPauseMenuWidget.h"
#include "Run/RunSaveGame.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "TheLastShift.h"
#include "Time/TimeStateSubsystem.h"
#include "TlsDebugCommon.h"
#include "UI/StdPauseMenuWidget.h"
#include "UI/StdUIStyle.h"
#include "UnrealClient.h"
#include "UObject/UnrealType.h"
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

	struct FRun
	{
		TArray<FStep> Steps;
		int32 Next = 0;
		double WaitUntil = 0.0;
		double StepStarted = -1.0;
		int32 Passed = 0;
		int32 Failed = 0;
		bool bQuit = false;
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
		// between steps
		double RunSecondsMark = 0.0;
		TMap<FName, FPatchRead> Before;
	};
	static FRun G;

	static const TCHAR* ShotFolder = TEXT("Brief32");

	static UWorld* W() { return TimeStateDebug::ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static AStdPlayerController* StdPC() { return Cast<AStdPlayerController>(PC()); }
	static APawn* Pawn() { const APlayerController* C = PC(); return C ? C->GetPawn() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UStdScreenWidget* Top() { return TimeStateDebug::TopScreen(W()); }
	static URunPauseMenuWidget* Menu() { const AStdPlayerController* C = StdPC(); return C ? Cast<URunPauseMenuWidget>(C->GetPauseMenu()) : nullptr; }
	static ULegendScreenWidget* Legend() { return Cast<ULegendScreenWidget>(Top()); }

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

	/** A shot of the game's window with its interface (PIE in a window of its own); a name starting with _ is not saved. */
	static void AddShot(TArray<FStep>& S, const FString& Name, float Settle = 0.4f)
	{
		S.Add(Do(Name + TEXT(": settle"), [Settle]() { return Settle; }));
		S.Add(Do(Name + TEXT(": shot"), [Name]()
		{
			if (!G.ShotHandle.IsValid())
			{
				G.ShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
			}
			G.ShotName = Name;
			G.bShotReady = false;
			FScreenshotRequest::RequestScreenshot(FString(), true, false);
			return 0.f;
		}));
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

	/**
	 * A patch's pixels on a shot: lit (at least half its colour's level), every lit one within 12 degrees of its colour's
	 * hue; its core (at least 90% of the level), at least half of the lit pixels, whose mean is within 20 levels of the
	 * colour on each channel. Edge pixels of a point, half lit, count as lit (their hue) and not as core (their level).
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
		for (int32 Y = FMath::Max(0, FMath::FloorToInt(Box.Min.Y)); Y < FMath::Min(Shot.Height, FMath::CeilToInt(Box.Max.Y)); ++Y)
		{
			for (int32 X = FMath::Max(0, FMath::FloorToInt(Box.Min.X)); X < FMath::Min(Shot.Width, FMath::CeilToInt(Box.Max.X)); ++X)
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
		const FColor Want = OnScreen(UTheLastShiftSettings::GetScanColors().Entity);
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

	// --- input ---

	static void SlateKey(const FKey& Key)
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
		}
	}

	static FVector2D WidgetPoint(const UWidget* Widget)
	{
		if (!Widget)
		{
			return FVector2D::ZeroVector;
		}
		const FGeometry& Geo = Widget->GetCachedGeometry();
		return FVector2D(Geo.GetAbsolutePosition()) + FVector2D(Geo.GetAbsoluteSize()) * 0.5;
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
		Slate.SetCursorPos(Position);
		Slate.RoutePointerMoveEvent(PathAt(Position), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position, TSet<FKey>(),
			EKeys::Invalid, 0.f, FModifierKeysState()), false);
		Slate.RoutePointerDownEvent(PathAt(Position), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position,
			TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		Slate.RoutePointerUpEvent(PathAt(Position), FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Position,
			TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		return true;
	}

	static bool IsFocused(const UWidget* Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		return Slate.IsValid() && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetUserFocusedWidget(0) == Slate;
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
		Check(L->GetEntryCount() == 0 && Back && Back->IsVisible() && BackText && BackText->GetText().EqualTo(URunSceneSubsystem::GetLegendLabel(TEXT("Back"))),
			FString::Printf(TEXT("%s: no entry but the back entry \"%s\""), What, BackText ? *BackText->GetText().ToString() : TEXT("-")));
		for (int32 I = 0; I < L->GetRowCount(); ++I)
		{
			const FName Row = L->GetRowName(I);
			const ULegendPatchWidget* Patch = L->GetPatch(I);
			const FLinearColor Color = ULegendScreenWidget::GetRowColor(Row);
			const FPatchRead R = ReadPatch(*S, Patch, Color);
			G.Before.Add(Row, R);
			Check(R.bOk, FString::Printf(TEXT("%s: row %d (%s), its patch in ScanColors.%s %s at %s: %s"), What, I + 1, *Row.ToString(), *Row.ToString(), *Color.ToString(),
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

	// --- the run ---

	static void PutBack()
	{
		if (G.bColorsChanged)
		{
			GetMutableDefault<UTheLastShiftSettings>()->ScanColors = G.SavedColors;
			G.bColorsChanged = false;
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
		UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck summary (%s, %s): %d checks passed, %d failed."), *G.Map, G.Failed ? TEXT("FAIL") : TEXT("PASS"), G.Passed, G.Failed);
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

	static void BuildArea(TArray<FStep>& S)
	{
		AddReady(S, true);
		S.Add(Do(TEXT("save the run's state; the entity not found; one log in the archive"), []()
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
			R->SetEntityFound(false, TEXT("tls.LegendCheck"));
			if (!R->HasArchiveItems())
			{
				R->StoreLogEntries({ 1 });
			}
			Note(FString::Printf(TEXT("the run: act %d, the entity found %d (put back at the end), the archive %d logs and %d parts"), R->GetActIndex(), G.bSavedFound ? 1 : 0,
				G.SavedArchive.LogOrders.Num(), G.SavedArchive.TwinPartsPlayed));
			Check(ULegendScreenWidget::IsOfferedIn(W()), FString::Printf(TEXT("the legend is offered in %s (act %d)"), *G.Map, R->GetActIndex()));
			return 0.2f;
		}));

		// --- the pause menu and its entries ---
		S.Add(Do(TEXT("pause menu: open"), []()
		{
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
		S.Add(Do(TEXT("keys: Enter opens the page"), []() { SlateKey(EKeys::Enter); return 0.8f; }));
		S.Add(Do(TEXT("the page: open, the run still"), []()
		{
			Check(Legend() != nullptr, FString::Printf(TEXT("keys: Enter on Legend opens the legend (top screen %s)"), *GetNameSafe(Top())));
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
			const ULegendScreenWidget* L = Legend();
			Check(L && IsFocused(L->GetEntryButton(INDEX_NONE)), TEXT("the page: its back entry focused (it has no other)"));
			return 0.f;
		}));
		AddShot(S, TEXT("Legend_ThreeRows"));
		S.Add(Do(TEXT("the page: three rows"), []()
		{
			CheckPage(TEXT("Legend_ThreeRows"), { TEXT("Scan"), TEXT("Residue"), TEXT("Interactable") }, TEXT("not found"));
			const FShot* Shot = ShotOf(TEXT("Legend_ThreeRows"));
			const int32 Entity = Shot ? EntityPixels(*Shot) : -1;
			Check(Entity == 0, FString::Printf(TEXT("not found: no pixel of the entity's colour %s anywhere on the page (%d)"), *Describe(OnScreen(UTheLastShiftSettings::GetScanColors().Entity)), Entity));
			return 0.f;
		}));
		S.Add(Do(TEXT("keys: the back key"), []() { SlateKey(EKeys::Escape); return 0.6f; }));
		S.Add(Do(TEXT("keys: back to the pause menu"), []()
		{
			const AStdPlayerController* C = StdPC();
			Check(Top() == Menu() && Menu() && C && C->IsPausedByMenu(), FString::Printf(TEXT("the back key closes the page to the pause menu (top screen %s, paused %d)"), *GetNameSafe(Top()), C && C->IsPausedByMenu() ? 1 : 0));
			return 0.f;
		}));

		// --- the mouse ---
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

		// --- nothing new kept; nothing else changed ---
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
		S.Add(Do(TEXT("pause menu: close"), []()
		{
			CloseMenu();
			return 0.5f;
		}));
		S.Add(Do(TEXT("closed"), []()
		{
			const AStdPlayerController* C = StdPC();
			const UTimeStateSubsystem* T = TS();
			Check(C && !C->IsPausedByMenu() && T && !T->IsRunFrozen(), TEXT("the pause menu closed: the run goes on"));
			return 0.f;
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

	static void Start(bool bQuit)
	{
		if (G.Ticker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(G.Ticker);
		}
		G = FRun();
		G.bQuit = bQuit;
		UWorld* World = W();
		G.Map = World ? FPackageName::GetShortName(UWorld::RemovePIEPrefix(World->GetOutermost()->GetName())) : FString(TEXT("none"));
		if (World && URunSubsystem::GetPrologueStageOf(World) != 0 && !URunSubsystem::IsReturnStateOf(World))
		{
			BuildPrologue(G.Steps);
		}
		else if (World && URunSubsystem::GetActIndexOf(World) > 0)
		{
			BuildArea(G.Steps);
		}
		else
		{
			Check(false, FString::Printf(TEXT("tls.LegendCheck runs in an area map or in a prologue map before area 1 (here: %s)"), *G.Map));
		}
		UE_LOG(LogTheLastShift, Display, TEXT("LegendCheck: %s, %d steps."), *G.Map, G.Steps.Num());
		G.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsLegendCheckCommand(
	TEXT("tls.LegendCheck"),
	TEXT("tls.LegendCheck [Quit=0]: (PIE in a window of its own, a fresh session) the colour legend of the pause menu. In an area map: the entries, Legend reached with the keys and the mouse, the run still behind the page, the back key and entry, three rows with the entity not found (patches against ScanColors, labels, no entity colour), four once found, one owner (a colour changed for the session), the save and the snapshot unchanged, the archive as before. In a prologue map before area 1: no Legend entry. Shots to Saved/Screenshots/Brief32."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*)
	{
		LegendCheck::Start(Args.Num() > 0 && FCString::Atoi(*Args[0]) != 0);
	}));

#endif // !UE_BUILD_SHIPPING
