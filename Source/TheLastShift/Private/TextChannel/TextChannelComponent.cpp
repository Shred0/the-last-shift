// SPDX-License-Identifier: MIT

#include "TextChannel/TextChannelComponent.h"

#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "Run/TheLastShiftSettings.h"
#include "TextChannel/TextMarks.h"
#include "TextChannel/TwinWriting.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextChannelComponent)

DEFINE_LOG_CATEGORY(LogTextChannel);

namespace TextChannelImpl
{
	/** A hitch (a map load, a breakpoint) never skips a whole message. */
	constexpr float MaxStep = 0.25f;

	static uint32 Key(ETextTrigger Trigger, int32 Act)
	{
		return (static_cast<uint32>(Trigger) << 16) | static_cast<uint32>(Act & 0xFFFF);
	}

	/**
	 * A composed message without its marks, and its marked words in the characters of that text: a mark is not text, so it
	 * is never typed, never counted in a length or a time, and never shown. A malformed mark is dropped with a warning.
	 */
	static FString Unmark(const FString& Text, TArray<FTextMarkSpan>& OutMarks, const UObject* Owner, FName RowName)
	{
		FString Plain;
		if (!UTextMarksLibrary::Parse(Text, Plain, OutMarks))
		{
			UE_LOG(LogTextChannel, Warning, TEXT("%s: '%s' holds a malformed mark (%s); its words are shown plain."), *GetNameSafe(Owner), *RowName.ToString(),
				*UTextMarksLibrary::Validate(Text));
		}
		return Plain;
	}

	static FString DescribeMarks(const FString& Plain, const TArray<FTextMarkSpan>& Marks)
	{
		return FString::JoinBy(Marks, TEXT(", "), [&Plain](const FTextMarkSpan& Mark)
		{
			return FString::Printf(TEXT("\"%s\" in %s"), *Plain.Mid(Mark.Start, Mark.Length), *Mark.Entry.ToString());
		});
	}
}

UTextChannelComponent::UTextChannelComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// Keeps the real-time clock current while the menu pauses the world (the owner suspends the channel meanwhile).
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

void UTextChannelComponent::BeginPlay()
{
	Super::BeginPlay();
	LastRealTime = -1.0;
}

void UTextChannelComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetRealTimeSeconds();
	const float Step = LastRealTime >= 0.0 ? static_cast<float>(Now - LastRealTime) : 0.f;
	LastRealTime = Now;
	UpdateFrameBlink(Now);
	AdvanceSeconds(FMath::Clamp(Step, 0.f, TextChannelImpl::MaxStep));
}

bool UTextChannelComponent::BlinkFrame()
{
	const UWorld* World = GetWorld();
	if (bFrameBlinking || !World)
	{
		return false;
	}
	bFrameBlinking = true;
	bFrameBright = true;
	FrameBlinkStartReal = World->GetRealTimeSeconds();
	UE_LOG(LogTextChannel, Log, TEXT("%s: the frame blinks (%.2f s, %.1f a second)."), *GetName(), UTheLastShiftSettings::Get()->GetExitHoldBlinkSeconds(),
		UTheLastShiftSettings::Get()->GetExitHoldBlinksPerSecond());
	OnFrameBlink.Broadcast(true, true);
	return true;
}

double UTextChannelComponent::GetFrameBlinkSeconds() const
{
	const UWorld* World = GetWorld();
	return bFrameBlinking && World ? World->GetRealTimeSeconds() - FrameBlinkStartReal : -1.0;
}

void UTextChannelComponent::UpdateFrameBlink(double NowReal)
{
	if (!bFrameBlinking)
	{
		return;
	}
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	const double Elapsed = NowReal - FrameBlinkStartReal;
	if (Elapsed >= Settings->GetExitHoldBlinkSeconds())
	{
		bFrameBlinking = false;
		bFrameBright = false;
		UE_LOG(LogTextChannel, Log, TEXT("%s: the frame's blink ended."), *GetName());
		OnFrameBlink.Broadcast(false, false);
		return;
	}
	// Each blink: its bright half first, then the frame's own colour.
	const double BlinkPhase = FMath::Frac(Elapsed * Settings->GetExitHoldBlinksPerSecond());
	const bool bBright = BlinkPhase < 0.5;
	if (bBright != bFrameBright)
	{
		bFrameBright = bBright;
		OnFrameBlink.Broadcast(true, bBright);
	}
}

void UTextChannelComponent::SetMessageTable(UDataTable* InTable)
{
	if (InTable && (!InTable->GetRowStruct() || !InTable->GetRowStruct()->IsChildOf(FAIMessageRow::StaticStruct())))
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: table %s does not hold FAIMessageRow rows; ignored."), *GetNameSafe(GetOwner()), *GetNameSafe(InTable));
		InTable = nullptr;
	}
	MessageTable = InTable;
	NextIndex.Reset();
}

void UTextChannelComponent::SetTwinTable(UDataTable* InTable)
{
	if (InTable && (!InTable->GetRowStruct() || !InTable->GetRowStruct()->IsChildOf(FTwinAIRow::StaticStruct())))
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: table %s does not hold FTwinAIRow rows; ignored."), *GetNameSafe(GetOwner()), *GetNameSafe(InTable));
		InTable = nullptr;
	}
	TwinTable = InTable;
}

void UTextChannelComponent::SetEngineerTable(UDataTable* InTable)
{
	if (InTable && (!InTable->GetRowStruct() || !InTable->GetRowStruct()->IsChildOf(FEngineerLineRow::StaticStruct())))
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: table %s does not hold FEngineerLineRow rows; ignored."), *GetNameSafe(GetOwner()), *GetNameSafe(InTable));
		InTable = nullptr;
	}
	EngineerTable = InTable;
}

TArray<FName> UTextChannelComponent::FindEngineerLines(const UDataTable* Table, FName Before)
{
	TArray<TPair<int32, FName>> Found;
	if (Table && !Before.IsNone() && Table->GetRowStruct() && Table->GetRowStruct()->IsChildOf(FEngineerLineRow::StaticStruct()))
	{
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FEngineerLineRow* Row = reinterpret_cast<const FEngineerLineRow*>(Pair.Value);
			if (Row && Row->Before == Before)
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

bool UTextChannelComponent::IsQueued(FName RowName) const
{
	return Queue.ContainsByPredicate([RowName](const FQueued& Item) { return Item.RowName == RowName; });
}

int32 UTextChannelComponent::PushEngineerLinesBefore(FName Before, const FTextChannelContext& Context)
{
	if (Before.IsNone() || EngineerSaidBefore.Contains(Before))
	{
		return 0;
	}
	// Once in the map, whether the row has lines or not: a row that repeats (a return, a spending comment) repeats alone.
	EngineerSaidBefore.Add(Before);
	int32 Queued = 0;
	for (const FName& LineName : FindEngineerLines(EngineerTable, Before))
	{
		const FEngineerLineRow* Line = EngineerTable->FindRow<FEngineerLineRow>(LineName, TEXT("TextChannel"), false);
		if (!Line)
		{
			continue;
		}
		FQueued Item;
		Item.RowName = LineName;
		Item.RawText = Line->Text.ToString();
		Item.bRaw = true;
		Item.Voice = ETextVoice::Engineer;
		Item.Context = Context;
		Queued += Enqueue(MoveTemp(Item), *FString::Printf(TEXT("engineer line '%s'"), *LineName.ToString())) ? 1 : 0;
	}
	if (Queued > 0)
	{
		UE_LOG(LogTextChannel, Log, TEXT("%s: %d engineer line(s) queued before '%s'."), *GetNameSafe(GetOwner()), Queued, *Before.ToString());
	}
	return Queued;
}

int32 UTextChannelComponent::GetTranslatedCells() const
{
	const int32 Shown = GetShownCells();
	if (!bHasCurrent || Current.Voice != ETextVoice::Twin)
	{
		return Shown;
	}
	int32 TwinShown = 0;
	int32 Translated = 0;
	TwinWriting::GetTwinCounts(Typewriter.GetText().Len(), TwinElapsed * Typewriter.GetCharsPerSecond(), TwinLag, TwinShown, Translated);
	return FMath::Min(Translated, Shown);
}

// --- Levels and text ---

ETextDegradation UTextChannelComponent::GetLevelForBattery(double Fraction) const
{
	return UTheLastShiftSettings::Get()->GetTextLevel(Fraction);
}

float UTextChannelComponent::GetCharsPerSecond(double Fraction) const
{
	return UTheLastShiftSettings::Get()->GetTextCharsPerSecond(Fraction);
}

float UTextChannelComponent::GetHoldSecondsFor(int32 CharCount) const
{
	return FMath::Clamp(HoldSeconds, 0.f, 30.f) + FMath::Max(CharCount, 0) * FMath::Clamp(HoldSecondsPerChar, 0.f, 1.f);
}

FString UTextChannelComponent::ComposeMessage(const FAIMessageRow& Row, ETextDegradation Level, const FTextChannelContext& Context)
{
	if (Level == ETextDegradation::Silent)
	{
		return FString();
	}
	const FText* Variant = nullptr;
	switch (Level)
	{
	case ETextDegradation::NoArticles: Variant = &Row.TextNoArticles; break;
	case ETextDegradation::Abbreviated: Variant = &Row.TextAbbreviated; break;
	case ETextDegradation::Scattered: Variant = &Row.TextScattered; break;
	default: break;
	}
	const FString Base = Variant && !Variant->IsEmpty() ? Variant->ToString() : UTextDegradationLibrary::Degrade(Row.Text.ToString(), Level);
	return UTextTokensLibrary::ReplaceTokens(Base, Context, Level);
}

TArray<FName> UTextChannelComponent::FindRows(const UDataTable* Table, ETextTrigger Trigger, int32 Act)
{
	TArray<TPair<int32, FName>> Found;
	if (Table && Table->GetRowStruct() && Table->GetRowStruct()->IsChildOf(FAIMessageRow::StaticStruct()))
	{
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FAIMessageRow* Row = reinterpret_cast<const FAIMessageRow*>(Pair.Value);
			if (Row && Row->Trigger == Trigger && Row->Act == Act)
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

ETextVoice UTextChannelComponent::GetVoiceForTrigger(ETextTrigger Trigger)
{
	return Trigger == ETextTrigger::EntitySeen ? ETextVoice::Engineer : ETextVoice::Home;
}

// --- Pushes ---

bool UTextChannelComponent::Enqueue(FQueued&& Item, const TCHAR* What)
{
	const int32 Max = FMath::Clamp(MaxQueued, 1, 64);
	if (Queue.Num() >= Max)
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: %s refused, the queue is full (%d waiting)."), *GetNameSafe(GetOwner()), What, Queue.Num());
		return false;
	}
	Queue.Add(MoveTemp(Item));
	if (Phase == EPhase::Idle && !bSuspended)
	{
		StartNext();
	}
	return true;
}

bool UTextChannelComponent::PushRow(FName RowName, const FTextChannelContext& Context)
{
	if (!MessageTable || !MessageTable->GetRowMap().Contains(RowName))
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: no row '%s' in %s."), *GetNameSafe(GetOwner()), *RowName.ToString(), *GetNameSafe(MessageTable));
		return false;
	}
	// The engineer answers first, the first time this row is said in the map.
	PushEngineerLinesBefore(RowName, Context);
	FQueued Item;
	Item.RowName = RowName;
	Item.Context = Context;
	// The row's trigger decides who speaks it.
	if (const FAIMessageRow* Row = MessageTable->FindRow<FAIMessageRow>(RowName, TEXT("TextChannel"), false))
	{
		Item.Voice = GetVoiceForTrigger(Row->Trigger);
	}
	return Enqueue(MoveTemp(Item), *FString::Printf(TEXT("row '%s'"), *RowName.ToString()));
}

bool UTextChannelComponent::PushTrigger(ETextTrigger Trigger, int32 Act, const FTextChannelContext& Context)
{
	const TArray<FName> Rows = FindRows(MessageTable, Trigger, Act);
	if (Rows.IsEmpty())
	{
		// Most acts have no AreaStart, FirstEnergy or AreaEntry row: silence is normal there.
		if (Trigger == ETextTrigger::JumpReturn || Trigger == ETextTrigger::Spend)
		{
			UE_LOG(LogTextChannel, Warning, TEXT("%s: no %s row for act %d in %s."), *GetNameSafe(GetOwner()), LexToString(Trigger), Act, *GetNameSafe(MessageTable));
		}
		return false;
	}
	const uint32 Key = TextChannelImpl::Key(Trigger, Act);
	const int32 Index = FMath::Clamp(NextIndex.FindRef(Key), 0, Rows.Num() - 1);
	if (!PushRow(Rows[Index], Context))
	{
		return false;
	}
	NextIndex.Add(Key, FMath::Min(Index + 1, Rows.Num() - 1));
	return true;
}

int32 UTextChannelComponent::PushSequence(ETextTrigger Trigger, int32 Act, const FTextChannelContext& Context)
{
	int32 Queued = 0;
	for (const FName& RowName : FindRows(MessageTable, Trigger, Act))
	{
		Queued += PushRow(RowName, Context) ? 1 : 0;
	}
	return Queued;
}

int32 UTextChannelComponent::PushTwinPart(int32 Part)
{
	const TArray<FName> Rows = TwinWriting::GetTwinPartRows(TwinTable, Part);
	if (Rows.IsEmpty())
	{
		UE_LOG(LogTextChannel, Warning, TEXT("%s: no twin part %d in %s."), *GetNameSafe(GetOwner()), Part, *GetNameSafe(TwinTable));
		return 0;
	}
	int32 Queued = 0;
	for (const FName& RowName : Rows)
	{
		FQueued Item;
		Item.RowName = RowName;
		Item.Voice = ETextVoice::Twin;
		Queued += Enqueue(MoveTemp(Item), *FString::Printf(TEXT("twin row '%s'"), *RowName.ToString())) ? 1 : 0;
	}
	return Queued;
}

bool UTextChannelComponent::PushText(const FString& Text, const FTextChannelContext& Context, FName Name)
{
	// A prologue line passes its row name: the engineer's lines before it come first.
	PushEngineerLinesBefore(Name, Context);
	FQueued Item;
	Item.RowName = Name;
	Item.RawText = Text;
	Item.bRaw = true;
	Item.Context = Context;
	return Enqueue(MoveTemp(Item), Name.IsNone() ? TEXT("a text") : *FString::Printf(TEXT("text '%s'"), *Name.ToString()));
}

// --- Running ---

void UTextChannelComponent::StartNext()
{
	while (Queue.Num() > 0)
	{
		FQueued Item = Queue[0];
		Queue.RemoveAt(0);

		if (Item.Voice == ETextVoice::Twin)
		{
			// The twin AI: never degraded, never discarded at Silent, typed at its own fixed speed.
			const FTwinAIRow* TwinRow = TwinTable ? TwinTable->FindRow<FTwinAIRow>(Item.RowName, TEXT("TextChannel"), false) : nullptr;
			// The twin AI's text is drawn as barcodes: a mark in it is only stripped.
			const FString TwinText = TwinRow ? UTextMarksLibrary::Strip(TwinRow->Text.ToString()) : FString();
			if (TwinText.IsEmpty())
			{
				UE_LOG(LogTextChannel, Log, TEXT("%s: twin '%s' discarded: no text."), *GetNameSafe(GetOwner()), *Item.RowName.ToString());
				continue;
			}
			const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
			Current = MoveTemp(Item);
			bHasCurrent = true;
			CurrentLevel = ETextDegradation::Full;
			CurrentMarks.Reset();
			Typewriter.Start(TwinText, Settings->GetTwinCharsPerSecond());
			TwinElapsed = 0.0;
			TwinLag = Settings->GetTranslationLagChars();
			Phase = EPhase::Typing;
			PhaseLeft = 0.f;
			UE_LOG(LogTextChannel, Log, TEXT("%s: twin message '%s' started (%.1f chars/s, translation %d behind): \"%s\""), *GetNameSafe(GetOwner()),
				*Current.RowName.ToString(), Typewriter.GetCharsPerSecond(), TwinLag, *TwinText);
			OnMessageStarted.Broadcast(Current.RowName, CurrentLevel);
			OnTypingStarted.Broadcast(Current.RowName, Current.Voice, false);
			SetVisible(true);
			BroadcastText();
			return;
		}

		if (Item.Voice == ETextVoice::Engineer)
		{
			// The engineer: the full text at every battery level, typed at the full battery's speed. A row of the message
			// table (EntitySeen) or a line before a row (its text taken when it was queued).
			FString EngineerText;
			if (Item.bRaw)
			{
				FAIMessageRow Line;
				Line.Text = FText::FromString(Item.RawText);
				EngineerText = ComposeMessage(Line, ETextDegradation::Full, Item.Context);
			}
			else if (const FAIMessageRow* Row = MessageTable ? MessageTable->FindRow<FAIMessageRow>(Item.RowName, TEXT("TextChannel"), false) : nullptr)
			{
				EngineerText = ComposeMessage(*Row, ETextDegradation::Full, Item.Context);
			}
			if (EngineerText.IsEmpty())
			{
				UE_LOG(LogTextChannel, Log, TEXT("%s: engineer '%s' discarded: no text."), *GetNameSafe(GetOwner()), *Item.RowName.ToString());
				continue;
			}
			Current = MoveTemp(Item);
			bHasCurrent = true;
			CurrentLevel = ETextDegradation::Full;
			const FString EngineerPlain = TextChannelImpl::Unmark(EngineerText, CurrentMarks, GetOwner(), Current.RowName);
			Typewriter.Start(EngineerPlain, GetCharsPerSecond(1.0));
			Phase = EPhase::Typing;
			PhaseLeft = 0.f;
			UE_LOG(LogTextChannel, Log, TEXT("%s: engineer message '%s' started in full (battery %.3f, %.1f chars/s): \"%s\"%s"), *GetNameSafe(GetOwner()),
				*Current.RowName.ToString(), Current.Context.BatteryFraction, Typewriter.GetCharsPerSecond(), *EngineerPlain,
				CurrentMarks.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", marked: %s"), *TextChannelImpl::DescribeMarks(EngineerPlain, CurrentMarks)));
			OnMessageStarted.Broadcast(Current.RowName, CurrentLevel);
			OnTypingStarted.Broadcast(Current.RowName, Current.Voice, false);
			SetVisible(true);
			BroadcastText();
			return;
		}

		const ETextDegradation Level = GetLevelForBattery(Item.Context.BatteryFraction);
		const FString What = Item.bRaw && Item.RowName.IsNone() ? FString(TEXT("text")) : FString::Printf(TEXT("'%s'"), *Item.RowName.ToString());
		if (Level == ETextDegradation::Silent)
		{
			UE_LOG(LogTextChannel, Log, TEXT("%s: %s discarded: battery %.3f is Silent."), *GetNameSafe(GetOwner()), *What, Item.Context.BatteryFraction);
			continue;
		}
		FString Text;
		if (Item.bRaw)
		{
			FAIMessageRow Row;
			Row.Text = FText::FromString(Item.RawText);
			Text = ComposeMessage(Row, Level, Item.Context);
		}
		else if (const FAIMessageRow* Row = MessageTable ? MessageTable->FindRow<FAIMessageRow>(Item.RowName, TEXT("TextChannel"), false) : nullptr)
		{
			Text = ComposeMessage(*Row, Level, Item.Context);
		}
		if (Text.IsEmpty())
		{
			UE_LOG(LogTextChannel, Log, TEXT("%s: %s discarded: nothing left at %s."), *GetNameSafe(GetOwner()), *What, LexToString(Level));
			continue;
		}

		Current = MoveTemp(Item);
		bHasCurrent = true;
		CurrentLevel = Level;
		const FString Plain = TextChannelImpl::Unmark(Text, CurrentMarks, GetOwner(), Current.RowName);
		Typewriter.Start(Plain, GetCharsPerSecond(Current.Context.BatteryFraction));
		Phase = EPhase::Typing;
		PhaseLeft = 0.f;
		UE_LOG(LogTextChannel, Log, TEXT("%s: message %s started at %s (battery %.3f, %.1f chars/s): \"%s\"%s"), *GetNameSafe(GetOwner()), *What,
			LexToString(Level), Current.Context.BatteryFraction, Typewriter.GetCharsPerSecond(), *Plain,
			CurrentMarks.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", marked: %s"), *TextChannelImpl::DescribeMarks(Plain, CurrentMarks)));
		OnMessageStarted.Broadcast(Current.RowName, Level);
		OnTypingStarted.Broadcast(Current.RowName, Current.Voice, false);
		SetVisible(true);
		BroadcastText();
		return;
	}
	Phase = EPhase::Idle;
}

void UTextChannelComponent::FinishCurrent()
{
	const FName RowName = Current.RowName;
	bHasCurrent = false;
	Current = FQueued();
	CurrentMarks.Reset();
	Typewriter.Reset();
	Phase = EPhase::Gap;
	PhaseLeft = FMath::Clamp(GapSeconds, 0.f, 10.f);
	SetVisible(false);
	BroadcastText();
	UE_LOG(LogTextChannel, Log, TEXT("%s: message '%s' finished (%d queued)."), *GetNameSafe(GetOwner()), *RowName.ToString(), Queue.Num());
	OnMessageFinished.Broadcast(RowName);
}

void UTextChannelComponent::AdvanceSeconds(float DeltaSeconds)
{
	if (bSuspended)
	{
		return;
	}
	const float Delta = FMath::Max(DeltaSeconds, 0.f);
	switch (Phase)
	{
	case EPhase::Idle:
		StartNext();
		break;
	case EPhase::Gap:
		PhaseLeft -= Delta;
		if (PhaseLeft <= 0.f)
		{
			Phase = EPhase::Idle;
			StartNext();
		}
		break;
	case EPhase::Typing:
		Typewriter.Advance(Delta);
		TwinElapsed += Delta;
		BroadcastText();
		if (Typewriter.IsComplete() && GetTranslatedCells() >= Typewriter.GetText().Len())
		{
			Phase = EPhase::Holding;
			PhaseLeft = GetHoldSecondsFor(Typewriter.GetText().Len());
		}
		break;
	case EPhase::Holding:
		PhaseLeft -= Delta;
		if (PhaseLeft <= 0.f)
		{
			FinishCurrent();
		}
		break;
	}
}

ETextSkipStep UTextChannelComponent::SkipStep()
{
	// Nothing while suspended (Stopped, the pause menu, a travel screen, a lost run), between two messages or with none.
	if (bSuspended || !bHasCurrent)
	{
		return ETextSkipStep::None;
	}
	if (Phase == EPhase::Typing)
	{
		// The whole text at once, as it stands at the end of its typing (the twin AI's translation whole too), then held for
		// its own time from now, as a message typed out is.
		const int32 Length = Typewriter.GetText().Len();
		Typewriter.Advance(static_cast<float>(Typewriter.GetTypingSeconds()) + 1.f);
		if (Current.Voice == ETextVoice::Twin)
		{
			const double Speed = FMath::Max(static_cast<double>(Typewriter.GetCharsPerSecond()), 1.0);
			TwinElapsed = FMath::Max(TwinElapsed, (Length + FMath::Max(TwinLag, 0) + 1) / Speed);
		}
		BroadcastText();
		Phase = EPhase::Holding;
		PhaseLeft = GetHoldSecondsFor(Length);
		UE_LOG(LogTextChannel, Log, TEXT("%s: message '%s' completed by the Skip line key (%d characters), held %.2f s."), *GetNameSafe(GetOwner()), *Current.RowName.ToString(),
			Length, PhaseLeft);
		return ETextSkipStep::Completed;
	}
	if (Phase == EPhase::Holding)
	{
		// Ended at once, as at the end of its hold, and the next one starts now from its first character (no gap).
		UE_LOG(LogTextChannel, Log, TEXT("%s: message '%s' skipped by the Skip line key."), *GetNameSafe(GetOwner()), *Current.RowName.ToString());
		FinishCurrent();
		Phase = EPhase::Idle;
		PhaseLeft = 0.f;
		StartNext();
		// No rest after a skip by the key: the gap is not waited, and the next message shows its first character at once (the
		// rest typed at its own speed). The gap after a message that ends by itself is unchanged; with nothing queued the
		// channel is idle, so a message pushed later starts as on an empty channel.
		if (bHasCurrent && Phase == EPhase::Typing)
		{
			const float OneChar = 1.f / FMath::Max(Typewriter.GetCharsPerSecond(), 1.f);
			Typewriter.Advance(OneChar);
			TwinElapsed += OneChar;
			BroadcastText();
		}
		return ETextSkipStep::Skipped;
	}
	return ETextSkipStep::None;
}

void UTextChannelComponent::SetSuspended(bool bInSuspended)
{
	if (bSuspended == bInSuspended)
	{
		return;
	}
	bSuspended = bInSuspended;
	if (bSuspended)
	{
		SetVisible(false);
		BroadcastText();
		UE_LOG(LogTextChannel, Log, TEXT("%s: suspended%s."), *GetNameSafe(GetOwner()), bHasCurrent ? TEXT(" during a message") : TEXT(""));
		return;
	}
	UE_LOG(LogTextChannel, Log, TEXT("%s: resumed%s."), *GetNameSafe(GetOwner()), bHasCurrent ? TEXT(": the message restarts") : TEXT(""));
	if (bHasCurrent)
	{
		// The message starts over from its first character, at the level and speed it started with.
		Typewriter.Restart();
		TwinElapsed = 0.0;
		Phase = EPhase::Typing;
		PhaseLeft = 0.f;
		SetVisible(true);
		BroadcastText();
		OnTypingStarted.Broadcast(Current.RowName, Current.Voice, true);
	}
	else if (Phase == EPhase::Idle)
	{
		StartNext();
	}
}

void UTextChannelComponent::ClearAll()
{
	const int32 Dropped = Queue.Num() + (bHasCurrent ? 1 : 0);
	Queue.Reset();
	bHasCurrent = false;
	Current = FQueued();
	CurrentMarks.Reset();
	Typewriter.Reset();
	Phase = EPhase::Idle;
	PhaseLeft = 0.f;
	SetVisible(false);
	BroadcastText();
	UE_LOG(LogTextChannel, Log, TEXT("%s: cleared (%d messages dropped)."), *GetNameSafe(GetOwner()), Dropped);
}

void UTextChannelComponent::SetVisible(bool bInVisible)
{
	if (bVisible == bInVisible)
	{
		return;
	}
	bVisible = bInVisible;
	OnVisibilityChanged.Broadcast(bVisible);
}

void UTextChannelComponent::BroadcastText()
{
	const FString Now = GetVisibleText();
	if (Now != LastBroadcastText)
	{
		LastBroadcastText = Now;
		OnTextUpdated.Broadcast(Now);
	}
	const bool bTwin = bHasCurrent && Current.Voice == ETextVoice::Twin;
	const int32 Shown = bTwin ? GetShownCells() : 0;
	const int32 Translated = bTwin ? GetTranslatedCells() : 0;
	if (Shown != LastShownCells || Translated != LastTranslatedCells)
	{
		LastShownCells = Shown;
		LastTranslatedCells = Translated;
		OnCellsUpdated.Broadcast(Shown, Translated);
	}
}
