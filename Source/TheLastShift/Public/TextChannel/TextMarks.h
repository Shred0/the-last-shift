// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TextMarks.generated.h"

/** A marked run of a text without its marks: Length characters from Start, shown in the colour of the legend's Entry. */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FTextMarkSpan
{
	GENERATED_BODY()

	/** First character of the run, in the text without its marks. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel", meta = (ClampMin = "0"))
	int32 Start = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel", meta = (ClampMin = "0"))
	int32 Length = 0;

	/** The legend's entry whose colour the run is shown in (UScanColorChoice: Scan, Residue, Interactable or Entity). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel")
	FName Entry;
};

/**
 * The marks of a narrative text: a pair of tokens round plain words names the legend's entry they are shown in,
 * "{interactable}green{/}", "{entity}red{/}". The four entries are the legend's (UScanColorChoice, their one owner), written
 * as the other tokens are: {scan}, {residue}, {interactable}, {entity}; {/} closes the mark. A mark holds plain words only
 * (no token, no brace, no mark inside a mark) and is closed in the same cell. The code knows the entries' names and
 * nothing of the words between them.
 *
 * A mark is not text: it is never typed, makes no sound, and counts in no length, typing time or fit. Where a place can
 * colour a word (the text channel) the text is parsed into its plain characters and its marked runs; everywhere else the
 * marks are stripped and the words shown plain. A malformed mark never shows either: its tokens are dropped.
 */
UCLASS()
class THELASTSHIFT_API UTextMarksLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The token that closes a mark: {/}. */
	static const TCHAR* const CloseToken;

	/** The token that opens Entry's mark ("{interactable}"); empty for a name that is no entry of the legend. */
	UFUNCTION(BlueprintPure, Category = "TextChannel")
	static FString GetOpenToken(FName Entry);

	/** The entry a token's name (between its braces) opens a mark of, or None. */
	static FName GetEntryOfTokenName(const FString& Name);

	/** The four opening tokens, for messages: "{scan}, {residue}, {interactable}, {entity}". */
	static FString DescribeEntries();

	/** Length of the well-formed mark ({entry}plain words{/}) that starts at Index of Text, its tokens included; 0 when none. */
	static int32 GetMarkLengthAt(const FString& Text, int32 Index);

	/** Text holds a mark's token (an opening one or {/}). */
	UFUNCTION(BlueprintPure, Category = "TextChannel")
	static bool HasMarks(const FString& Text);

	/** Text without its marks: the marked words plain. A text with no mark is given back unchanged. */
	UFUNCTION(BlueprintPure, Category = "TextChannel")
	static FString Strip(const FString& Text);

	/** Strip for an FText: the same FText when it holds no mark. */
	UFUNCTION(BlueprintPure, Category = "TextChannel")
	static FText StripText(const FText& Text);

	/**
	 * Text without its marks (OutPlain) and its marked runs in the characters of OutPlain (OutSpans, in order). False when
	 * a mark is malformed: its tokens are dropped all the same and its words stay plain.
	 */
	UFUNCTION(BlueprintCallable, Category = "TextChannel")
	static bool Parse(const FString& Text, FString& OutPlain, TArray<FTextMarkSpan>& OutSpans);

	/**
	 * The first problem of Text's marks, empty when they are well formed: a mark not closed, a mark that names no entry,
	 * a token, a brace or a mark inside a mark, an empty mark, a {/} that closes no mark.
	 */
	UFUNCTION(BlueprintPure, Category = "TextChannel")
	static FString Validate(const FString& Text);
};
