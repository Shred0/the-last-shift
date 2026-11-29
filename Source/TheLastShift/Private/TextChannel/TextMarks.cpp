// SPDX-License-Identifier: MIT

#include "TextChannel/TextMarks.h"

#include "Scan/ScanColorChoice.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextMarks)

const TCHAR* const UTextMarksLibrary::CloseToken = TEXT("{/}");

namespace TextMarksImpl
{
	static bool IsNameChar(TCHAR C)
	{
		return FChar::IsAlnum(C) || C == TEXT('_');
	}

	/** The name of the {name} token that starts at Index of S (without its braces), or empty when none starts there. */
	static FString TokenNameAt(const FString& S, int32 Index, int32& OutEnd)
	{
		OutEnd = Index;
		if (!S.IsValidIndex(Index) || S[Index] != TEXT('{'))
		{
			return FString();
		}
		int32 K = Index + 1;
		while (K < S.Len() && IsNameChar(S[K]))
		{
			++K;
		}
		if (K < S.Len() && K > Index + 1 && S[K] == TEXT('}'))
		{
			OutEnd = K + 1;
			return S.Mid(Index + 1, K - Index - 1);
		}
		return FString();
	}

	static bool IsCloseAt(const FString& S, int32 Index)
	{
		return Index + 3 <= S.Len() && S[Index] == TEXT('{') && S[Index + 1] == TEXT('/') && S[Index + 2] == TEXT('}');
	}

	/**
	 * The one walk of a text's marks: the text without them, the marked runs in its characters, and the first problem
	 * (empty when the marks are well formed). A malformed mark never shows: its tokens are dropped and its words stay plain.
	 */
	static FString Walk(const FString& S, FString* OutPlain, TArray<FTextMarkSpan>* OutSpans)
	{
		FString Problem;
		const auto Note = [&Problem](const FString& What)
		{
			if (Problem.IsEmpty())
			{
				Problem = What;
			}
		};
		FString Plain;
		Plain.Reserve(S.Len());
		FName Open = NAME_None;
		FString OpenToken;
		int32 OpenStart = 0;
		// The last token that is no mark's, since the last mark: "{colour}red{/}" names no entry.
		FString LastOtherToken;
		const int32 N = S.Len();
		int32 I = 0;
		while (I < N)
		{
			if (IsCloseAt(S, I))
			{
				if (!Open.IsNone())
				{
					const int32 Length = Plain.Len() - OpenStart;
					if (Length <= 0)
					{
						Note(FString::Printf(TEXT("an empty mark (%s%s)"), *OpenToken, UTextMarksLibrary::CloseToken));
					}
					else if (OutSpans)
					{
						FTextMarkSpan Span;
						Span.Start = OpenStart;
						Span.Length = Length;
						Span.Entry = Open;
						OutSpans->Add(Span);
					}
					Open = NAME_None;
				}
				else if (!LastOtherToken.IsEmpty())
				{
					Note(FString::Printf(TEXT("a mark that names no entry ({%s}...%s; the entries are %s)"), *LastOtherToken, UTextMarksLibrary::CloseToken,
						*UTextMarksLibrary::DescribeEntries()));
				}
				else
				{
					Note(FString::Printf(TEXT("%s closes no mark"), UTextMarksLibrary::CloseToken));
				}
				LastOtherToken.Reset();
				I += 3;
				continue;
			}
			int32 End = I;
			const FString Name = TokenNameAt(S, I, End);
			if (!Name.IsEmpty())
			{
				const FName Entry = UTextMarksLibrary::GetEntryOfTokenName(Name);
				if (!Entry.IsNone())
				{
					if (!Open.IsNone())
					{
						Note(FString::Printf(TEXT("a mark inside a mark (%s inside %s)"), *S.Mid(I, End - I), *OpenToken));
					}
					else
					{
						Open = Entry;
						OpenToken = S.Mid(I, End - I);
						OpenStart = Plain.Len();
					}
					LastOtherToken.Reset();
					I = End;
					continue;
				}
				if (!Open.IsNone())
				{
					Note(FString::Printf(TEXT("a token inside a mark ({%s} inside %s; a mark holds plain words only)"), *Name, *OpenToken));
				}
				LastOtherToken = Name;
			}
			else if (!Open.IsNone() && (S[I] == TEXT('{') || S[I] == TEXT('}')))
			{
				Note(FString::Printf(TEXT("a brace inside a mark (%s; a mark holds plain words only)"), *OpenToken));
			}
			// Everything that is no mark's token is the text: other tokens are copied as they are, for their own owner.
			const int32 Copy = Name.IsEmpty() ? 1 : End - I;
			Plain.Append(S.Mid(I, Copy));
			I += Copy;
		}
		if (!Open.IsNone())
		{
			Note(FString::Printf(TEXT("a mark not closed (%s with no %s in the same cell)"), *OpenToken, UTextMarksLibrary::CloseToken));
		}
		if (OutPlain)
		{
			*OutPlain = MoveTemp(Plain);
		}
		return Problem;
	}
}

FString UTextMarksLibrary::GetOpenToken(FName Entry)
{
	return UScanColorChoice::IsEntry(Entry) ? FString::Printf(TEXT("{%s}"), *Entry.ToString().ToLower()) : FString();
}

FName UTextMarksLibrary::GetEntryOfTokenName(const FString& Name)
{
	// The entries' names are the legend's one owner's, written as the other tokens are: lowercase.
	for (const FName& Entry : UScanColorChoice::GetEntries())
	{
		if (Entry.ToString().ToLower().Equals(Name, ESearchCase::CaseSensitive))
		{
			return Entry;
		}
	}
	return NAME_None;
}

FString UTextMarksLibrary::DescribeEntries()
{
	return FString::JoinBy(UScanColorChoice::GetEntries(), TEXT(", "), [](const FName& Entry) { return GetOpenToken(Entry); });
}

int32 UTextMarksLibrary::GetMarkLengthAt(const FString& Text, int32 Index)
{
	int32 End = Index;
	const FString Name = TextMarksImpl::TokenNameAt(Text, Index, End);
	if (Name.IsEmpty() || GetEntryOfTokenName(Name).IsNone())
	{
		return 0;
	}
	// Plain words up to the closing token: no brace between.
	for (int32 K = End; K < Text.Len(); ++K)
	{
		if (TextMarksImpl::IsCloseAt(Text, K))
		{
			return K > End ? K + 3 - Index : 0;
		}
		if (Text[K] == TEXT('{') || Text[K] == TEXT('}'))
		{
			return 0;
		}
	}
	return 0;
}

bool UTextMarksLibrary::HasMarks(const FString& Text)
{
	int32 Start = 0;
	while ((Start = Text.Find(TEXT("{"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start)) != INDEX_NONE)
	{
		int32 End = Start;
		if (TextMarksImpl::IsCloseAt(Text, Start) || !GetEntryOfTokenName(TextMarksImpl::TokenNameAt(Text, Start, End)).IsNone())
		{
			return true;
		}
		++Start;
	}
	return false;
}

FString UTextMarksLibrary::Strip(const FString& Text)
{
	if (!HasMarks(Text))
	{
		return Text;
	}
	FString Plain;
	TextMarksImpl::Walk(Text, &Plain, nullptr);
	return Plain;
}

FText UTextMarksLibrary::StripText(const FText& Text)
{
	const FString& Source = Text.ToString();
	// A text with no mark is given back as it is.
	return HasMarks(Source) ? FText::FromString(Strip(Source)) : Text;
}

bool UTextMarksLibrary::Parse(const FString& Text, FString& OutPlain, TArray<FTextMarkSpan>& OutSpans)
{
	OutSpans.Reset();
	return TextMarksImpl::Walk(Text, &OutPlain, &OutSpans).IsEmpty();
}

FString UTextMarksLibrary::Validate(const FString& Text)
{
	return TextMarksImpl::Walk(Text, nullptr, nullptr);
}
