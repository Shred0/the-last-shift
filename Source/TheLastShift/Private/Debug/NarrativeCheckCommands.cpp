// SPDX-License-Identifier: MIT

// tls.Narrative.Check [CsvFolder]: compares each of the eight narrative DataTables with its CSV file, row by row and cell
// by cell (the row count, the keys in order, every column of the CSV), logs one line per table, the first ten differences
// in full and a summary of passed and failed checks, and lists every row of the tables whose text holds [PLACEHOLDER].
// CsvFolder (absolute or relative to the project) reads the CSV files from another folder, so that the check can be shown
// to fail; by default it reads Narrative/. Each table is the asset the config names ([/Script/TheLastShift.TheLastShiftSettings]
// in DefaultGame.ini), not what the settings point at now, so a test's fixture tables never stand in for it. It reads and
// changes nothing. An editor command: a package has no CSV files.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING && WITH_EDITOR

#include "DataTableUtils.h"
#include "Engine/DataTable.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Csv/CsvParser.h"
#include "TheLastShift.h"
#include "UObject/UnrealType.h"

namespace NarrativeCheck
{
	/** The eight tables: the settings' key that names the asset in the config, and the CSV file it is imported from. */
	struct FTableSpec
	{
		const TCHAR* ConfigKey;
		const TCHAR* CsvFile;
	};

	static const FTableSpec Tables[] = {
		{ TEXT("AIMessagesTable"), TEXT("DT_AIMessages.csv") },
		{ TEXT("EngineerLinesTable"), TEXT("DT_EngineerLines.csv") },
		{ TEXT("ScenesTable"), TEXT("DT_Scenes.csv") },
		{ TEXT("EndingsTable"), TEXT("DT_Endings.csv") },
		{ TEXT("PrologueTable"), TEXT("DT_Prologue.csv") },
		{ TEXT("LogsTable"), TEXT("DT_Logs.csv") },
		{ TEXT("TwinAITable"), TEXT("DT_TwinAI.csv") },
		{ TEXT("EpilogueTable"), TEXT("DT_Epilogue.csv") },
	};

	static const TCHAR* SettingsSection = TEXT("/Script/TheLastShift.TheLastShiftSettings");
	static const TCHAR* Placeholder = TEXT("[PLACEHOLDER]");
	static const int32 MaxDifferencesShown = 10;

	struct FRun
	{
		int32 Passed = 0;
		int32 Failed = 0;
		int32 DifferencesShown = 0;
		int32 DifferencesHidden = 0;

		void Check(bool bOk, const FString& What)
		{
			(bOk ? Passed : Failed)++;
			UE_LOG(LogTheLastShift, Log, TEXT("NARRATIVE CHECK %s: %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), *What);
		}

		void Difference(const FString& What)
		{
			if (DifferencesShown < MaxDifferencesShown)
			{
				DifferencesShown++;
				UE_LOG(LogTheLastShift, Warning, TEXT("NARRATIVE DIFF %d: %s"), DifferencesShown, *What);
			}
			else
			{
				DifferencesHidden++;
			}
		}
	};

	/** A cell of the table as text: an FText's display string, any other property as the CSV export writes it. */
	static FString TableCell(const FProperty* Property, const uint8* Row)
	{
		if (const FTextProperty* Text = CastField<FTextProperty>(Property))
		{
			return Text->GetPropertyValue_InContainer(Row).ToString();
		}
		return DataTableUtils::GetPropertyValueAsString(Property, Row, EDataTableExportFlags::None);
	}

	/**
	 * Whether the table's cell holds what the CSV's cell says. A text compares as written, character for character; any
	 * other property is imported from the CSV's cell into a scratch row the way the import does and compared as a value,
	 * so that "1" and "1" or an enum's two spellings agree. OutProblem says why an import of the cell failed.
	 */
	static bool CellEqual(const UScriptStruct* Struct, const FProperty* Property, const uint8* Row, const FString& Csv, FString& OutProblem)
	{
		if (const FTextProperty* Text = CastField<FTextProperty>(Property))
		{
			return Text->GetPropertyValue_InContainer(Row).ToString().Equals(Csv, ESearchCase::CaseSensitive);
		}
		TArray<uint8> Scratch;
		Scratch.SetNumZeroed(Struct->GetStructureSize());
		Struct->InitializeStruct(Scratch.GetData());
		OutProblem = DataTableUtils::AssignStringToProperty(Csv, Property, Scratch.GetData());
		const bool bEqual = OutProblem.IsEmpty()
			&& Property->Identical(Property->ContainerPtrToValuePtr<void>(Row), Property->ContainerPtrToValuePtr<void>(Scratch.GetData()), PPF_None);
		Struct->DestroyStruct(Scratch.GetData());
		return bEqual;
	}

	static FString Quote(const FString& S)
	{
		return FString::Printf(TEXT("\"%s\""), *S);
	}

	/** Where two cells part: " (first difference at character N)", counted from 1; empty when they are equal. */
	static FString FirstDifference(const FString& A, const FString& B)
	{
		const int32 Common = FMath::Min(A.Len(), B.Len());
		int32 I = 0;
		while (I < Common && A[I] == B[I])
		{
			++I;
		}
		return I == A.Len() && I == B.Len() ? FString() : FString::Printf(TEXT(" (first difference at character %d)"), I + 1);
	}

	/** Every row of Table whose cells hold the placeholder mark, as "Row.Column". */
	static TArray<FString> PlaceholderCells(const UDataTable* Table)
	{
		TArray<FString> Found;
		const UScriptStruct* Struct = Table->GetRowStruct();
		for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
		{
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (TableCell(*It, Pair.Value).Contains(Placeholder))
				{
					Found.Add(FString::Printf(TEXT("%s.%s"), *Pair.Key.ToString(), *It->GetName()));
				}
			}
		}
		return Found;
	}

	static void CheckTable(FRun& Run, const FTableSpec& Spec, const FString& Folder, TArray<FString>& OutPlaceholders)
	{
		FString AssetPath;
		GConfig->GetString(SettingsSection, Spec.ConfigKey, AssetPath, GGameIni);
		const FString CsvPath = FPaths::Combine(Folder, Spec.CsvFile);
		const FString Name = FPaths::GetBaseFilename(Spec.CsvFile);

		const UDataTable* Table = AssetPath.IsEmpty() ? nullptr : LoadObject<UDataTable>(nullptr, *AssetPath);
		Run.Check(Table != nullptr, FString::Printf(TEXT("%s: the asset the config names (%s=%s) loads"), *Name, Spec.ConfigKey, *AssetPath));
		FString Csv;
		const bool bRead = FFileHelper::LoadFileToString(Csv, *CsvPath);
		Run.Check(bRead, FString::Printf(TEXT("%s: %s is read"), *Name, *CsvPath));
		if (!Table || !bRead)
		{
			UE_LOG(LogTheLastShift, Log, TEXT("NARRATIVE TABLE %s: not compared (asset %s, CSV %s)"), *Name,
				Table ? TEXT("loaded") : TEXT("missing"), bRead ? TEXT("read") : TEXT("missing"));
			return;
		}
		const UScriptStruct* Struct = Table->GetRowStruct();
		if (!Struct)
		{
			Run.Check(false, FString::Printf(TEXT("%s: the asset has a row struct"), *Name));
			return;
		}

		const FCsvParser Parser(Csv);
		const FCsvParser::FRows& Lines = Parser.GetRows();
		if (Lines.Num() == 0)
		{
			Run.Check(false, FString::Printf(TEXT("%s: the CSV has a header"), *Name));
			return;
		}

		// The header: column 0 is the key, every other column names a property of the row struct.
		const TArray<const TCHAR*>& Header = Lines[0];
		TArray<const FProperty*> Columns;
		TArray<FString> ColumnNames;
		TArray<FString> Unknown;
		for (int32 C = 1; C < Header.Num(); ++C)
		{
			const FString Column = FString(Header[C]).TrimStartAndEnd();
			const FProperty* Property = Table->FindTableProperty(FName(*Column));
			Columns.Add(Property);
			ColumnNames.Add(Column);
			if (!Property)
			{
				Unknown.Add(Column);
			}
		}
		Run.Check(Unknown.Num() == 0, FString::Printf(TEXT("%s: every column of the CSV is a property of %s%s"), *Name, *Struct->GetName(),
			Unknown.Num() ? *FString::Printf(TEXT(" (not: %s)"), *FString::Join(Unknown, TEXT(", "))) : TEXT("")));

		// The CSV's rows, skipping lines with no key (an empty line at the end of the file).
		TArray<int32> CsvRows;
		for (int32 L = 1; L < Lines.Num(); ++L)
		{
			if (Lines[L].Num() > 0 && FCString::Strlen(Lines[L][0]) > 0)
			{
				CsvRows.Add(L);
			}
		}
		TArray<FName> TableKeys;
		Table->GetRowMap().GetKeys(TableKeys);

		Run.Check(CsvRows.Num() == TableKeys.Num(), FString::Printf(TEXT("%s: %d rows in the table, %d in the CSV"), *Name, TableKeys.Num(), CsvRows.Num()));
		if (CsvRows.Num() != TableKeys.Num())
		{
			Run.Difference(FString::Printf(TEXT("%s: the row count differs: table %d, CSV %d"), *Name, TableKeys.Num(), CsvRows.Num()));
		}

		// The keys in order, position by position.
		int32 KeysOutOfPlace = 0;
		for (int32 I = 0; I < FMath::Max(CsvRows.Num(), TableKeys.Num()); ++I)
		{
			const FString CsvKey = I < CsvRows.Num() ? FString(Lines[CsvRows[I]][0]) : FString(TEXT("(none)"));
			const FString TableKey = I < TableKeys.Num() ? TableKeys[I].ToString() : FString(TEXT("(none)"));
			if (!CsvKey.Equals(TableKey, ESearchCase::CaseSensitive))
			{
				KeysOutOfPlace++;
				Run.Difference(FString::Printf(TEXT("%s: row %d: the key is %s in the table, %s in the CSV"), *Name, I + 1, *TableKey, *CsvKey));
			}
		}
		Run.Check(KeysOutOfPlace == 0, FString::Printf(TEXT("%s: the keys in the CSV's order (%d out of place)"), *Name, KeysOutOfPlace));

		// Every cell of every CSV row, against the table's row of the same key.
		int32 Cells = 0;
		int32 CellsDiffering = 0;
		int32 RowsMissing = 0;
		for (int32 L : CsvRows)
		{
			const TArray<const TCHAR*>& Line = Lines[L];
			const FName Key(Line[0]);
			const uint8* Row = Table->FindRowUnchecked(Key);
			if (!Row)
			{
				RowsMissing++;
				Run.Difference(FString::Printf(TEXT("%s: the CSV's row %s is not in the table"), *Name, Line[0]));
				continue;
			}
			for (int32 C = 0; C < Columns.Num(); ++C)
			{
				if (!Columns[C])
				{
					continue;
				}
				Cells++;
				const FString CsvCell = C + 1 < Line.Num() ? FString(Line[C + 1]) : FString();
				FString Problem;
				if (!CellEqual(Struct, Columns[C], Row, CsvCell, Problem))
				{
					CellsDiffering++;
					const FString TableValue = TableCell(Columns[C], Row);
					Run.Difference(FString::Printf(TEXT("%s: row %s, %s: table %s, CSV %s%s%s"), *Name, Line[0], *ColumnNames[C],
						*Quote(TableValue), *Quote(CsvCell), *FirstDifference(TableValue, CsvCell),
						Problem.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Problem)));
				}
			}
		}
		Run.Check(RowsMissing == 0, FString::Printf(TEXT("%s: every row of the CSV is in the table (%d missing)"), *Name, RowsMissing));
		Run.Check(CellsDiffering == 0, FString::Printf(TEXT("%s: every cell equal (%d of %d differ)"), *Name, CellsDiffering, Cells));

		const TArray<FString> Marks = PlaceholderCells(Table);
		Run.Check(Marks.Num() == 0, FString::Printf(TEXT("%s: no row holds %s (%d cells)"), *Name, Placeholder, Marks.Num()));
		for (const FString& Mark : Marks)
		{
			OutPlaceholders.Add(FString::Printf(TEXT("%s %s"), *Name, *Mark));
		}

		UE_LOG(LogTheLastShift, Log, TEXT("NARRATIVE TABLE %s (%s, %s): %d rows in the table, %d in the CSV, %d keys out of place, %d rows missing, %d of %d cells differ, %d placeholder cells"),
			*Name, *Table->GetPathName(), *Struct->GetName(), TableKeys.Num(), CsvRows.Num(), KeysOutOfPlace, RowsMissing, CellsDiffering, Cells, Marks.Num());
	}

	static void Run(const TArray<FString>& Args)
	{
		FString Folder = FPaths::Combine(FPaths::ProjectDir(), TEXT("Narrative"));
		if (Args.Num() > 0 && !Args[0].IsEmpty())
		{
			Folder = FPaths::IsRelative(Args[0]) ? FPaths::Combine(FPaths::ProjectDir(), Args[0]) : Args[0];
		}
		Folder = FPaths::ConvertRelativePathToFull(Folder);
		FPaths::NormalizeDirectoryName(Folder);
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Narrative.Check: the eight narrative tables against the CSV files of %s"), *Folder);

		FRun R;
		TArray<FString> Placeholders;
		for (const FTableSpec& Spec : Tables)
		{
			CheckTable(R, Spec, Folder, Placeholders);
		}
		if (R.DifferencesHidden > 0)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("NARRATIVE DIFF: %d more differences not shown"), R.DifferencesHidden);
		}
		UE_LOG(LogTheLastShift, Log, TEXT("NARRATIVE PLACEHOLDERS: %d%s%s"), Placeholders.Num(), Placeholders.Num() ? TEXT(": ") : TEXT(""),
			*FString::Join(Placeholders, TEXT(", ")));
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Narrative.Check summary (%s): %d checks passed, %d failed."), R.Failed == 0 ? TEXT("PASS") : TEXT("FAIL"),
			R.Passed, R.Failed);
	}

	static FAutoConsoleCommand Command(
		TEXT("tls.Narrative.Check"),
		TEXT("tls.Narrative.Check [CsvFolder]: compares the eight narrative DataTables with their CSV files (Narrative/ by default), row by row and cell by cell, and lists the rows holding [PLACEHOLDER]. Reads only."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Run));
}

#endif // !UE_BUILD_SHIPPING && WITH_EDITOR
