// SPDX-License-Identifier: MIT

// Automation tests of the text channel that need no world (Brief 6, criteria 2 to 7; Brief 7: the structure of the
// narrative CSV files, never their wording, number or length; Brief 8: DT_Logs and DT_TwinAI too, the deal of the logs
// to the terminals and the twin voice's counts): TheLastShift.TextChannel.*, TheLastShift.TwinWriting.*.
// Run with: Automation RunTests TheLastShift.TextChannel. Development editor builds only.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Debug/TextTestListener.h"
#include "Engine/DataTable.h"
#include "Misc/FileHelper.h"
#include "Internationalization/Regex.h"
#include "Misc/Paths.h"
#include "Narrative/NarrativeRows.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanColorChoice.h"
#include "TextChannel/TextChannelComponent.h"
#include "TextChannel/TextDegradation.h"
#include "TextChannel/TextMarks.h"
#include "TextChannel/TextTokens.h"
#include "TextChannel/TwinWriting.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace TextChannelTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr float Tick = 1.f / 60.f;
	constexpr double SecondsPerYear = 365.25 * 86400.0;

	/** Five neutral sentences with articles, digits and a token. */
	static const TCHAR* Sentences[] = {
		TEXT("The cat sat on the mat for 12 minutes and then the dog came in at {still}."),
		TEXT("A train left the station at 7 and an hour later the rain started over the hills {jump}."),
		TEXT("The quick brown fox jumps over a lazy dog 3 times before {battery} of the day is gone."),
		TEXT("An apple, a pear and the last orange cost 250 coins at the market on a Tuesday {home}."),
		TEXT("The report lists 40 rooms, an elevator and a long corridor; the count is {still}."),
	};

	/** Whole words of S, lowercase. */
	static TArray<FString> Words(const FString& S)
	{
		TArray<FString> Out;
		FString Word;
		for (const TCHAR C : S)
		{
			if (FChar::IsAlpha(C))
			{
				Word.AppendChar(FChar::ToLower(C));
			}
			else if (!Word.IsEmpty())
			{
				Out.Add(Word);
				Word.Reset();
			}
		}
		if (!Word.IsEmpty())
		{
			Out.Add(Word);
		}
		return Out;
	}

	/** Runs of digits and {tokens} of S, in order. */
	static TArray<FString> Protected(const FString& S)
	{
		TArray<FString> Out;
		for (int32 I = 0; I < S.Len(); )
		{
			if (FChar::IsDigit(S[I]))
			{
				int32 J = I;
				while (J < S.Len() && FChar::IsDigit(S[J])) { ++J; }
				Out.Add(S.Mid(I, J - I));
				I = J;
			}
			else if (S[I] == TEXT('{'))
			{
				const int32 J = S.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, I);
				if (J == INDEX_NONE) { break; }
				Out.Add(S.Mid(I, J - I + 1));
				I = J + 1;
			}
			else
			{
				++I;
			}
		}
		return Out;
	}

	static UTextChannelComponent* NewChannel()
	{
		return NewObject<UTextChannelComponent>(GetTransientPackage());
	}

	/** Advances the channel by one tick at a time until Done or MaxSeconds of simulated time; returns the time spent. */
	static double RunUntil(UTextChannelComponent* Channel, UTlsTextTestListener* Listener, TFunctionRef<bool()> Done, double MaxSeconds)
	{
		double Spent = 0.0;
		while (!Done() && Spent < MaxSeconds)
		{
			Channel->AdvanceSeconds(Tick);
			Spent += Tick;
			Listener->Clock += Tick;
		}
		return Spent;
	}

	static FAIMessageRow MakeRow(ETextTrigger Trigger, int32 Act, int32 Order, const TCHAR* Text)
	{
		FAIMessageRow Row;
		Row.Trigger = Trigger;
		Row.Act = Act;
		Row.Order = Order;
		Row.Text = FText::FromString(Text);
		return Row;
	}

	static FTextChannelContext Context(double Battery)
	{
		FTextChannelContext C;
		C.BatteryFraction = Battery;
		C.StoppedSeconds = 131.0;
		C.JumpSeconds = 600.0;
		C.HomeSecondsElapsed = 212.0 * SecondsPerYear;
		return C;
	}
}

// --- Criterion 2 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelLevelTest, "TheLastShift.TextChannel.Level", TextChannelTests::Flags)

bool FTextChannelLevelTest::RunTest(const FString& Parameters)
{
	UTextChannelComponent* Channel = TextChannelTests::NewChannel();
	struct FCase { double Battery; ETextDegradation Expected; };
	const FCase Cases[] = {
		{ 1.00, ETextDegradation::Full }, { 0.70, ETextDegradation::Full },
		{ 0.69, ETextDegradation::NoArticles }, { 0.40, ETextDegradation::NoArticles },
		{ 0.39, ETextDegradation::Abbreviated }, { 0.10, ETextDegradation::Abbreviated },
		{ 0.09, ETextDegradation::Scattered }, { 0.03, ETextDegradation::Scattered },
		{ 0.02, ETextDegradation::Silent },
	};
	for (const FCase& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("Battery %.2f is %s"), Case.Battery, LexToString(Case.Expected)),
			Channel->GetLevelForBattery(Case.Battery), Case.Expected);
	}
	// The thresholds are the project settings' (one owner): a change there moves the channel's level, and is put back.
	FTextDegradationTuning& Tuning = GetMutableDefault<UTheLastShiftSettings>()->TextDegradation;
	const FTextDegradationTuning Saved = Tuning;
	Tuning.NoArticlesBelow = 0.80f;
	TestEqual(TEXT("NoArticlesBelow 0.80 in the settings: battery 0.75 is NoArticles"), Channel->GetLevelForBattery(0.75), ETextDegradation::NoArticles);
	Tuning.SilentBelow = 0.05f;
	TestEqual(TEXT("SilentBelow 0.05 in the settings: battery 0.03 is Silent"), Channel->GetLevelForBattery(0.03), ETextDegradation::Silent);
	Tuning.CharsPerSecondFull = 60.f;
	TestEqual(TEXT("CharsPerSecondFull 60 in the settings: the channel types at 60 at battery 1"), Channel->GetCharsPerSecond(1.0), 60.f);
	Tuning = Saved;
	TestEqual(TEXT("Settings put back: battery 0.75 is Full again"), Channel->GetLevelForBattery(0.75), ETextDegradation::Full);
	return true;
}

// --- Criterion 3 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelDegradationTest, "TheLastShift.TextChannel.Degradation", TextChannelTests::Flags)

bool FTextChannelDegradationTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	const ETextDegradation Levels[] = { ETextDegradation::Full, ETextDegradation::NoArticles, ETextDegradation::Abbreviated, ETextDegradation::Scattered };
	for (const TCHAR* Sentence : Sentences)
	{
		const FString Full = Sentence;
		const FString NoArticles = UTextDegradationLibrary::Degrade(Full, ETextDegradation::NoArticles);
		const FString Abbreviated = UTextDegradationLibrary::Degrade(Full, ETextDegradation::Abbreviated);
		const FString Scattered = UTextDegradationLibrary::Degrade(Full, ETextDegradation::Scattered);
		AddInfo(FString::Printf(TEXT("Full: %s | NoArticles: %s | Abbreviated: %s | Scattered: %s"), *Full, *NoArticles, *Abbreviated, *Scattered));

		TestEqual(TEXT("Full is unchanged"), UTextDegradationLibrary::Degrade(Full, ETextDegradation::Full), Full);
		const TArray<FString> Remaining = Words(NoArticles);
		TestFalse(FString::Printf(TEXT("NoArticles has no whole-word a, an, the: %s"), *NoArticles),
			Remaining.Contains(TEXT("a")) || Remaining.Contains(TEXT("an")) || Remaining.Contains(TEXT("the")));
		TestEqual(TEXT("Abbreviated is lowercase"), Abbreviated, Abbreviated.ToLower());
		TestTrue(FString::Printf(TEXT("Abbreviated (%d) is not longer than NoArticles (%d)"), Abbreviated.Len(), NoArticles.Len()), Abbreviated.Len() <= NoArticles.Len());
		TestTrue(FString::Printf(TEXT("Scattered (%d) is at most half of Full (%d)"), Scattered.Len(), Full.Len()), Scattered.Len() * 2 <= Full.Len());
		TestTrue(TEXT("Silent is empty"), UTextDegradationLibrary::Degrade(Full, ETextDegradation::Silent).IsEmpty());

		const TArray<FString> Kept = Protected(Full);
		for (const ETextDegradation Level : Levels)
		{
			const FString Out = UTextDegradationLibrary::Degrade(Full, Level);
			TestEqual(FString::Printf(TEXT("Digits and tokens intact at %s"), LexToString(Level)), Protected(Out), Kept);
			bool bSame = true;
			for (int32 I = 0; I < 100; ++I)
			{
				bSame &= UTextDegradationLibrary::Degrade(Full, Level) == Out;
			}
			TestTrue(FString::Printf(TEXT("100 calls give the same output at %s"), LexToString(Level)), bSame);
		}
	}
	return true;
}

// --- Criterion 4 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelVariantsTest, "TheLastShift.TextChannel.Variants", TextChannelTests::Flags)

bool FTextChannelVariantsTest::RunTest(const FString& Parameters)
{
	FAIMessageRow Row = TextChannelTests::MakeRow(ETextTrigger::JumpReturn, 1, 1, TEXT("The level of the cell is {battery} after a wait of {still}."));
	Row.TextAbbreviated = FText::FromString(TEXT("explicit variant {battery} {still}"));
	FTextChannelContext Context = TextChannelTests::Context(0.31);
	const FString Abbreviated = UTextChannelComponent::ComposeMessage(Row, ETextDegradation::Abbreviated, Context);
	TestEqual(TEXT("Abbreviated uses the variant, tokens replaced"), Abbreviated, FString(TEXT("explicit variant 31% 2 min")));
	for (const ETextDegradation Level : { ETextDegradation::Full, ETextDegradation::NoArticles, ETextDegradation::Scattered })
	{
		const FString Expected = UTextTokensLibrary::ReplaceTokens(UTextDegradationLibrary::Degrade(Row.Text.ToString(), Level), Context, Level);
		TestEqual(FString::Printf(TEXT("%s is the automatic text"), LexToString(Level)), UTextChannelComponent::ComposeMessage(Row, Level, Context), Expected);
	}
	TestTrue(TEXT("Silent is empty even with variants"), UTextChannelComponent::ComposeMessage(Row, ETextDegradation::Silent, Context).IsEmpty());
	return true;
}

// --- Marks: a colour named in a text, shown in that colour ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelMarksTest, "TheLastShift.TextChannel.Marks", TextChannelTests::Flags)

bool FTextChannelMarksTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	// The parse: the text without its marks, and the marked runs in its characters.
	const FString Marked = TEXT("The panel shows the word {interactable}green{/} and later the word {entity}red{/} at {battery}.");
	const FString Plain = TEXT("The panel shows the word green and later the word red at {battery}.");
	FString Got;
	TArray<FTextMarkSpan> Spans;
	TestTrue(TEXT("A text with two marks is well formed"), UTextMarksLibrary::Parse(Marked, Got, Spans));
	TestEqual(TEXT("The parse gives the text without its marks"), Got, Plain);
	TestTrue(TEXT("Two marked runs: green as Interactable, red as Entity"), Spans.Num() == 2
		&& Spans[0].Entry == UScanColorChoice::Interactable && Got.Mid(Spans[0].Start, Spans[0].Length) == TEXT("green")
		&& Spans[1].Entry == UScanColorChoice::Entity && Got.Mid(Spans[1].Start, Spans[1].Length) == TEXT("red"));
	TestEqual(TEXT("Strip gives the same text"), UTextMarksLibrary::Strip(Marked), Plain);
	TestEqual(TEXT("A text with no mark is left as it is"), UTextMarksLibrary::Strip(Plain), Plain);
	TestTrue(TEXT("Validate: no problem"), UTextMarksLibrary::Validate(Marked).IsEmpty());
	TestEqual(TEXT("The four entries' tokens"), UTextMarksLibrary::DescribeEntries(), FString(TEXT("{scan}, {residue}, {interactable}, {entity}")));
	{
		FString OneWord;
		TArray<FTextMarkSpan> Runs;
		UTextMarksLibrary::Parse(TEXT("{scan}a{/} {residue}b c{/}"), OneWord, Runs);
		TestTrue(TEXT("Scan and Residue marks, several words in one mark"), OneWord == TEXT("a b c") && Runs.Num() == 2 && Runs[0].Entry == UScanColorChoice::Scan
			&& Runs[1].Entry == UScanColorChoice::Residue && OneWord.Mid(Runs[1].Start, Runs[1].Length) == TEXT("b c"));
	}

	// Malformed marks: a problem named, and no brace of a mark left in the text.
	struct FBad { const TCHAR* What; const TCHAR* Text; const TCHAR* Expected; };
	const FBad Bad[] = {
		{ TEXT("a mark not closed"), TEXT("The word {entity}red stays open."), TEXT("not closed") },
		{ TEXT("a mark that names no entry"), TEXT("The word {colour}red{/} has no entry."), TEXT("names no entry") },
		{ TEXT("a mark holding a token"), TEXT("The word {entity}red {still}{/} holds a token."), TEXT("a token inside a mark") },
		{ TEXT("a mark inside a mark"), TEXT("The words {entity}red {scan}blue{/} nest."), TEXT("a mark inside a mark") },
		{ TEXT("a closing token alone"), TEXT("The word red{/} closes nothing."), TEXT("closes no mark") },
		{ TEXT("an empty mark"), TEXT("The word {entity}{/} is empty."), TEXT("an empty mark") },
	};
	for (const FBad& Case : Bad)
	{
		const FString Problem = UTextMarksLibrary::Validate(Case.Text);
		FString Stripped;
		TArray<FTextMarkSpan> Runs;
		const bool bOk = UTextMarksLibrary::Parse(Case.Text, Stripped, Runs);
		AddInfo(FString::Printf(TEXT("%s: \"%s\" -> \"%s\" (%s)"), Case.What, Case.Text, *Stripped, *Problem));
		TestTrue(FString::Printf(TEXT("%s: a problem (\"%s\" in \"%s\") and the parse refuses it"), Case.What, Case.Expected, *Problem), !bOk && Problem.Contains(Case.Expected));
		TestFalse(FString::Printf(TEXT("%s: no mark's token is left in the text (\"%s\")"), Case.What, *Stripped), UTextMarksLibrary::HasMarks(Stripped));
	}

	// The shortening keeps a marked word whole at every level at which the row is shown; at Silent the row goes.
	const FString Capital = TEXT("An apple and the {interactable}Green{/} terminal and the {entity}red{/} figure are the last of the evening {still}.");
	for (const ETextDegradation Level : { ETextDegradation::Full, ETextDegradation::NoArticles, ETextDegradation::Abbreviated, ETextDegradation::Scattered })
	{
		const FString Degraded = UTextDegradationLibrary::Degrade(Capital, Level);
		AddInfo(FString::Printf(TEXT("%s: \"%s\""), LexToString(Level), *Degraded));
		TestTrue(FString::Printf(TEXT("%s keeps both marked words whole, with their marks"), LexToString(Level)),
			Degraded.Contains(TEXT("{interactable}Green{/}"), ESearchCase::CaseSensitive) && Degraded.Contains(TEXT("{entity}red{/}"), ESearchCase::CaseSensitive)
			&& UTextMarksLibrary::Validate(Degraded).IsEmpty());
	}
	TestTrue(TEXT("Silent: nothing"), UTextDegradationLibrary::Degrade(Capital, ETextDegradation::Silent).IsEmpty());
	{
		// Unmarked text: shortened exactly as before.
		const FString NoMark = UTextMarksLibrary::Strip(Capital);
		for (const ETextDegradation Level : { ETextDegradation::NoArticles, ETextDegradation::Abbreviated })
		{
			const FString A = UTextDegradationLibrary::Degrade(NoMark, Level);
			const FString B = UTextMarksLibrary::Strip(UTextDegradationLibrary::Degrade(Capital, Level));
			AddInfo(FString::Printf(TEXT("%s without marks \"%s\", with marks then stripped \"%s\""), LexToString(Level), *A, *B));
			TestTrue(FString::Printf(TEXT("%s: the marked words are the only words left unshortened"), LexToString(Level)),
				A.Len() <= B.Len() && B.Contains(TEXT("Green"), ESearchCase::CaseSensitive) && B.Contains(TEXT("red"), ESearchCase::CaseSensitive));
		}
	}

	// A row's explicit variant carries its marks too.
	{
		FAIMessageRow Row = MakeRow(ETextTrigger::EntityFound, 1, 1, TEXT("The full text with {entity}red{/} in it."));
		Row.TextAbbreviated = FText::FromString(TEXT("explicit {entity}red{/} variant {battery}"));
		const FString Variant = UTextChannelComponent::ComposeMessage(Row, ETextDegradation::Abbreviated, Context(0.31));
		TestEqual(TEXT("The variant keeps its mark, tokens replaced"), Variant, FString(TEXT("explicit {entity}red{/} variant 31%")));
	}

	// The channel: the mark is not typed, counted, held or shown.
	UTextChannelComponent* Channel = NewChannel();
	TStrongObjectPtr<UTlsTextTestListener> Listener(NewObject<UTlsTextTestListener>());
	Listener->Bind(Channel);
	bool bBrace = false;
	TestTrue(TEXT("A marked text is queued"), Channel->PushText(Marked, Context(1.0)));
	const double MarkedTyped = RunUntil(Channel, Listener.Get(), [&]()
	{
		bBrace |= Channel->GetVisibleText().Contains(TEXT("{interactable}")) || Channel->GetVisibleText().Contains(TEXT("{entity}"))
			|| Channel->GetVisibleText().Contains(TEXT("{/}"));
		return Channel->IsTypedOut();
	}, 10.0);
	const FString Typed = Channel->GetCurrentText();
	const TArray<FTextMarkSpan> Marks = Channel->GetCurrentMarks();
	TestFalse(TEXT("No mark's token is ever visible while it types"), bBrace);
	TestTrue(TEXT("The typed text is the text without marks, its {battery} written out"), !Typed.Contains(TEXT("{")) && Typed.StartsWith(TEXT("The panel shows the word green and")));
	TestTrue(TEXT("The channel gives the two marked runs in the typed text's characters"), Marks.Num() == 2 && Typed.Mid(Marks[0].Start, Marks[0].Length) == TEXT("green")
		&& Typed.Mid(Marks[1].Start, Marks[1].Length) == TEXT("red") && Marks[0].Entry == UScanColorChoice::Interactable && Marks[1].Entry == UScanColorChoice::Entity);
	const double MarkedHold = RunUntil(Channel, Listener.Get(), [&]() { return Listener->Finished.Num() > 0; }, 30.0);
	TestTrue(TEXT("No mark once the message has finished"), Channel->GetCurrentMarks().IsEmpty());
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 10.0);
	Listener->Reset();
	TestTrue(TEXT("The same text without marks is queued"), Channel->PushText(Plain, Context(1.0)));
	RunUntil(Channel, Listener.Get(), [&]() { return Listener->Started.Num() > 0; }, 5.0);
	const double PlainTyped = RunUntil(Channel, Listener.Get(), [&]() { return Channel->IsTypedOut(); }, 10.0);
	TestEqual(TEXT("Both typed the same characters"), Channel->GetCurrentText(), Typed);
	TestTrue(TEXT("Without marks: no marked run"), Channel->GetCurrentMarks().IsEmpty());
	const double PlainHold = RunUntil(Channel, Listener.Get(), [&]() { return Listener->Finished.Num() > 0; }, 30.0);
	AddInfo(FString::Printf(TEXT("typed in %.3f s with marks and %.3f s without; held %.3f s and %.3f s (%d characters)"), MarkedTyped, PlainTyped, MarkedHold, PlainHold, Typed.Len()));
	TestTrue(TEXT("The typing takes the time of the text without marks (one tick)"), FMath::Abs(MarkedTyped - PlainTyped) <= Tick * 1.5);
	TestTrue(TEXT("The hold is that of the text without marks (one tick)"), FMath::Abs(MarkedHold - PlainHold) <= Tick * 1.5);

	// At every battery level at which it is shown, the marked word is whole and marked; at Silent the row is dropped.
	for (const double Battery : { 1.0, 0.65, 0.35, 0.05 })
	{
		RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 30.0);
		Listener->Reset();
		Channel->PushText(Capital, Context(Battery));
		RunUntil(Channel, Listener.Get(), [&]() { return Channel->IsTypedOut(); }, 30.0);
		const FString Text = Channel->GetCurrentText();
		const TArray<FTextMarkSpan> Runs = Channel->GetCurrentMarks();
		AddInfo(FString::Printf(TEXT("battery %.2f (%s): \"%s\""), Battery, LexToString(Channel->GetCurrentLevel()), *Text));
		TestTrue(FString::Printf(TEXT("battery %.2f: both words whole and marked, no brace typed"), Battery), Runs.Num() == 2
			&& Text.Mid(Runs[0].Start, Runs[0].Length) == TEXT("Green") && Text.Mid(Runs[1].Start, Runs[1].Length) == TEXT("red") && !Text.Contains(TEXT("{")));
	}
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 30.0);
	Listener->Reset();
	Channel->PushText(Capital, Context(0.02));
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 5.0);
	TestEqual(TEXT("battery 0.02 (Silent): the marked row is dropped"), Listener->Started.Num(), 0);

	// The engineer's voice keeps its marks; the twin AI's text is drawn as barcodes, its marks stripped.
	{
		UDataTable* Messages = NewObject<UDataTable>(GetTransientPackage());
		Messages->RowStruct = FAIMessageRow::StaticStruct();
		Messages->AddRow(TEXT("A1_EntitySeen_1"), MakeRow(ETextTrigger::EntitySeen, 1, 1, TEXT("The engineer names {entity}red{/} in full.")));
		Channel->SetMessageTable(Messages);
		UDataTable* Twin = NewObject<UDataTable>(GetTransientPackage());
		Twin->RowStruct = FTwinAIRow::StaticStruct();
		FTwinAIRow TwinRow;
		TwinRow.Part = 1;
		TwinRow.Order = 1;
		TwinRow.Text = FText::FromString(TEXT("A twin line with {interactable}green{/} in it."));
		Twin->AddRow(TEXT("T_1_1"), TwinRow);
		Channel->SetTwinTable(Twin);
		Listener->Reset();
		Channel->PushRow(TEXT("A1_EntitySeen_1"), Context(0.05));
		RunUntil(Channel, Listener.Get(), [&]() { return Channel->IsTypedOut(); }, 30.0);
		TestTrue(TEXT("The engineer's row at battery 0.05: in full, its word marked"), Channel->GetCurrentVoice() == ETextVoice::Engineer
			&& Channel->GetCurrentText() == TEXT("The engineer names red in full.") && Channel->GetCurrentMarks().Num() == 1);
		RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 30.0);
		Channel->PushTwinPart(1);
		RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetCurrentVoice() == ETextVoice::Twin; }, 5.0);
		TestTrue(TEXT("The twin AI's row: its mark stripped, no marked run"), Channel->GetCurrentText() == TEXT("A twin line with green in it.") && Channel->GetCurrentMarks().IsEmpty());
		Channel->ClearAll();
	}
	Listener->Unbind();
	return true;
}

// --- Criterion 5 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelDurationsTest, "TheLastShift.TextChannel.Durations", TextChannelTests::Flags)

bool FTextChannelDurationsTest::RunTest(const FString& Parameters)
{
	using TextChannelTests::SecondsPerYear;
	TestEqual(TEXT("131 s at Full"), UTextTokensLibrary::FormatDuration(131.0, ETextDegradation::Full), FString(TEXT("2 minutes and 11 seconds")));
	TestEqual(TEXT("4 years at Full"), UTextTokensLibrary::FormatDuration(4.0 * SecondsPerYear, ETextDegradation::Full), FString(TEXT("4 years")));
	TestEqual(TEXT("212 years at Abbreviated"), UTextTokensLibrary::FormatDuration(212.0 * SecondsPerYear, ETextDegradation::Abbreviated), FString(TEXT("212 yrs")));
	TestEqual(TEXT("1000 years at Scattered"), UTextTokensLibrary::FormatDuration(1000.0 * SecondsPerYear, ETextDegradation::Scattered), FString(TEXT("1k y")));
	TestEqual(TEXT("Battery 0.31 at Full"), UTextTokensLibrary::FormatBattery(0.31, ETextDegradation::Full), FString(TEXT("31%")));
	TestEqual(TEXT("Battery 0.31 at Scattered"), UTextTokensLibrary::FormatBattery(0.31, ETextDegradation::Scattered), FString(TEXT("31")));
	// Neighbours of the rules above.
	TestEqual(TEXT("600 s at NoArticles"), UTextTokensLibrary::FormatDuration(600.0, ETextDegradation::NoArticles), FString(TEXT("10 minutes")));
	TestEqual(TEXT("Half a year at Full: two largest units"), UTextTokensLibrary::FormatDuration(15778800.0, ETextDegradation::Full), FString(TEXT("182 days and 15 hours")));
	TestEqual(TEXT("1 year at Full"), UTextTokensLibrary::FormatDuration(SecondsPerYear, ETextDegradation::Full), FString(TEXT("1 year")));
	TestEqual(TEXT("131 s at Scattered"), UTextTokensLibrary::FormatDuration(131.0, ETextDegradation::Scattered), FString(TEXT("2 m")));
	TestEqual(TEXT("0 s at Full"), UTextTokensLibrary::FormatDuration(0.0, ETextDegradation::Full), FString(TEXT("0 seconds")));
	TestEqual(TEXT("Battery 0.31 at Abbreviated"), UTextTokensLibrary::FormatBattery(0.31, ETextDegradation::Abbreviated), FString(TEXT("31%")));
	return true;
}

// --- Criterion 6 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelTypewriterTest, "TheLastShift.TextChannel.TypewriterQueue", TextChannelTests::Flags)

bool FTextChannelTypewriterTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	// Digits only: the same 40 characters at every level, so the speed alone is measured.
	const FString Forty = TEXT("1234567890 1234567890 1234567890 1234567");
	TestEqual(TEXT("The message has 40 characters"), Forty.Len(), 40);

	UTextChannelComponent* Channel = NewChannel();
	TStrongObjectPtr<UTlsTextTestListener> Listener(NewObject<UTlsTextTestListener>());
	Listener->Bind(Channel);

	TestTrue(TEXT("Push at battery 1.0"), Channel->PushText(Forty, Context(1.0)));
	TestTrue(TEXT("Push a second message"), Channel->PushText(TEXT("second message"), Context(1.0)));
	TestEqual(TEXT("The first starts at once"), Listener->Started.Num(), 1);
	const double Typed = RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetVisibleText().Len() >= 40; }, 10.0);
	AddInfo(FString::Printf(TEXT("40 characters at battery 1.0 typed in %.3f s (%.1f chars/s)."), Typed, Channel->GetCharsPerSecond(1.0)));
	TestTrue(TEXT("40 characters at battery 1.0 are typed in 1.0 s (one tick of tolerance)"), Typed <= 1.0 + Tick * 0.5 && Typed >= 1.0 - Tick * 1.5);
	TestTrue(TEXT("The visible text was always a prefix of the final text"), Listener->bAllPrefixes);
	TestEqual(TEXT("The final text is the message"), Channel->GetVisibleText(), Forty);

	const double Hold = RunUntil(Channel, Listener.Get(), [&]() { return Listener->Finished.Num() > 0; }, 20.0);
	const double ExpectedHold = Channel->HoldSeconds + 40 * Channel->HoldSecondsPerChar;
	AddInfo(FString::Printf(TEXT("Finished %.3f s after fully typed (expected %.3f)."), Hold, ExpectedHold));
	TestTrue(TEXT("Finishes HoldSeconds + 40 x HoldSecondsPerChar after fully typed"), FMath::Abs(Hold - ExpectedHold) <= Tick * 1.5);
	TestEqual(TEXT("OnMessageFinished fired once"), Listener->Finished.Num(), 1);
	TestFalse(TEXT("Hidden between messages"), Channel->IsVisible());

	const double Gap = RunUntil(Channel, Listener.Get(), [&]() { return Listener->Started.Num() > 1; }, 10.0);
	AddInfo(FString::Printf(TEXT("Second message started %.3f s after the first finished (GapSeconds %.2f)."), Gap, Channel->GapSeconds));
	TestTrue(TEXT("The second starts GapSeconds after the first finishes"), FMath::Abs(Gap - Channel->GapSeconds) <= Tick * 1.5);
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 20.0);
	TestEqual(TEXT("OnMessageFinished fired once per message"), Listener->Finished.Num(), 2);

	// Low battery: slower.
	Listener->Reset();
	Channel->PushText(Forty, Context(0.03));
	// Timed from the start of the message: the gap after the previous one comes first.
	RunUntil(Channel, Listener.Get(), [&]() { return Listener->Started.Num() > 0; }, 5.0);
	const double Slow = RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetVisibleText().Len() >= 40; }, 20.0);
	AddInfo(FString::Printf(TEXT("40 characters at battery 0.03 typed in %.3f s (%.2f chars/s)."), Slow, Channel->GetCharsPerSecond(0.03)));
	TestTrue(TEXT("40 characters at battery 0.03 take more than 4 s"), Slow > 4.0);
	TestTrue(TEXT("Prefixes at low battery too"), Listener->bAllPrefixes);
	Channel->ClearAll();

	// Queue limit: nothing starts while suspended.
	Channel->SetSuspended(true);
	int32 Accepted = 0;
	for (int32 I = 0; I < 8; ++I)
	{
		Accepted += Channel->PushText(FString::Printf(TEXT("queued %d"), I), Context(1.0)) ? 1 : 0;
	}
	TestEqual(TEXT("Eight messages are queued"), Accepted, 8);
	AddExpectedMessage(TEXT("the queue is full"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("A ninth queued message is refused"), Channel->PushText(TEXT("ninth"), Context(1.0)));
	TestEqual(TEXT("Still eight queued"), Channel->GetQueuedCount(), 8);

	// Suspension: nothing shown, restart from the first character.
	Channel->ClearAll();
	Channel->SetSuspended(false);
	Listener->Reset();
	Channel->PushText(Forty, Context(1.0));
	RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetVisibleText().Len() >= 20; }, 5.0);
	Channel->SetSuspended(true);
	TestTrue(TEXT("Suspended: nothing visible"), Channel->GetVisibleText().IsEmpty() && !Channel->IsVisible());
	RunUntil(Channel, Listener.Get(), [&]() { return false; }, 1.0);
	TestTrue(TEXT("Suspended: nothing typed"), Channel->GetVisibleText().IsEmpty());
	Channel->SetSuspended(false);
	TestTrue(TEXT("Resumed: visible again, from the first character"), Channel->IsVisible() && Channel->GetVisibleText().IsEmpty());
	Channel->AdvanceSeconds(Tick);
	TestTrue(TEXT("Resumed: one tick types one character"), Channel->GetVisibleText().Len() <= 1);
	TestEqual(TEXT("Resumed: the same message, not a new one"), Listener->Started.Num(), 1);

	Listener->Unbind();
	return true;
}

// --- Criterion 7 ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelSelectionTest, "TheLastShift.TextChannel.Selection", TextChannelTests::Flags)

bool FTextChannelSelectionTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
	Table->RowStruct = FAIMessageRow::StaticStruct();
	// Added out of order: the Order column decides.
	Table->AddRow(TEXT("T_AreaStart_3"), MakeRow(ETextTrigger::AreaStart, 1, 3, TEXT("third line")));
	Table->AddRow(TEXT("T_AreaStart_1"), MakeRow(ETextTrigger::AreaStart, 1, 1, TEXT("first line")));
	Table->AddRow(TEXT("T_AreaStart_2"), MakeRow(ETextTrigger::AreaStart, 1, 2, TEXT("second line")));
	Table->AddRow(TEXT("T_Spend_1"), MakeRow(ETextTrigger::Spend, 2, 1, TEXT("other act")));

	UTextChannelComponent* Channel = NewChannel();
	Channel->SetMessageTable(Table);
	TStrongObjectPtr<UTlsTextTestListener> Listener(NewObject<UTlsTextTestListener>());
	Listener->Bind(Channel);
	Channel->SetSuspended(true);

	for (int32 I = 0; I < 4; ++I)
	{
		TestTrue(FString::Printf(TEXT("PushTrigger call %d"), I + 1), Channel->PushTrigger(ETextTrigger::AreaStart, 1, Context(1.0)));
	}
	Channel->SetSuspended(false);
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 120.0);
	const FString Got = FString::JoinBy(Listener->Started, TEXT(","), [](const FName& N) { return N.ToString(); });
	TestEqual(TEXT("Four PushTrigger calls: rows in order, then the last again"), Got, FString(TEXT("T_AreaStart_1,T_AreaStart_2,T_AreaStart_3,T_AreaStart_3")));

	Listener->Reset();
	TestEqual(TEXT("PushSequence queues three"), Channel->PushSequence(ETextTrigger::AreaStart, 1, Context(1.0)), 3);
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 120.0);
	TestEqual(TEXT("PushSequence: all three in order"), FString::JoinBy(Listener->Started, TEXT(","), [](const FName& N) { return N.ToString(); }),
		FString(TEXT("T_AreaStart_1,T_AreaStart_2,T_AreaStart_3")));

	Listener->Reset();
	TestFalse(TEXT("A trigger with no row: no message"), Channel->PushTrigger(ETextTrigger::FirstEnergy, 1, Context(1.0)));
	TestEqual(TEXT("A sequence with no row: nothing"), Channel->PushSequence(ETextTrigger::AreaEntry, 3, Context(1.0)), 0);
	AddExpectedMessage(TEXT("no JumpReturn row for act 4"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("JumpReturn with no row: no message (one warning)"), Channel->PushTrigger(ETextTrigger::JumpReturn, 4, Context(1.0)));
	RunUntil(Channel, Listener.Get(), [&]() { return false; }, 1.0);
	TestEqual(TEXT("Nothing started"), Listener->Started.Num(), 0);

	Listener->Reset();
	Channel->PushRow(TEXT("T_AreaStart_1"), Context(0.02));
	RunUntil(Channel, Listener.Get(), [&]() { return false; }, 1.0);
	TestEqual(TEXT("A Silent message is discarded"), Listener->Started.Num(), 0);
	Listener->Unbind();
	return true;
}

// --- Brief 22: the engineer's lines before a row ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelEngineerLinesTest, "TheLastShift.TextChannel.EngineerLines", TextChannelTests::Flags)

bool FTextChannelEngineerLinesTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
	Table->RowStruct = FAIMessageRow::StaticStruct();
	Table->AddRow(TEXT("A1_AreaStart_1"), MakeRow(ETextTrigger::AreaStart, 1, 1, TEXT("first start line")));
	Table->AddRow(TEXT("A1_AreaStart_2"), MakeRow(ETextTrigger::AreaStart, 1, 2, TEXT("second start line")));
	Table->AddRow(TEXT("A1_Spend_1"), MakeRow(ETextTrigger::Spend, 1, 1, TEXT("the only spend line")));
	Table->AddRow(TEXT("A1_EntityFound_1"), MakeRow(ETextTrigger::EntityFound, 1, 1, TEXT("the entity found line")));
	UDataTable* Lines = NewObject<UDataTable>(GetTransientPackage());
	Lines->RowStruct = FEngineerLineRow::StaticStruct();
	auto AddLine = [Lines](const TCHAR* Name, const TCHAR* Before, int32 Order, const TCHAR* Text)
	{
		FEngineerLineRow Row;
		Row.Before = Before;
		Row.Order = Order;
		Row.Text = FText::FromString(Text);
		Lines->AddRow(Name, Row);
	};
	// Added out of order: the Order column decides.
	AddLine(TEXT("E_A1_AreaStart_2_2"), TEXT("A1_AreaStart_2"), 2, TEXT("engineer two before the second start line"));
	AddLine(TEXT("E_A1_AreaStart_2_1"), TEXT("A1_AreaStart_2"), 1, TEXT("engineer one before the second start line"));
	AddLine(TEXT("E_A1_AreaStart_1_1"), TEXT("A1_AreaStart_1"), 1, TEXT("engineer before the first start line"));
	AddLine(TEXT("E_A1_Spend_1_1"), TEXT("A1_Spend_1"), 1, TEXT("engineer before the spend line"));
	AddLine(TEXT("E_A1_EntityFound_1_1"), TEXT("A1_EntityFound_1"), 1, TEXT("engineer before the found line, battery {battery}"));
	AddLine(TEXT("E_Light_1_1"), TEXT("Light_1"), 1, TEXT("engineer before a prologue line"));

	UTextChannelComponent* Channel = NewChannel();
	Channel->SetMessageTable(Table);
	Channel->SetEngineerTable(Lines);
	TStrongObjectPtr<UTlsTextTestListener> Listener(NewObject<UTlsTextTestListener>());
	Listener->Bind(Channel);
	auto Run = [&]() { RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 300.0); };
	auto Order = [&]() { return FString::JoinBy(Listener->Started, TEXT(","), [](const FName& N) { return N.ToString(); }); };
	auto Voices = [&]() { return FString::JoinBy(Listener->StartedVoices, TEXT(","), [](ETextVoice V) { return V == ETextVoice::Engineer ? FString(TEXT("E")) : FString(TEXT("H")); }); };

	TestEqual(TEXT("FindEngineerLines: two lines before A1_AreaStart_2, in their order"),
		FString::JoinBy(UTextChannelComponent::FindEngineerLines(Lines, TEXT("A1_AreaStart_2")), TEXT(","), [](const FName& N) { return N.ToString(); }),
		FString(TEXT("E_A1_AreaStart_2_1,E_A1_AreaStart_2_2")));
	TestEqual(TEXT("PushSequence queues the two rows (the engineer lines are not counted)"), Channel->PushSequence(ETextTrigger::AreaStart, 1, Context(1.0)), 2);
	Run();
	TestEqual(TEXT("A sequence: a line before its first row, two lines in order before the row in its middle"), Order(),
		FString(TEXT("E_A1_AreaStart_1_1,A1_AreaStart_1,E_A1_AreaStart_2_1,E_A1_AreaStart_2_2,A1_AreaStart_2")));
	TestEqual(TEXT("The lines are the engineer's voice, the rows the home AI's"), Voices(), FString(TEXT("E,H,E,E,H")));
	TestEqual(TEXT("The row after the lines is unchanged"), Listener->StartedTexts.IsValidIndex(4) ? Listener->StartedTexts[4] : FString(), FString(TEXT("second start line")));

	Listener->Reset();
	for (int32 I = 0; I < 3; ++I)
	{
		Channel->PushTrigger(ETextTrigger::Spend, 1, Context(1.0));
	}
	Run();
	TestEqual(TEXT("A row that repeats: its engineer line the first time only"), Order(), FString(TEXT("E_A1_Spend_1_1,A1_Spend_1,A1_Spend_1,A1_Spend_1")));

	Listener->Reset();
	Channel->PushSequence(ETextTrigger::AreaStart, 1, Context(1.0));
	Run();
	TestEqual(TEXT("The same rows again in the same map: no engineer line"), Order(), FString(TEXT("A1_AreaStart_1,A1_AreaStart_2")));

	Listener->Reset();
	Channel->PushText(TEXT("a prologue line"), Context(1.0), TEXT("Light_1"));
	Channel->PushText(TEXT("a text without a row"), Context(1.0));
	Run();
	TestEqual(TEXT("A prologue line pushed with its row name: its engineer line first; a nameless text: none"), Order(), FString(TEXT("E_Light_1_1,Light_1,None")));

	Listener->Reset();
	Channel->PushRow(TEXT("A1_EntityFound_1"), Context(0.02));
	Run();
	TestEqual(TEXT("At Silent the home AI's row is dropped, the engineer line before it is said"), Order(), FString(TEXT("E_A1_EntityFound_1_1")));
	TestTrue(TEXT("At Silent the engineer line is in full, with its token"),
		Listener->StartedTexts.Num() == 1 && Listener->StartedTexts[0].StartsWith(TEXT("engineer before the found line, battery ")) && !Listener->StartedTexts[0].Contains(TEXT("{"))
		&& Listener->StartedLevels.Num() == 1 && Listener->StartedLevels[0] == ETextDegradation::Full);

	Listener->Reset();
	Channel->ResetSaidEngineerLines();
	Channel->PushTrigger(ETextTrigger::Spend, 1, Context(1.0));
	Run();
	TestEqual(TEXT("After ResetSaidEngineerLines (a new map) the line is said again"), Order(), FString(TEXT("E_A1_Spend_1_1,A1_Spend_1")));
	Listener->Unbind();
	return true;
}

// --- The Skip line key (Brief 60): one step a press, on the channel alone ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelSkipLineTest, "TheLastShift.TextChannel.SkipLine", TextChannelTests::Flags)

bool FTextChannelSkipLineTest::RunTest(const FString& Parameters)
{
	using namespace TextChannelTests;
	UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
	Table->RowStruct = FAIMessageRow::StaticStruct();
	Table->AddRow(TEXT("A1_AreaStart_1"), MakeRow(ETextTrigger::AreaStart, 1, 1, TEXT("The first start line of the fixture, long enough to be typed for a while.")));
	Table->AddRow(TEXT("A1_AreaStart_2"), MakeRow(ETextTrigger::AreaStart, 1, 2, TEXT("The second start line of the fixture, after the line said before it.")));
	Table->AddRow(TEXT("A1_AreaStart_3"), MakeRow(ETextTrigger::AreaStart, 1, 3, TEXT("The third start line of the fixture, the last one of the queue.")));
	UDataTable* Lines = NewObject<UDataTable>(GetTransientPackage());
	Lines->RowStruct = FEngineerLineRow::StaticStruct();
	FEngineerLineRow Line;
	Line.Before = TEXT("A1_AreaStart_2");
	Line.Order = 1;
	Line.Text = FText::FromString(TEXT("The engineer line before the second start line of the fixture."));
	Lines->AddRow(TEXT("E_A1_AreaStart_2_1"), Line);
	UDataTable* Twin = NewObject<UDataTable>(GetTransientPackage());
	Twin->RowStruct = FTwinAIRow::StaticStruct();
	for (int32 RowOrder = 1; RowOrder <= 2; ++RowOrder)
	{
		FTwinAIRow Row;
		Row.Part = 1;
		Row.Order = RowOrder;
		Row.Text = FText::FromString(FString::Printf(TEXT("Fixture twin part one, row %d, a neutral text of about seventy characters."), RowOrder));
		Twin->AddRow(FName(*FString::Printf(TEXT("T_1_%d"), RowOrder)), Row);
	}

	UTextChannelComponent* Channel = NewChannel();
	Channel->SetMessageTable(Table);
	Channel->SetEngineerTable(Lines);
	Channel->SetTwinTable(Twin);
	TStrongObjectPtr<UTlsTextTestListener> Listener(NewObject<UTlsTextTestListener>());
	Listener->Bind(Channel);
	auto Advance = [&](double Seconds) { RunUntil(Channel, Listener.Get(), []() { return false; }, Seconds); };
	auto Order = [&]() { return FString::JoinBy(Listener->Started, TEXT(","), [](const FName& N) { return N.ToString(); }); };
	auto Finished = [&]() { return FString::JoinBy(Listener->Finished, TEXT(","), [](const FName& N) { return N.ToString(); }); };

	TestTrue(TEXT("Nothing on the channel: the key does nothing"), Channel->SkipStep() == ETextSkipStep::None);
	TestEqual(TEXT("Three rows queued"), Channel->PushSequence(ETextTrigger::AreaStart, 1, Context(1.0)), 3);
	Advance(0.5);
	const int32 FullLength = Channel->GetCurrentText().Len();
	TestTrue(TEXT("The first row is being typed"), Channel->GetCurrentRowName() == TEXT("A1_AreaStart_1") && !Channel->IsCurrentTypedOut()
		&& Channel->GetShownCells() > 0 && Channel->GetShownCells() < FullLength);

	// A typing completed: the whole text at once, not ended, held for its own time from the key.
	TestTrue(TEXT("While typed: the key completes it"), Channel->SkipStep() == ETextSkipStep::Completed);
	TestTrue(TEXT("Completed: the whole text shown, the row not ended, typed out"), Channel->GetVisibleText() == Channel->GetCurrentText()
		&& Channel->GetShownCells() == FullLength && Channel->GetCurrentRowName() == TEXT("A1_AreaStart_1") && Channel->IsCurrentTypedOut()
		&& Listener->Finished.Num() == 0);
	const double CompletedAt = Listener->Clock;
	RunUntil(Channel, Listener.Get(), [&]() { return Listener->Finished.Num() > 0; }, 30.0);
	const double Held = Listener->Clock - CompletedAt;
	TestTrue(FString::Printf(TEXT("Completed: held for its own time from the key (%.3f s, expected %.3f s)"), Held, Channel->GetHoldSecondsFor(FullLength)),
		FMath::Abs(Held - Channel->GetHoldSecondsFor(FullLength)) <= 2.0 * Tick);

	// The engineer's line before the second row: two presses pass it, the row follows.
	RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetCurrentRowName() == TEXT("E_A1_AreaStart_2_1"); }, 5.0);
	Advance(0.2);
	TestTrue(TEXT("The engineer's line: the first press completes it"), Channel->GetCurrentVoice() == ETextVoice::Engineer && Channel->SkipStep() == ETextSkipStep::Completed);
	TestTrue(TEXT("The engineer's line: the second press skips it"), Channel->SkipStep() == ETextSkipStep::Skipped);
	TestTrue(TEXT("Skipped: the next row of the queue has started at once, no gap, its first character shown with the key"), Channel->GetCurrentRowName() == TEXT("A1_AreaStart_2")
		&& Channel->GetShownCells() == 1 && Channel->GetVisibleText() == Channel->GetCurrentText().Left(1) && !Channel->IsCurrentTypedOut()
		&& Channel->GetCurrentVoice() == ETextVoice::Home);
	TestEqual(TEXT("Skipped: ended as at the end of its hold (finished events in order)"), Finished(), FString(TEXT("A1_AreaStart_1,E_A1_AreaStart_2_1")));

	// One step a press: completing never skips; the second row typed at its own speed after a skip.
	const double TypingStart = Listener->Clock;
	RunUntil(Channel, Listener.Get(), [&]() { return Channel->IsCurrentTypedOut(); }, 30.0);
	const double Typing = Listener->Clock - TypingStart;
	// Its first character came with the key; the rest at its own speed.
	const double Expected = (Channel->GetCurrentText().Len() - 1) / static_cast<double>(Channel->GetCharsPerSecond(1.0));
	TestTrue(FString::Printf(TEXT("After a skip the rest of the next row is typed at its own speed (%.3f s, expected %.3f s)"), Typing, Expected),
		FMath::Abs(Typing - Expected) <= 2.0 * Tick);
	TestTrue(TEXT("Typed out by itself: the key skips it"), Channel->SkipStep() == ETextSkipStep::Skipped && Channel->GetCurrentRowName() == TEXT("A1_AreaStart_3"));

	// Suspended (Stopped, the pause menu, a travel screen, a lost run): nothing; then said from its first character.
	Advance(0.3);
	Channel->SetSuspended(true);
	TestTrue(TEXT("Suspended: the key does nothing"), Channel->SkipStep() == ETextSkipStep::None && Channel->GetCurrentRowName() == TEXT("A1_AreaStart_3"));
	Channel->SetSuspended(false);
	TestTrue(TEXT("After the suspension the row restarts from its first character"), Channel->GetShownCells() == 0 && !Channel->IsCurrentTypedOut());
	TestTrue(TEXT("The last row: completed"), Channel->SkipStep() == ETextSkipStep::Completed);
	TestTrue(TEXT("The last row: skipped, and the channel has nothing left to say"), Channel->SkipStep() == ETextSkipStep::Skipped && !Channel->IsBusy() && Channel->IsTypedOut());
	TestTrue(TEXT("Nothing left: the key does nothing"), Channel->SkipStep() == ETextSkipStep::None);
	// The queue empty at the skip: a message pushed later starts as on an empty channel (no rest of a gap waited).
	Channel->PushText(TEXT("A neutral text pushed after the skip."), Context(1.0), TEXT("Fx_Skip_Later"));
	TestTrue(TEXT("A message pushed after a skip that emptied the channel starts at once, from its first character"),
		Channel->GetCurrentRowName() == TEXT("Fx_Skip_Later") && Channel->GetShownCells() == 0);
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 30.0);
	TestEqual(TEXT("Every row said once, in order"), Order(), FString(TEXT("A1_AreaStart_1,E_A1_AreaStart_2_1,A1_AreaStart_2,A1_AreaStart_3,Fx_Skip_Later")));

	// Between two messages (the gap): nothing.
	Listener->Reset();
	Channel->PushText(TEXT("A first neutral text of the fixture."), Context(1.0), TEXT("Fx_Skip_1"));
	Channel->PushText(TEXT("A second neutral text of the fixture."), Context(1.0), TEXT("Fx_Skip_2"));
	RunUntil(Channel, Listener.Get(), [&]() { return Listener->Finished.Num() > 0; }, 30.0);
	TestTrue(TEXT("In the gap between two messages the key does nothing"), Channel->SkipStep() == ETextSkipStep::None && Channel->IsBusy());
	// A row that ends by itself: the next starts after the gap, as before.
	const double GapStart = Listener->Clock;
	RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetCurrentRowName() == TEXT("Fx_Skip_2"); }, 5.0);
	const double Gap = Listener->Clock - GapStart;
	TestTrue(FString::Printf(TEXT("After a row that ends by itself the next starts after the gap (%.3f s, expected %.3f s)"), Gap, Channel->GapSeconds),
		FMath::Abs(Gap - Channel->GapSeconds) <= 2.0 * Tick);
	RunUntil(Channel, Listener.Get(), [&]() { return !Channel->IsBusy(); }, 30.0);

	// The twin AI: its translation whole at the completion.
	Listener->Reset();
	TestEqual(TEXT("The twin AI's part queued"), Channel->PushTwinPart(1), 2);
	// After the gap that follows the last message, it starts; then a little of its typing.
	RunUntil(Channel, Listener.Get(), [&]() { return Channel->GetCurrentVoice() == ETextVoice::Twin && Channel->GetShownCells() > 0; }, 5.0);
	Advance(0.3);
	const int32 TwinLength = Channel->GetCurrentText().Len();
	TestTrue(TEXT("The twin AI's row is being typed, its translation behind"), Channel->GetCurrentVoice() == ETextVoice::Twin && Channel->GetTranslatedCells() < TwinLength);
	TestTrue(TEXT("The twin AI: completed"), Channel->SkipStep() == ETextSkipStep::Completed);
	TestTrue(FString::Printf(TEXT("The twin AI: every barcode shown and every cell translated (%d, %d of %d), typed out"), Channel->GetShownCells(), Channel->GetTranslatedCells(), TwinLength),
		Channel->GetShownCells() == TwinLength && Channel->GetTranslatedCells() == TwinLength && Channel->IsCurrentTypedOut());
	TestTrue(TEXT("The twin AI: skipped, its next row starts at once, its first cell shown with the key"), Channel->SkipStep() == ETextSkipStep::Skipped
		&& Channel->GetCurrentRowName() == TEXT("T_1_2") && Channel->GetShownCells() == 1);
	Listener->Unbind();
	return true;
}

// --- Structure of the narrative CSV files (Brief 7): never their wording, their number or their length ---

#if WITH_EDITOR
namespace NarrativeCsv
{
	static const TCHAR* AllowedTokens[] = { TEXT("{still}"), TEXT("{jump}"), TEXT("{home}"), TEXT("{battery}") };
	static const FName AIMessageTextColumns[] = { TEXT("Text"), TEXT("TextNoArticles"), TEXT("TextAbbreviated"), TEXT("TextScattered") };

	static FString Load(const TCHAR* FileName)
	{
		FString Csv;
		FFileHelper::LoadFileToString(Csv, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Narrative"), FileName));
		return Csv;
	}

	/** Non-empty physical lines of Csv minus the header: equal to the row count unless a cell spans lines. */
	static int32 CountDataLines(const FString& Csv)
	{
		TArray<FString> Lines;
		Csv.ParseIntoArrayLines(Lines, true);
		int32 Count = 0;
		for (const FString& Line : Lines)
		{
			Count += Line.TrimStartAndEnd().IsEmpty() ? 0 : 1;
		}
		return FMath::Max(Count - 1, 0);
	}

	static UDataTable* Parse(const FString& Csv, UScriptStruct* Struct, TArray<FString>& OutProblems, const TCHAR* File)
	{
		UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
		Table->RowStruct = Struct;
		for (const FString& Problem : Table->CreateTableFromCSVString(Csv))
		{
			OutProblems.Add(FString::Printf(TEXT("%s does not parse against %s: %s"), File, *Struct->GetName(), *Problem));
		}
		if (CountDataLines(Csv) != Table->GetRowMap().Num())
		{
			OutProblems.Add(FString::Printf(TEXT("%s: %d data lines for %d rows, a cell has a line break"), File, CountDataLines(Csv), Table->GetRowMap().Num()));
		}
		return Table;
	}

	static FString TextCell(const UScriptStruct* Struct, const uint8* Row, FName Column)
	{
		const FTextProperty* Property = CastField<FTextProperty>(Struct->FindPropertyByName(Column));
		return Property ? Property->GetPropertyValue_InContainer(Row).ToString() : FString();
	}

	static void CheckLineBreaks(const TCHAR* File, const FName& RowName, FName Column, const FString& Cell, TArray<FString>& OutProblems)
	{
		if (Cell.Contains(TEXT("\n")) || Cell.Contains(TEXT("\r")))
		{
			OutProblems.Add(FString::Printf(TEXT("%s, row %s, %s: the cell has a line break"), File, *RowName.ToString(), *Column.ToString()));
		}
		// The marks of a colour named in a text ({entity}red{/}): closed in the cell, naming an entry, plain words only.
		const FString MarkProblem = UTextMarksLibrary::Validate(Cell);
		if (!MarkProblem.IsEmpty())
		{
			OutProblems.Add(FString::Printf(TEXT("%s, row %s, %s: %s"), File, *RowName.ToString(), *Column.ToString(), *MarkProblem));
		}
	}

	/** A mark's own token ({interactable}, {/}): checked by the mark's rules, not as a token of the numbers. */
	static bool IsMarkToken(const FString& Token)
	{
		return Token == UTextMarksLibrary::CloseToken || (Token.Len() > 2 && !UTextMarksLibrary::GetEntryOfTokenName(Token.Mid(1, Token.Len() - 2)).IsNone());
	}

	/** Whole words of S, lowercase, with every {token} removed first. */
	static TArray<FString> WordsWithoutTokens(const FString& S)
	{
		FString Plain;
		for (int32 I = 0; I < S.Len(); ++I)
		{
			if (S[I] == TEXT('{'))
			{
				const int32 Close = S.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, I);
				if (Close != INDEX_NONE)
				{
					Plain.AppendChar(TEXT(' '));
					I = Close;
					continue;
				}
			}
			Plain.AppendChar(S[I]);
		}
		return TextChannelTests::Words(Plain);
	}

	/** Every problem of DT_AIMessages.csv (empty: the structure is right). */
	static TArray<FString> CheckAIMessages(const FString& Csv, const TCHAR* File = TEXT("DT_AIMessages.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FAIMessageRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		const UEnum* Triggers = StaticEnum<ETextTrigger>();
		const FRegexPattern NamePattern(TEXT("^A([1-4])_([A-Za-z]+)_([0-9]+)$"));
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FAIMessageRow& Row = *reinterpret_cast<const FAIMessageRow*>(Pair.Value);
			const int64 TriggerValue = static_cast<int64>(Row.Trigger);
			if (!Triggers || !Triggers->IsValidEnumValue(TriggerValue) || Triggers->GetNameStringByValue(TriggerValue).EndsWith(TEXT("_MAX")))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: invalid trigger"), File, *Name));
			}
			if (Row.Act < 1 || Row.Act > 4)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: act %d is not 1-4"), File, *Name, Row.Act));
			}
			if (Row.Order < 0 || Row.Order > 999)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: order %d is not 0-999"), File, *Name, Row.Order));
			}
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow A<act>_<Trigger>_<order>"), File, *Name));
			}
			else if (FCString::Atoi(*Match.GetCaptureGroup(1)) != Row.Act || Match.GetCaptureGroup(2) != LexToString(Row.Trigger)
				|| FCString::Atoi(*Match.GetCaptureGroup(3)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (act %d, trigger %s, order %d)"), File, *Name, Row.Act,
					LexToString(Row.Trigger), Row.Order));
			}

			for (const FName& Column : AIMessageTextColumns)
			{
				const FString Cell = TextCell(Struct, Pair.Value, Column);
				CheckLineBreaks(File, Pair.Key, Column, Cell, Problems);
				for (int32 I = 0; I < Cell.Len(); ++I)
				{
					if (Cell[I] != TEXT('{'))
					{
						continue;
					}
					const int32 Close = Cell.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, I);
					const FString Token = Close == INDEX_NONE ? Cell.Mid(I) : Cell.Mid(I, Close - I + 1);
					bool bKnown = IsMarkToken(Token);
					for (const TCHAR* Allowed : AllowedTokens)
					{
						bKnown |= Token.Equals(Allowed, ESearchCase::CaseSensitive);
					}
					if (!bKnown)
					{
						Problems.Add(FString::Printf(TEXT("%s, row %s, %s: unknown token %s (allowed: {still}, {jump}, {home}, {battery})"), File, *Name, *Column.ToString(), *Token));
					}
					else if (Token == TEXT("{jump}") && Row.Trigger != ETextTrigger::JumpReturn)
					{
						Problems.Add(FString::Printf(TEXT("%s, row %s, %s: {jump} in a %s row ({jump} belongs to JumpReturn rows only)"), File, *Name, *Column.ToString(),
							LexToString(Row.Trigger)));
					}
					I = Close == INDEX_NONE ? Cell.Len() : Close;
				}
			}
			const FString Text = Row.Text.ToString();
			if (Row.Trigger == ETextTrigger::JumpReturn && !Text.StartsWith(TEXT("[PLACEHOLDER]"), ESearchCase::CaseSensitive)
				&& !WordsWithoutTokens(Text).Contains(TEXT("still")))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: a JumpReturn text without the word \"still\" (the {still} token does not count)"), File, *Name));
			}
		}
		return Problems;
	}

	/** Every problem of DT_Endings.csv (empty: the structure is right). */
	static TArray<FString> CheckEndings(const FString& Csv, const TCHAR* File = TEXT("DT_Endings.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FEndingRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		for (const TCHAR* Required : { TEXT("Inject"), TEXT("Open"), TEXT("Loss") })
		{
			if (!Table->GetRowMap().Contains(FName(Required)))
			{
				Problems.Add(FString::Printf(TEXT("%s: no row %s (the rows are Inject, Open and Loss)"), File, Required));
			}
		}
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), TextCell(Struct, Pair.Value, TEXT("Text")), Problems);
		}
		return Problems;
	}

	/** Every { in Cell, as a problem: the other humanity's writing has no tokens. */
	static void CheckNoTokens(const TCHAR* File, const FName& RowName, const FString& Cell, TArray<FString>& OutProblems)
	{
		const int32 Open = Cell.Find(TEXT("{"));
		if (Open != INDEX_NONE)
		{
			OutProblems.Add(FString::Printf(TEXT("%s, row %s: a token (%s) in a text that takes none"), File, *RowName.ToString(), *Cell.Mid(Open, 12)));
		}
	}

	/** Every problem of DT_Logs.csv (empty: the structure is right): rows L_<order>, orders 1-999 matching their names, unique. */
	static TArray<FString> CheckLogs(const FString& Csv, const TCHAR* File = TEXT("DT_Logs.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FLogRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		const FRegexPattern NamePattern(TEXT("^L_([0-9]+)$"));
		TSet<int32> Orders;
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FLogRow& Row = *reinterpret_cast<const FLogRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow L_<order>"), File, *Name));
			}
			else if (FCString::Atoi(*Match.GetCaptureGroup(1)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its order %d"), File, *Name, Row.Order));
			}
			if (Row.Order < 1 || Row.Order > 999)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: order %d is not 1-999"), File, *Name, Row.Order));
			}
			if (Orders.Contains(Row.Order))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: order %d appears twice"), File, *Name, Row.Order));
			}
			Orders.Add(Row.Order);
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			CheckNoTokens(File, Pair.Key, Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
		}
		return Problems;
	}

	/** Every problem of DT_TwinAI.csv (empty: the structure is right): rows T_<part>_<order> matching their columns, parts 1..N with none missing. */
	static TArray<FString> CheckTwinAI(const FString& Csv, const TCHAR* File = TEXT("DT_TwinAI.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FTwinAIRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		const FRegexPattern NamePattern(TEXT("^T_([0-9]+)_([0-9]+)$"));
		TSet<int32> Parts;
		int32 MaxPart = 0;
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FTwinAIRow& Row = *reinterpret_cast<const FTwinAIRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow T_<part>_<order>"), File, *Name));
			}
			else if (FCString::Atoi(*Match.GetCaptureGroup(1)) != Row.Part || FCString::Atoi(*Match.GetCaptureGroup(2)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (part %d, order %d)"), File, *Name, Row.Part, Row.Order));
			}
			if (Row.Part < 1 || Row.Part > 99 || Row.Order < 1 || Row.Order > 999)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: part %d or order %d out of range"), File, *Name, Row.Part, Row.Order));
			}
			Parts.Add(Row.Part);
			MaxPart = FMath::Max(MaxPart, Row.Part);
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			CheckNoTokens(File, Pair.Key, Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
		}
		for (int32 Part = 1; Part <= MaxPart; ++Part)
		{
			if (!Parts.Contains(Part))
			{
				Problems.Add(FString::Printf(TEXT("%s: part %d has no row (parts are played 1 to %d in order)"), File, Part, MaxPart));
			}
		}
		return Problems;
	}

	/**
	 * Every problem of DT_Scenes.csv (empty: the structure is right): it parses, rows <Scene>_<order> matching their Scene
	 * and Order columns, (Scene, Order) unique, every Voice one of Paradise, HomeAI, Engineer and EngineerParadise, no line break, no empty text.
	 */
	static TArray<FString> CheckScenes(const FString& Csv, const TCHAR* File = TEXT("DT_Scenes.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FSceneRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		// The Voice cell as written: an unknown name would import as the enum's first value without a word.
		TArray<FString> Lines;
		Csv.ParseIntoArrayLines(Lines, true);
		const UEnum* VoiceEnum = StaticEnum<ESceneVoice>();
		for (int32 I = 1; I < Lines.Num(); ++I)
		{
			TArray<FString> Cells;
			Lines[I].ParseIntoArray(Cells, TEXT(","), false);
			if (Cells.Num() < 6 || Cells[0].TrimStartAndEnd().IsEmpty())
			{
				continue;
			}
			const FString Voice = Cells[3].TrimStartAndEnd().TrimQuotes();
			if (VoiceEnum->GetValueByNameString(Voice) == INDEX_NONE)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: voice '%s' is not Paradise, HomeAI, Engineer or EngineerParadise"), File, *Cells[0], *Voice));
			}
		}
		const FRegexPattern NamePattern(TEXT("^([A-Za-z]+)_([0-9]+)$"));
		TSet<FString> Keys;
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FSceneRow& Row = *reinterpret_cast<const FSceneRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow <Scene>_<order>"), File, *Name));
			}
			else if (FName(*Match.GetCaptureGroup(1)) != Row.Scene || FCString::Atoi(*Match.GetCaptureGroup(2)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (scene %s, order %d)"), File, *Name, *Row.Scene.ToString(), Row.Order));
			}
			const FString Key = FString::Printf(TEXT("%s/%d"), *Row.Scene.ToString(), Row.Order);
			if (Keys.Contains(Key))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: scene %s order %d appears twice"), File, *Name, *Row.Scene.ToString(), Row.Order));
			}
			Keys.Add(Key);
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
		}
		return Problems;
	}

	/**
	 * Every problem of DT_Prologue.csv (empty: the structure is right): it parses, rows <Group>_<order> matching their Group
	 * and Order columns, every Group one of Wake, Hologram, Hangar, Flight, Light, Hatch and Door, (Group, Order) unique, no line
	 * break, no empty text.
	 */
	static TArray<FString> CheckPrologue(const FString& Csv, const TCHAR* File = TEXT("DT_Prologue.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FPrologueRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		const TSet<FName> Groups = { PrologueGroups::Wake, PrologueGroups::Hologram, PrologueGroups::Hangar, PrologueGroups::Flight, PrologueGroups::Light, PrologueGroups::Hatch, PrologueGroups::Door };
		const FRegexPattern NamePattern(TEXT("^([A-Za-z]+)_([0-9]+)$"));
		TSet<FString> Keys;
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FPrologueRow& Row = *reinterpret_cast<const FPrologueRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow <Group>_<order>"), File, *Name));
			}
			else if (FName(*Match.GetCaptureGroup(1)) != Row.Group || FCString::Atoi(*Match.GetCaptureGroup(2)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (group %s, order %d)"), File, *Name, *Row.Group.ToString(), Row.Order));
			}
			if (!Groups.Contains(Row.Group))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: group '%s' is not Wake, Hologram, Hangar, Flight, Light, Hatch or Door"), File, *Name, *Row.Group.ToString()));
			}
			const FString Key = FString::Printf(TEXT("%s/%d"), *Row.Group.ToString(), Row.Order);
			if (Keys.Contains(Key))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: group %s order %d appears twice"), File, *Name, *Row.Group.ToString(), Row.Order));
			}
			Keys.Add(Key);
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
		}
		return Problems;
	}

	/**
	 * Brief 31A: every problem of DT_Epilogue.csv (empty: the structure is right): it parses with the prologue's row struct,
	 * rows <Group>_<order> matching their Group and Order columns, every Group one of Return, Landing, Passage and Chamber,
	 * (Group, Order) unique, no line break, no empty text.
	 */
	static TArray<FString> CheckEpilogue(const FString& Csv, const TCHAR* File = TEXT("DT_Epilogue.csv"))
	{
		TArray<FString> Problems;
		UScriptStruct* Struct = FPrologueRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		if (Table->GetRowMap().IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s has no rows"), File));
		}
		const FRegexPattern NamePattern(TEXT("^([A-Za-z]+)_([0-9]+)$"));
		TSet<FString> Keys;
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FPrologueRow& Row = *reinterpret_cast<const FPrologueRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow <Group>_<order>"), File, *Name));
			}
			else if (FName(*Match.GetCaptureGroup(1)) != Row.Group || FCString::Atoi(*Match.GetCaptureGroup(2)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (group %s, order %d)"), File, *Name, *Row.Group.ToString(), Row.Order));
			}
			if (!EpilogueGroups::IsEpilogueGroup(Row.Group))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: group '%s' is not Return, Landing, Passage or Chamber"), File, *Name, *Row.Group.ToString()));
			}
			const FString Key = FString::Printf(TEXT("%s/%d"), *Row.Group.ToString(), Row.Order);
			if (Keys.Contains(Key))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: group %s order %d appears twice"), File, *Name, *Row.Group.ToString(), Row.Order));
			}
			Keys.Add(Key);
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
		}
		return Problems;
	}

	/**
	 * Every problem of DT_EngineerLines.csv (empty: the structure is right), against the message, prologue and epilogue
	 * tables it points into: it parses, rows E_<Before>_<Order> matching their columns, orders 1-999, every Before the key
	 * of a row of DT_AIMessages, DT_Prologue or DT_Epilogue and never of a row shown as a label (an AreaEntry row, a Flight
	 * row, a Return or a Passage row), the text not empty, no line break, only the four tokens and {jump} only before a
	 * JumpReturn row. An empty table is right: the engineer then says nothing before a row.
	 */
	static TArray<FString> CheckEngineerLines(const FString& Csv, const FString& MessagesCsv, const FString& PrologueCsv, const FString& EpilogueCsv,
		const TCHAR* File = TEXT("DT_EngineerLines.csv"))
	{
		TArray<FString> Problems;
		TArray<FString> Ignored;
		const UDataTable* Messages = Parse(MessagesCsv, FAIMessageRow::StaticStruct(), Ignored, TEXT("DT_AIMessages.csv"));
		const UDataTable* Prologue = Parse(PrologueCsv, FPrologueRow::StaticStruct(), Ignored, TEXT("DT_Prologue.csv"));
		const UDataTable* Epilogue = Parse(EpilogueCsv, FPrologueRow::StaticStruct(), Ignored, TEXT("DT_Epilogue.csv"));
		UScriptStruct* Struct = FEngineerLineRow::StaticStruct();
		const UDataTable* Table = Parse(Csv, Struct, Problems, File);
		const FRegexPattern NamePattern(TEXT("^E_(.+)_([0-9]+)$"));
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			const FString Name = Pair.Key.ToString();
			const FEngineerLineRow& Row = *reinterpret_cast<const FEngineerLineRow*>(Pair.Value);
			FRegexMatcher Match(NamePattern, Name);
			if (!Match.FindNext())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not follow E_<Before>_<Order>"), File, *Name));
			}
			else if (FName(*Match.GetCaptureGroup(1)) != Row.Before || FCString::Atoi(*Match.GetCaptureGroup(2)) != Row.Order)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: the name does not match its columns (before %s, order %d)"), File, *Name, *Row.Before.ToString(), Row.Order));
			}
			if (Row.Order < 1 || Row.Order > 999)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: order %d is not 1-999"), File, *Name, Row.Order));
			}
			const FAIMessageRow* Message = Messages->FindRow<FAIMessageRow>(Row.Before, TEXT("Csv"), false);
			const FPrologueRow* Line = Prologue->FindRow<FPrologueRow>(Row.Before, TEXT("Csv"), false);
			const FPrologueRow* Way = Epilogue->FindRow<FPrologueRow>(Row.Before, TEXT("Csv"), false);
			if (!Message && !Line && !Way)
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: Before '%s' names no row of DT_AIMessages, DT_Prologue or DT_Epilogue"), File, *Name, *Row.Before.ToString()));
			}
			else if ((Message && Message->Trigger == ETextTrigger::AreaEntry) || (Line && Line->Group == PrologueGroups::Flight) || (Way && EpilogueGroups::IsLabelGroup(Way->Group)))
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: Before '%s' names a row shown as a label, never typed on the channel (%s)"), File, *Name, *Row.Before.ToString(),
					Message ? TEXT("an AreaEntry row") : Line ? TEXT("a Flight row") : *FString::Printf(TEXT("a %s row"), *Way->Group.ToString())));
			}
			const FString Text = TextCell(Struct, Pair.Value, TEXT("Text"));
			CheckLineBreaks(File, Pair.Key, TEXT("Text"), Text, Problems);
			if (Text.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s, row %s: empty text"), File, *Name));
			}
			for (int32 I = 0; I < Text.Len(); ++I)
			{
				if (Text[I] != TEXT('{'))
				{
					continue;
				}
				const int32 Close = Text.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, I);
				const FString Token = Close == INDEX_NONE ? Text.Mid(I) : Text.Mid(I, Close - I + 1);
				bool bKnown = IsMarkToken(Token);
				for (const TCHAR* Allowed : AllowedTokens)
				{
					bKnown |= Token.Equals(Allowed, ESearchCase::CaseSensitive);
				}
				if (!bKnown)
				{
					Problems.Add(FString::Printf(TEXT("%s, row %s: unknown token %s (allowed: {still}, {jump}, {home}, {battery})"), File, *Name, *Token));
				}
				else if (Token == TEXT("{jump}") && !(Message && Message->Trigger == ETextTrigger::JumpReturn))
				{
					Problems.Add(FString::Printf(TEXT("%s, row %s: {jump} before a row that is no JumpReturn row"), File, *Name));
				}
				I = Close == INDEX_NONE ? Text.Len() : Close;
			}
		}
		return Problems;
	}

	/** Csv with one more data line, on a line of its own. */
	static FString WithLine(const FString& Csv, const FString& Line)
	{
		return Csv + (Csv.EndsWith(TEXT("\n")) ? TEXT("") : TEXT("\n")) + Line + TEXT("\n");
	}
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelCsvTest, "TheLastShift.TextChannel.Csv", TextChannelTests::Flags)

bool FTextChannelCsvTest::RunTest(const FString& Parameters)
{
#if WITH_EDITOR
	using namespace NarrativeCsv;
	const FString Messages = Load(TEXT("DT_AIMessages.csv"));
	const FString Endings = Load(TEXT("DT_Endings.csv"));
	const FString Logs = Load(TEXT("DT_Logs.csv"));
	const FString Twin = Load(TEXT("DT_TwinAI.csv"));
	TestFalse(TEXT("Narrative/DT_AIMessages.csv is read"), Messages.IsEmpty());
	TestFalse(TEXT("Narrative/DT_Endings.csv is read"), Endings.IsEmpty());
	TestFalse(TEXT("Narrative/DT_Logs.csv is read"), Logs.IsEmpty());
	TestFalse(TEXT("Narrative/DT_TwinAI.csv is read"), Twin.IsEmpty());
	const TArray<FString> LogProblems = CheckLogs(Logs);
	const TArray<FString> TwinProblems = CheckTwinAI(Twin);
	for (const FString& Problem : LogProblems) { AddError(Problem); }
	for (const FString& Problem : TwinProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_Logs.csv: %d data lines, %d problems; DT_TwinAI.csv: %d data lines, %d problems."), CountDataLines(Logs), LogProblems.Num(),
		CountDataLines(Twin), TwinProblems.Num()));
	TestEqual(TEXT("DT_Logs.csv: structure right (parse, L_<order> names, orders, line breaks, no token)"), LogProblems.Num(), 0);
	TestEqual(TEXT("DT_TwinAI.csv: structure right (parse, T_<part>_<order> names, parts in sequence, line breaks, no token)"), TwinProblems.Num(), 0);
	const TArray<FString> MessageProblems = CheckAIMessages(Messages);
	const TArray<FString> EndingProblems = CheckEndings(Endings);
	for (const FString& Problem : MessageProblems) { AddError(Problem); }
	for (const FString& Problem : EndingProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_AIMessages.csv: %d data lines, %d problems; DT_Endings.csv: %d data lines, %d problems."), CountDataLines(Messages),
		MessageProblems.Num(), CountDataLines(Endings), EndingProblems.Num()));
	TestEqual(TEXT("DT_AIMessages.csv: structure right (parse, names, triggers, acts, tokens, {jump}, line breaks, still)"), MessageProblems.Num(), 0);
	TestEqual(TEXT("DT_Endings.csv: structure right (parse, Inject, Open, Loss, line breaks)"), EndingProblems.Num(), 0);
	const FString Scenes = Load(TEXT("DT_Scenes.csv"));
	TestFalse(TEXT("Narrative/DT_Scenes.csv is read"), Scenes.IsEmpty());
	const TArray<FString> SceneProblems = CheckScenes(Scenes);
	for (const FString& Problem : SceneProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_Scenes.csv: %d data lines, %d problems."), CountDataLines(Scenes), SceneProblems.Num()));
	TestEqual(TEXT("DT_Scenes.csv: structure right (parse, <Scene>_<order> names, voices, line breaks)"), SceneProblems.Num(), 0);
	const FString Prologue = Load(TEXT("DT_Prologue.csv"));
	TestFalse(TEXT("Narrative/DT_Prologue.csv is read"), Prologue.IsEmpty());
	const TArray<FString> PrologueProblems = CheckPrologue(Prologue);
	for (const FString& Problem : PrologueProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_Prologue.csv: %d data lines, %d problems."), CountDataLines(Prologue), PrologueProblems.Num()));
	TestEqual(TEXT("DT_Prologue.csv: structure right (parse, <Group>_<order> names, groups, line breaks)"), PrologueProblems.Num(), 0);
	const FString Epilogue = Load(TEXT("DT_Epilogue.csv"));
	TestFalse(TEXT("Narrative/DT_Epilogue.csv is read"), Epilogue.IsEmpty());
	const TArray<FString> EpilogueProblems = CheckEpilogue(Epilogue);
	for (const FString& Problem : EpilogueProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_Epilogue.csv: %d data lines, %d problems."), CountDataLines(Epilogue), EpilogueProblems.Num()));
	TestEqual(TEXT("DT_Epilogue.csv: structure right (parse, <Group>_<order> names, the four groups, line breaks)"), EpilogueProblems.Num(), 0);
	const FString EngineerLines = Load(TEXT("DT_EngineerLines.csv"));
	TestFalse(TEXT("Narrative/DT_EngineerLines.csv is read"), EngineerLines.IsEmpty());
	const TArray<FString> EngineerProblems = CheckEngineerLines(EngineerLines, Messages, Prologue, Epilogue);
	for (const FString& Problem : EngineerProblems) { AddError(Problem); }
	AddInfo(FString::Printf(TEXT("DT_EngineerLines.csv: %d data lines, %d problems."), CountDataLines(EngineerLines), EngineerProblems.Num()));
	TestEqual(TEXT("DT_EngineerLines.csv: structure right (parse, E_<Before>_<Order> names, Before names a row and no label row, line breaks, tokens)"), EngineerProblems.Num(), 0);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextChannelCsvCheckTest, "TheLastShift.TextChannel.CsvCheck", TextChannelTests::Flags)

bool FTextChannelCsvCheckTest::RunTest(const FString& Parameters)
{
#if WITH_EDITOR
	using namespace NarrativeCsv;
	// Each case adds one bad row to a copy of the committed file, so it holds whatever the file holds. A fixture key is never a key
	// a real table has or could have: it carries the prefix Fx where the table's name rule allows one (no name rule, or a case
	// about a bad name, an unknown group or a row that does not exist), else an order from 901 to 999, which no narrative row uses.
	const FString Base = Load(TEXT("DT_AIMessages.csv"));
	TestEqual(TEXT("The committed DT_AIMessages.csv has no problem before a bad row is added"), CheckAIMessages(Base).Num(), 0);
	struct FCase { const TCHAR* What; const TCHAR* Line; const TCHAR* Expected; };
	const FCase Cases[] = {
		{ TEXT("an unknown token"), TEXT("A1_Spend_901,Spend,1,901,\"A test line with {bogus} in it.\",,,"), TEXT("unknown token {bogus}") },
		{ TEXT("{jump} in a Spend row"), TEXT("A1_Spend_902,Spend,1,902,\"A test line with {jump} in it.\",,,"), TEXT("{jump} in a Spend row") },
		{ TEXT("a line break in a cell"), TEXT("A1_Spend_903,Spend,1,903,\"A test line,\nbroken in two.\",,,"), TEXT("line break") },
		{ TEXT("a JumpReturn text without \"still\""), TEXT("A1_JumpReturn_904,JumpReturn,1,904,\"A return after {still} with a jump of {jump}.\",,,"),
			TEXT("without the word \"still\"") },
		{ TEXT("a mark not closed"), TEXT("A1_Spend_905,Spend,1,905,\"A test line with {entity}red and no end.\",,,"), TEXT("a mark not closed") },
		{ TEXT("a mark that names no entry"), TEXT("A1_Spend_906,Spend,1,906,\"A test line with {colour}red{/} in it.\",,,"), TEXT("a mark that names no entry") },
		{ TEXT("a mark that holds a token"), TEXT("A1_Spend_907,Spend,1,907,\"A test line with {entity}red {battery}{/} in it.\",,,"), TEXT("a token inside a mark") },
		{ TEXT("a mark not closed in a variant"), TEXT("A1_Spend_908,Spend,1,908,\"A test line.\",\"A test variant with {interactable}green.\",,"), TEXT("a mark not closed") },
	};
	for (const FCase& Case : Cases)
	{
		const TArray<FString> Problems = CheckAIMessages(WithLine(Base, Case.Line), TEXT("DT_AIMessages.csv (copy)"));
		const FString All = FString::Join(Problems, TEXT(" | "));
		AddInfo(FString::Printf(TEXT("%s: %s"), Case.What, *All));
		TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All),
			Problems.Num() > 0 && All.Contains(Case.Expected, ESearchCase::CaseSensitive));
	}
	// The two tables of the other humanity's writing.
	const FCase WritingCases[] = {
		{ TEXT("a log row with a bad name"), TEXT("Fx_Log_901,901,\"A test line.\""), TEXT("does not follow L_<order>") },
		{ TEXT("a log row with a token"), TEXT("L_902,902,\"A test line with {still} in it.\""), TEXT("a token") },
		{ TEXT("a log row with a line break"), TEXT("L_903,903,\"A test line,\nbroken in two.\""), TEXT("line break") },
	};
	const FString LogBase = Load(TEXT("DT_Logs.csv"));
	TestEqual(TEXT("The committed DT_Logs.csv has no problem before a bad row is added"), CheckLogs(LogBase).Num(), 0);
	for (const FCase& Case : WritingCases)
	{
		const FString All = FString::Join(CheckLogs(WithLine(LogBase, Case.Line), TEXT("DT_Logs.csv (copy)")), TEXT(" | "));
		AddInfo(FString::Printf(TEXT("%s: %s"), Case.What, *All));
		TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All), All.Contains(Case.Expected, ESearchCase::CaseSensitive));
	}
	const FString TwinBase = Load(TEXT("DT_TwinAI.csv"));
	TestEqual(TEXT("The committed DT_TwinAI.csv has no problem before a bad row is added"), CheckTwinAI(TwinBase).Num(), 0);
	const FCase TwinCases[] = {
		{ TEXT("a twin row whose name does not match its part"), TEXT("T_1_901,2,901,\"A test line.\""), TEXT("does not match its columns") },
		{ TEXT("a twin row with a token"), TEXT("T_1_902,1,902,\"A test line with {home} in it.\""), TEXT("a token") },
		{ TEXT("a twin part with a gap before it"), TEXT("T_9_901,9,901,\"A test line.\""), TEXT("has no row") },
	};
	for (const FCase& Case : TwinCases)
	{
		const FString All = FString::Join(CheckTwinAI(WithLine(TwinBase, Case.Line), TEXT("DT_TwinAI.csv (copy)")), TEXT(" | "));
		AddInfo(FString::Printf(TEXT("%s: %s"), Case.What, *All));
		TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All), All.Contains(Case.Expected, ESearchCase::CaseSensitive));
	}

	// The marks in a prologue row too: a mark not closed, naming no entry, holding a token; a good one is accepted.
	{
		const FString PrologueBase = Load(TEXT("DT_Prologue.csv"));
		const FCase PrologueCases[] = {
			{ TEXT("a prologue row with a mark not closed"), TEXT("Wake_901,Wake,901,\"A test line with {interactable}green and no end.\""), TEXT("a mark not closed") },
			{ TEXT("a prologue row with a mark that names no entry"), TEXT("Wake_902,Wake,902,\"A test line with {green}green{/} in it.\""), TEXT("a mark that names no entry") },
			{ TEXT("a prologue row with a mark that holds a token"), TEXT("Wake_903,Wake,903,\"A test line with {interactable}green {home}{/} in it.\""), TEXT("a token inside a mark") },
		};
		for (const FCase& Case : PrologueCases)
		{
			const FString All = FString::Join(CheckPrologue(WithLine(PrologueBase, Case.Line), TEXT("DT_Prologue.csv (copy)")), TEXT(" | "));
			AddInfo(FString::Printf(TEXT("%s: %s"), Case.What, *All));
			TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All), All.Contains(Case.Expected, ESearchCase::CaseSensitive));
		}
		const TArray<FString> Good = CheckPrologue(WithLine(PrologueBase, TEXT("Wake_904,Wake,904,\"A test line with {interactable}green{/} and {entity}dark red{/} in it.\"")),
			TEXT("DT_Prologue.csv (copy, good marks)"));
		TestEqual(FString::Printf(TEXT("a prologue row with two good marks is accepted (%s)"), *FString::Join(Good, TEXT(" | "))), Good.Num(), 0);
	}

	const FString SceneBase = Load(TEXT("DT_Scenes.csv"));
	TestEqual(TEXT("The committed DT_Scenes.csv has no problem before a bad row is added"), CheckScenes(SceneBase).Num(), 0);
	const FCase SceneCases[] = {
		{ TEXT("a scene row with a bad name"), TEXT("Fx_Prologue-901,Prologue,901,HomeAI,,\"A test line.\""), TEXT("does not follow <Scene>_<order>") },
		{ TEXT("a scene row whose name does not match its order"), TEXT("Prologue_902,Prologue,903,HomeAI,,\"A test line.\""), TEXT("does not match its columns") },
		{ TEXT("a scene row with an unknown voice"), TEXT("Prologue_904,Prologue,904,Narrator,,\"A test line.\""), TEXT("is not Paradise, HomeAI, Engineer or EngineerParadise") },
		{ TEXT("a scene row with a line break"), TEXT("Prologue_905,Prologue,905,HomeAI,,\"A test line,\nbroken in two.\""), TEXT("line break") },
	};
	for (const FCase& Case : SceneCases)
	{
		const FString All = FString::Join(CheckScenes(WithLine(SceneBase, Case.Line), TEXT("DT_Scenes.csv (copy)")), TEXT(" | "));
		AddInfo(FString::Printf(TEXT("%s: %s"), Case.What, *All));
		TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All), All.Contains(Case.Expected, ESearchCase::CaseSensitive));
	}

	const FString NoLoss = Load(TEXT("DT_Endings.csv")).Replace(TEXT("\nLoss,"), TEXT("\nFx_Lost,"));
	TestTrue(TEXT("DT_Endings.csv without the Loss row fails"),
		FString::Join(CheckEndings(NoLoss, TEXT("DT_Endings.csv (copy)")), TEXT(" | ")).Contains(TEXT("no row Loss")));

	// Brief 22: the spending triggers by kind of device are accepted, each with its own row name.
	{
		FString WithKinds = Base;
		for (const TCHAR* Kind : { TEXT("SpendDoor"), TEXT("SpendLights"), TEXT("SpendBeacon"), TEXT("SpendLog"), TEXT("SpendTwin") })
		{
			WithKinds = WithLine(WithKinds, FString::Printf(TEXT("A2_%s_901,%s,2,901,\"A test spending line of its kind, battery {battery}.\",,,"), Kind, Kind));
		}
		const TArray<FString> Problems = CheckAIMessages(WithKinds, TEXT("DT_AIMessages.csv (copy with the five spending kinds)"));
		AddInfo(FString::Printf(TEXT("the five spending triggers by kind: %d problems (%s)"), Problems.Num(), *FString::Join(Problems, TEXT(" | "))));
		TestEqual(TEXT("A2_SpendDoor_901, A2_SpendLights_901, A2_SpendBeacon_901, A2_SpendLog_901 and A2_SpendTwin_901 are accepted"), Problems.Num(), 0);
		const FString BadKind = WithLine(Base, TEXT("A2_SpendLog_909,SpendDoor,2,909,\"A test line whose name is not its trigger.\",,,"));
		TestTrue(TEXT("a SpendDoor row named SpendLog fails"), FString::Join(CheckAIMessages(BadKind, TEXT("DT_AIMessages.csv (copy)")), TEXT(" | ")).Contains(TEXT("does not match its columns")));
	}

	// Brief 22: the engineer's lines, against the committed message and prologue tables, with fixture files of one bad row each.
	const FString EngineerBase = Load(TEXT("DT_EngineerLines.csv"));
	const FString MessageBase = Load(TEXT("DT_AIMessages.csv"));
	const FString PrologueBase = Load(TEXT("DT_Prologue.csv"));
	const FString EpilogueBase = Load(TEXT("DT_Epilogue.csv"));
	TestEqual(TEXT("The committed DT_EngineerLines.csv has no problem before a bad row is added"), CheckEngineerLines(EngineerBase, MessageBase, PrologueBase, EpilogueBase).Num(), 0);
	// Brief 31A: the epilogue's file with one bad row.
	{
		const FString BadGroup = WithLine(EpilogueBase, TEXT("FxArrival_909,FxArrival,909,\"A test line.\""));
		const FString All = FString::Join(CheckEpilogue(BadGroup, TEXT("DT_Epilogue.csv (copy)")), TEXT(" | "));
		AddInfo(FString::Printf(TEXT("an epilogue row of an unknown group: %s"), *All));
		TestTrue(TEXT("an epilogue row of an unknown group fails"), All.Contains(TEXT("is not Return, Landing, Passage or Chamber")));
	}
	const FCase EngineerCases[] = {
		{ TEXT("an engineer line before a row that does not exist"), TEXT("E_Fx_A1_AreaStart_99_901,Fx_A1_AreaStart_99,901,\"A test line.\""), TEXT("names no row of DT_AIMessages, DT_Prologue or DT_Epilogue") },
		{ TEXT("an engineer line before the area entry label"), TEXT("E_A1_AreaEntry_1_901,A1_AreaEntry_1,901,\"A test line.\""), TEXT("names a row shown as a label") },
		{ TEXT("an engineer line before the Flight label"), TEXT("E_Flight_1_901,Flight_1,901,\"A test line.\""), TEXT("names a row shown as a label") },
		{ TEXT("an engineer line before the Return label (Brief 31A)"), TEXT("E_Return_1_901,Return_1,901,\"A test line.\""), TEXT("never typed on the channel (a Return row)") },
		{ TEXT("an engineer line before the Passage label (Brief 31A)"), TEXT("E_Passage_1_901,Passage_1,901,\"A test line.\""), TEXT("never typed on the channel (a Passage row)") },
		{ TEXT("an engineer line whose name is not its columns"), TEXT("E_A1_AreaStart_1_907,A1_AreaStart_1,908,\"A test line.\""), TEXT("does not match its columns") },
		{ TEXT("an engineer line with {jump} before a row that is no return"), TEXT("E_A1_AreaStart_1_909,A1_AreaStart_1,909,\"A test line with {jump} in it.\""), TEXT("{jump} before a row") },
	};
	for (const FCase& Case : EngineerCases)
	{
		const FString Fixture = WithLine(EngineerBase, Case.Line);
		const FString All = FString::Join(CheckEngineerLines(Fixture, MessageBase, PrologueBase, EpilogueBase, TEXT("DT_EngineerLines.csv (fixture)")), TEXT(" | "));
		AddInfo(FString::Printf(TEXT("%s: fixture file:\n%s\nproblems: %s"), Case.What, *Fixture, *All));
		TestTrue(FString::Printf(TEXT("%s fails with a clear message (\"%s\" in: %s)"), Case.What, Case.Expected, *All), All.Contains(Case.Expected, ESearchCase::CaseSensitive));
	}
	{
		// Good lines before a row in the middle of a sequence, two before the same row, before a prologue line and a return.
		FString Good = EngineerBase;
		for (const TCHAR* Line : { TEXT("E_A1_AreaStart_2_901,A1_AreaStart_2,901,\"A test line.\""), TEXT("E_A1_AreaStart_2_902,A1_AreaStart_2,902,\"A second test line.\""),
			TEXT("E_Door_1_901,Door_1,901,\"A test line before a prologue line.\""), TEXT("E_A1_JumpReturn_1_901,A1_JumpReturn_1,901,\"A test line with {jump} before a return.\""),
			TEXT("E_Landing_1_901,Landing_1,901,\"A test line before a Landing line, battery {battery}.\""), TEXT("E_Chamber_1_901,Chamber_1,901,\"A test line before a Chamber line.\"") })
		{
			Good = WithLine(Good, Line);
		}
		const TArray<FString> Problems = CheckEngineerLines(Good, MessageBase, PrologueBase, EpilogueBase, TEXT("DT_EngineerLines.csv (fixture, good rows)"));
		AddInfo(FString::Printf(TEXT("good engineer lines: %d problems (%s)"), Problems.Num(), *FString::Join(Problems, TEXT(" | "))));
		TestEqual(TEXT("engineer lines in the middle of a sequence, two before one row, before a prologue line, {jump} before a return, before a Landing and a Chamber row are accepted"), Problems.Num(), 0);
	}
#endif
	return true;
}

// --- The other humanity's writing (Brief 8) ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTwinWritingDealTest, "TheLastShift.TwinWriting.Deal", TextChannelTests::Flags)

bool FTwinWritingDealTest::RunTest(const FString& Parameters)
{
	const auto Join = [](const TArray<int32>& Orders) { return FString::JoinBy(Orders, TEXT(","), [](int32 O) { return FString::FromInt(O); }); };
	const TArray<int32> Eight = { 8, 7, 6, 5, 4, 3, 2, 1 };
	TestEqual(TEXT("8 entries, 2 terminals: the first paid gets 8,7,6,5"), Join(TwinWriting::DealLogGroup(Eight, 2, 0)), FString(TEXT("8,7,6,5")));
	TestEqual(TEXT("8 entries, 2 terminals: the second paid gets 4,3,2,1"), Join(TwinWriting::DealLogGroup(Eight, 2, 1)), FString(TEXT("4,3,2,1")));
	const TArray<int32> Five = { 5, 4, 3, 2, 1 };
	TestEqual(TEXT("5 entries, 2 terminals: 5,4,3"), Join(TwinWriting::DealLogGroup(Five, 2, 0)), FString(TEXT("5,4,3")));
	TestEqual(TEXT("5 entries, 2 terminals: then 2,1"), Join(TwinWriting::DealLogGroup(Five, 2, 1)), FString(TEXT("2,1")));
	TestEqual(TEXT("8 entries, 3 terminals: 3, 3 and 2 entries"), FString::Printf(TEXT("%d %d %d"), TwinWriting::DealLogGroup(Eight, 3, 0).Num(),
		TwinWriting::DealLogGroup(Eight, 3, 1).Num(), TwinWriting::DealLogGroup(Eight, 3, 2).Num()), FString(TEXT("3 3 2")));
	TestEqual(TEXT("Past the last group: nothing"), TwinWriting::DealLogGroup(Eight, 2, 2).Num(), 0);
	TestEqual(TEXT("One terminal gets every entry"), Join(TwinWriting::DealLogGroup(Five, 1, 0)), FString(TEXT("5,4,3,2,1")));

	// The twin voice: barcodes first, the translation 10 behind, never ahead, catching up after the end.
	int32 Shown = 0;
	int32 Translated = 0;
	TwinWriting::GetTwinCounts(60, 4.0, 10, Shown, Translated);
	TestTrue(TEXT("Twin counts at 4 typed: 4 shown, 0 translated"), Shown == 4 && Translated == 0);
	TwinWriting::GetTwinCounts(60, 25.0, 10, Shown, Translated);
	TestTrue(TEXT("Twin counts at 25 typed: 25 shown, 15 translated"), Shown == 25 && Translated == 15);
	TwinWriting::GetTwinCounts(60, 64.0, 10, Shown, Translated);
	TestTrue(TEXT("Twin counts at 64 typed: every barcode shown, 54 translated"), Shown == 60 && Translated == 54);
	TwinWriting::GetTwinCounts(60, 70.0, 10, Shown, Translated);
	TestTrue(TEXT("Twin counts at 70 typed: every cell translated"), Shown == 60 && Translated == 60);
	bool bNeverAhead = true;
	for (double Units = 0.0; Units < 80.0; Units += 0.37)
	{
		TwinWriting::GetTwinCounts(60, Units, 10, Shown, Translated);
		bNeverAhead &= Translated <= Shown && Translated == FMath::Clamp(static_cast<int32>(FMath::FloorToDouble(Units + 1.e-4)) - 10, 0, Shown);
	}
	TestTrue(TEXT("Twin counts: the translation is never ahead of the barcodes"), bNeverAhead);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
