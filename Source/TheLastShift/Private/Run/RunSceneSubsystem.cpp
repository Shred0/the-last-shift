// SPDX-License-Identifier: MIT

#include "Run/RunSceneSubsystem.h"

#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Run/RunEndingWidget.h"
#include "Run/RunSubsystem.h"
#include "Run/RunTextSceneWidget.h"
#include "Run/TheLastShiftSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "TextChannel/TextMarks.h"
#include "Time/HomeStateSubsystem.h"
#include "UI/StdScreenWidget.h"
#include "UI/StdTextSceneWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RunSceneSubsystem)

bool RunScenes::IsOnWhite(ESceneVoice Voice)
{
	return Voice == ESceneVoice::Paradise || Voice == ESceneVoice::EngineerParadise;
}

bool RunScenes::IsInterruptionLine(const TArray<ESceneVoice>& Voices, int32 Index)
{
	if (!Voices.IsValidIndex(Index) || Index == 0)
	{
		return false;
	}
	for (int32 I = 1; I <= Index; ++I)
	{
		if (IsOnWhite(Voices[I - 1]) && !IsOnWhite(Voices[I]))
		{
			return I == Index;
		}
	}
	return false;
}

bool RunScenes::IsPrologueScene(FName Scene)
{
	return Scene == URunSceneSubsystem::PrologueScene();
}

DEFINE_LOG_CATEGORY(LogScenes);

URunSceneSubsystem* URunSceneSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<URunSceneSubsystem>() : nullptr;
}

TArray<FName> URunSceneSubsystem::FindSceneRows(const UDataTable* Table, FName Scene)
{
	TArray<TPair<int32, FName>> Found;
	if (Table && Table->GetRowStruct() && Table->GetRowStruct()->IsChildOf(FSceneRow::StaticStruct()))
	{
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FSceneRow* Row = reinterpret_cast<const FSceneRow*>(Pair.Value);
			if (Row && Row->Scene == Scene)
			{
				Found.Emplace(Row->Order, Pair.Key);
			}
		}
	}
	Found.Sort([](const TPair<int32, FName>& A, const TPair<int32, FName>& B)
	{
		return A.Key != B.Key ? A.Key < B.Key : A.Value.LexicalLess(B.Value);
	});
	TArray<FName> Names;
	for (const TPair<int32, FName>& Pair : Found)
	{
		Names.Add(Pair.Value);
	}
	return Names;
}

TArray<FRunSceneLine> URunSceneSubsystem::BuildScene(FName Scene, const FTextChannelContext& Context) const
{
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	const UDataTable* Table = Settings->LoadScenesTable();
	TArray<FRunSceneLine> Lines;
	for (const FName& RowName : FindSceneRows(Table, Scene))
	{
		const FSceneRow* Row = Table->FindRow<FSceneRow>(RowName, TEXT("Scenes"), false);
		if (!Row)
		{
			continue;
		}
		FRunSceneLine Line;
		Line.RowName = RowName;
		Line.Voice = Row->Voice;
		Line.Cue = Row->Cue;
		if (Row->Voice == ESceneVoice::HomeAI)
		{
			// The home AI's lines degrade exactly like its messages on the channel: same function, same thresholds, same tokens.
			Line.Level = Settings->GetTextLevel(Context.BatteryFraction);
			FAIMessageRow Message;
			Message.Text = Row->Text;
			// StdCore's text scene colours no word: a mark is only stripped, after the shortening that keeps the word whole.
			Line.Text = UTextMarksLibrary::Strip(UTextChannelComponent::ComposeMessage(Message, Line.Level, Context));
		}
		else
		{
			Line.Level = ETextDegradation::Full;
			Line.Text = UTextMarksLibrary::Strip(Row->Text.ToString());
		}
		if (Line.Text.IsEmpty())
		{
			UE_LOG(LogScenes, Log, TEXT("Scene %s: line %s left out (%s at battery %.3f)."), *Scene.ToString(), *RowName.ToString(), LexToString(Line.Level),
				Context.BatteryFraction);
			continue;
		}
		Lines.Add(MoveTemp(Line));
	}
	UE_LOG(LogScenes, Log, TEXT("Scene %s: %d lines from %s (battery %.3f)."), *Scene.ToString(), Lines.Num(), *GetNameSafe(Table), Context.BatteryFraction);
	return Lines;
}

FTextChannelContext URunSceneSubsystem::MakeNewRunContext()
{
	// A new run: the battery starts full and never recharges; no home time has passed.
	FTextChannelContext Context;
	Context.BatteryFraction = 1.0;
	return Context;
}

FTextChannelContext URunSceneSubsystem::MakeRunContext() const
{
	FTextChannelContext Context;
	if (const UHomeStateSubsystem* Home = GetGameInstance() ? GetGameInstance()->GetSubsystem<UHomeStateSubsystem>() : nullptr)
	{
		Context.HomeSecondsElapsed = Home->GetHomeSecondsElapsed();
		Context.BatteryFraction = Home->GetBatteryFraction();
	}
	return Context;
}

// --- Prologue ---

bool URunSceneSubsystem::OpenPrologue(UStdScreenWidget* Parent)
{
	const TArray<FRunSceneLine> Lines = BuildScene(PrologueScene(), MakeNewRunContext());
	if (Lines.IsEmpty() || !Parent)
	{
		UE_LOG(LogScenes, Log, TEXT("Prologue: no line, the new run starts at once."));
		return false;
	}
	URunTextSceneWidget* Screen = Cast<URunTextSceneWidget>(Parent->OpenChildScreen(URunTextSceneWidget::StaticClass()));
	if (!Screen)
	{
		return false;
	}
	Screen->Play(ERunSceneKind::Prologue, PrologueScene(), Lines);
	TrackScreen(Screen, PrologueScene());
	return true;
}

// --- Ending ---

FText URunSceneSubsystem::BuildEndingMessage(ETextDegradation* OutLevel) const
{
	const FTextChannelContext Context = MakeRunContext();
	if (OutLevel)
	{
		*OutLevel = UTheLastShiftSettings::Get()->GetTextLevel(Context.BatteryFraction);
	}
	TArray<FString> Texts;
	for (const FRunSceneLine& Line : BuildScene(EndingScene(), Context))
	{
		Texts.Add(Line.Text);
	}
	return FText::FromString(FString::Join(Texts, TEXT("\n\n")));
}

bool URunSceneSubsystem::IsOpenEndingOffered() const
{
	const URunSubsystem* Run = GetGameInstance() ? GetGameInstance()->GetSubsystem<URunSubsystem>() : nullptr;
	const int32 Required = UTheLastShiftSettings::Get()->GetOpenEndingTwinParts();
	return Run && Required > 0 && Run->GetArchive().TwinPartsPlayed >= Required;
}

URunEndingWidget* URunSceneSubsystem::OpenEnding(UStdScreenWidget* Parent)
{
	URunEndingWidget* Screen = Parent ? Cast<URunEndingWidget>(Parent->OpenChildScreen(URunEndingWidget::StaticClass())) : nullptr;
	if (Screen)
	{
		Screen->Configure();
		TrackScreen(Screen, EndingScene());
	}
	return Screen;
}

UStdScreenWidget* URunSceneSubsystem::OpenPendingEnding(UStdScreenWidget* Parent)
{
	const FName Chosen = ChosenEnding;
	ChosenEnding = NAME_None;
	if (Chosen.IsNone())
	{
		return OpenEnding(Parent);
	}
	// Chosen in the battery's chamber: the ending's scene on that ending's text alone.
	const TArray<FRunSceneLine> Lines = BuildEndingText(Chosen);
	URunTextSceneWidget* Screen = Parent && !Lines.IsEmpty() ? Cast<URunTextSceneWidget>(Parent->OpenChildScreen(URunTextSceneWidget::StaticClass())) : nullptr;
	if (!Screen)
	{
		UE_LOG(LogScenes, Warning, TEXT("Ending %s chosen in the chamber: no text (%d lines); the main menu shows."), *Chosen.ToString(), Lines.Num());
		if (URunSubsystem* Run = GetGameInstance() ? GetGameInstance()->GetSubsystem<URunSubsystem>() : nullptr)
		{
			Run->SetReturningHome(false, TEXT("the chosen ending has no text"));
		}
		return nullptr;
	}
	UE_LOG(LogScenes, Log, TEXT("Ending %s chosen in the chamber: its text alone."), *Chosen.ToString());
	Screen->Play(ERunSceneKind::EndingText, Chosen, Lines);
	TrackScreen(Screen, EndingScene());
	return Screen;
}

FText URunSceneSubsystem::GetEndingLabel(FName Ending)
{
	if (Ending == TEXT("Inject"))
	{
		return NSLOCTEXT("TheLastShift", "EndingInject", "Inject the harvest");
	}
	if (Ending == TEXT("Open"))
	{
		return NSLOCTEXT("TheLastShift", "EndingOpen", "Open the structure");
	}
	return FText::GetEmpty();
}

FText URunSceneSubsystem::GetChooseLabel()
{
	return NSLOCTEXT("TheLastShift", "ChamberChoose", "Choose");
}

FText URunSceneSubsystem::GetLegendLabel(FName Row)
{
	if (Row == TEXT("Scan"))
	{
		return NSLOCTEXT("TheLastShift", "LegendScan", "Structure");
	}
	if (Row == TEXT("Residue"))
	{
		return NSLOCTEXT("TheLastShift", "LegendResidue", "Residue");
	}
	if (Row == TEXT("Interactable"))
	{
		return NSLOCTEXT("TheLastShift", "LegendInteractable", "Terminals and doors");
	}
	if (Row == TEXT("Entity"))
	{
		return NSLOCTEXT("TheLastShift", "LegendEntity", "Marked");
	}
	if (Row == TEXT("Title"))
	{
		return NSLOCTEXT("TheLastShift", "LegendTitle", "Legend");
	}
	if (Row == TEXT("Back"))
	{
		return NSLOCTEXT("TheLastShift", "LegendBack", "Back");
	}
	// The page's sliders and its entry that puts the game's colours back.
	if (Row == TEXT("Hue"))
	{
		return NSLOCTEXT("TheLastShift", "LegendHue", "Hue");
	}
	if (Row == TEXT("Saturation"))
	{
		return NSLOCTEXT("TheLastShift", "LegendSaturation", "Saturation");
	}
	if (Row == TEXT("Brightness"))
	{
		return NSLOCTEXT("TheLastShift", "LegendBrightness", "Brightness");
	}
	if (Row == TEXT("Reset"))
	{
		return NSLOCTEXT("TheLastShift", "LegendReset", "Reset");
	}
	return FText::GetEmpty();
}

void URunSceneSubsystem::SetChosenEnding(FName Ending)
{
	ChosenEnding = Ending;
	UE_LOG(LogScenes, Log, TEXT("Ending chosen in the chamber: %s."), Ending.IsNone() ? TEXT("none") : *Ending.ToString());
}

void URunSceneSubsystem::TrackScreen(UStdScreenWidget* Screen, FName Scene)
{
	for (auto It = OpenScreens.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	OpenScreens.Add(Screen, Scene);
	Screen->OnScreenClosed.AddUniqueDynamic(this, &URunSceneSubsystem::HandleSceneScreenClosed);
	UE_LOG(LogScenes, Log, TEXT("Scene %s: its screen opened."), *Scene.ToString());
	OnSceneScreenChanged.Broadcast(Scene, true);
}

void URunSceneSubsystem::HandleSceneScreenClosed(UStdScreenWidget* Screen)
{
	FName Scene;
	if (!OpenScreens.RemoveAndCopyValue(Screen, Scene))
	{
		return;
	}
	UE_LOG(LogScenes, Log, TEXT("Scene %s: its screen closed."), *Scene.ToString());
	// Brief 31A: once the ending has closed, the run is no longer on its way home.
	if (Scene == EndingScene())
	{
		if (URunSubsystem* Run = GetGameInstance() ? GetGameInstance()->GetSubsystem<URunSubsystem>() : nullptr)
		{
			Run->SetReturningHome(false, TEXT("the ending closed"));
		}
	}
	OnSceneScreenChanged.Broadcast(Scene, false);
}

bool URunSceneSubsystem::IsSceneScreenOpen() const
{
	for (const TPair<TWeakObjectPtr<UStdScreenWidget>, FName>& Pair : OpenScreens)
	{
		const UStdScreenWidget* Screen = Pair.Key.Get();
		if (Screen && Screen->IsInViewport())
		{
			return true;
		}
	}
	return false;
}

TArray<FRunSceneLine> URunSceneSubsystem::BuildEndingText(FName Ending) const
{
	TArray<FRunSceneLine> Lines;
	const FString Text = UTheLastShiftSettings::Get()->GetEndingText(Ending).ToString();
	if (!Text.IsEmpty())
	{
		// The engineer's reply: in full at any battery, never degraded.
		FRunSceneLine& Line = Lines.AddDefaulted_GetRef();
		Line.RowName = Ending;
		Line.Voice = ESceneVoice::Engineer;
		Line.Text = Text;
	}
	return Lines;
}

void URunSceneSubsystem::SetEndingPending(bool bPending)
{
	if (bEndingPending != bPending)
	{
		UE_LOG(LogScenes, Log, TEXT("Ending %s."), bPending ? TEXT("pending: the main menu opens it on arrival") : TEXT("no longer pending"));
	}
	bEndingPending = bPending;
	if (!bPending)
	{
		ChosenEnding = NAME_None;
	}
}

bool URunSceneSubsystem::ConsumePendingEnding()
{
	const bool bWas = bEndingPending;
	bEndingPending = false;
	return bWas;
}

void URunSceneSubsystem::NotifyLineStarted(FName Scene, int32 Index, const FRunSceneLine& Line, UStdTextSceneWidget* Screen)
{
	LineScreen = Screen;
	UE_LOG(LogScenes, Log, TEXT("Scene %s: line %d (%s, %s, %s%s) started: \"%s\""), *Scene.ToString(), Index + 1, *Line.RowName.ToString(), LexToString(Line.Voice),
		LexToString(Line.Level), Line.Cue.IsNone() ? TEXT(", no cue") : *FString::Printf(TEXT(", cue %s"), *Line.Cue.ToString()), *Line.Text);
	OnSceneLineStarted.Broadcast(Scene, Index, Line.Voice, Line.Cue);
}

void URunSceneSubsystem::NotifyWhiteShown(FName Scene, UStdTextSceneWidget* Screen)
{
	UE_LOG(LogScenes, Log, TEXT("Scene %s: the paradise's white shows before its first line."), *Scene.ToString());
	OnSceneWhiteShown.Broadcast(Scene, Screen);
}

void URunSceneSubsystem::NotifySceneFinished(FName Scene, UStdTextSceneWidget* Screen, bool bSkipped)
{
	OnSceneFinished.Broadcast(Scene, Screen, bSkipped);
}
