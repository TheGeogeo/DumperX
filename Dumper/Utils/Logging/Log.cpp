#include "Logging/Log.h"

#include <Windows.h>

#include <exception>
#include <fstream>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <vector>

namespace
{
	constexpr size_t RuleWidth = 60;
	constexpr int32_t StepLabelWidth = 16;
	constexpr int32_t ProgressBarWidth = 24;
	constexpr auto ProgressRedrawInterval = std::chrono::milliseconds(100);

	constexpr const char* HeaderText = "DumperX";

	/* Virtual terminal sequences, only written when the console supports them. */
	constexpr const wchar_t* Reset = L"\x1b[0m";
	constexpr const wchar_t* Bold = L"\x1b[1m";
	constexpr const wchar_t* Gray = L"\x1b[90m";
	constexpr const wchar_t* SectionColor = L"\x1b[96;1m";
	constexpr const wchar_t* ClearLine = L"\r\x1b[2K";

	/*
	* Unicode glyphs from the WGL4 set, which the default console fonts (Consolas, Lucida Console) contain. Written as code
	* points: MSVC reads a source file without BOM in the active code page, so a literal non-ASCII character would be garbled.
	*/
	constexpr wchar_t InfoGlyph[] = { 0x00B7, 0 };     // middle dot
	constexpr wchar_t SuccessGlyph[] = { 0x221A, 0 };  // square root, used as a check mark
	constexpr wchar_t ErrorGlyph[] = { 0x00D7, 0 };    // multiplication sign
	constexpr wchar_t SectionGlyph[] = { 0x25BA, 0 };  // right-pointing pointer
	constexpr wchar_t RuleGlyph[] = { 0x2500, 0 };     // box drawings light horizontal
	constexpr wchar_t BarFullGlyph[] = { 0x2588, 0 };  // full block
	constexpr wchar_t BarEmptyGlyph[] = { 0x2591, 0 }; // light shade

	struct FLevelStyle
	{
		const wchar_t* Glyph;
		const wchar_t* AsciiGlyph;
		const wchar_t* GlyphColor;
		const wchar_t* TextColor;
		const char* FileLabel;
	};

	constexpr FLevelStyle LevelStyles[] =
	{
		/* Info    */ { InfoGlyph,    L"-", L"\x1b[90m", L"",         "INFO " },
		/* Success */ { SuccessGlyph, L"+", L"\x1b[92m", L"",         "OK   " },
		/* Warning */ { L"!",         L"!", L"\x1b[93m", L"\x1b[93m", "WARN " },
		/* Error   */ { ErrorGlyph,   L"x", L"\x1b[91m", L"\x1b[91m", "ERROR" },
		/* Prompt  */ { L"?",         L"?", L"\x1b[96m", L"\x1b[1m",  "ASK  " },
	};

	/* Turns every line written to std::cerr into an Info line. */
	class FCerrCapture final : public std::streambuf
	{
	private:
		std::string PendingLine;

	public:
		void FlushPendingLine()
		{
			if (!PendingLine.empty() && PendingLine.back() == '\r')
				PendingLine.pop_back();

			if (PendingLine.find_first_not_of(" \t") != std::string::npos)
				Log::Write(Log::ELevel::Info, PendingLine);

			PendingLine.clear();
		}

	protected:
		int_type overflow(int_type Character) override
		{
			if (traits_type::eq_int_type(Character, traits_type::eof()))
				return traits_type::not_eof(Character);

			const char AsChar = traits_type::to_char_type(Character);

			if (AsChar == '\n')
			{
				FlushPendingLine();
			}
			else
			{
				PendingLine.push_back(AsChar);
			}

			return Character;
		}

		std::streamsize xsputn(const char* Data, std::streamsize Count) override
		{
			for (std::streamsize i = 0; i < Count; i++)
				overflow(traits_type::to_int_type(Data[i]));

			return Count;
		}
	};

	struct FLogState
	{
		std::mutex Mutex;

		HANDLE Console = INVALID_HANDLE_VALUE;
		bool bHasVirtualTerminal = false;

		std::ofstream File;
		bool bKeepLinesForFile = true;
		std::vector<std::string> KeptFileLines;

		std::string CurrentSection;
		std::string PendingSection;
		bool bIsIndented = false;

		std::vector<std::pair<Log::ELevel, std::string>> Issues;

		bool bIsStepActive = false;
		std::string StepLabel;
		int32_t ProgressTotal = 0;
		int32_t ProgressCurrent = 0;
		bool bIsProgressVisible = false;
		std::chrono::steady_clock::time_point LastProgressDraw;

		FCerrCapture CerrCapture;
		std::streambuf* OriginalCerrBuffer = nullptr;

		~FLogState()
		{
			/* Shutdown() was skipped (exit() on a fatal error): std::cerr must not keep pointing to the destroyed capture. */
			if (OriginalCerrBuffer && std::cerr.rdbuf() == &CerrCapture)
				std::cerr.rdbuf(OriginalCerrBuffer);
		}
	};

	FLogState State;

	/*
	* Messages are narrow strings in UTF-8 (FString::ToString(), e.g. the game name) or in the active code page (paths from
	* std::filesystem::path::string()). Text that is not valid UTF-8 is read in the active code page.
	*/
	std::wstring ToWide(std::string_view Text)
	{
		if (Text.empty())
			return {};

		UINT CodePage = CP_UTF8;
		DWORD Flags = MB_ERR_INVALID_CHARS;

		int Size = MultiByteToWideChar(CodePage, Flags, Text.data(), static_cast<int>(Text.size()), nullptr, 0);

		if (Size == 0)
		{
			CodePage = CP_ACP;
			Flags = 0;
			Size = MultiByteToWideChar(CodePage, Flags, Text.data(), static_cast<int>(Text.size()), nullptr, 0);
		}

		std::wstring Result(Size, L'\0');
		MultiByteToWideChar(CodePage, Flags, Text.data(), static_cast<int>(Text.size()), Result.data(), Size);

		return Result;
	}

	std::wstring Repeat(const wchar_t* Glyph, size_t Count)
	{
		std::wstring Result;

		for (size_t i = 0; i < Count; i++)
			Result += Glyph;

		return Result;
	}

	std::string FormatDuration(std::chrono::steady_clock::duration Duration)
	{
		const double Milliseconds = std::chrono::duration<double, std::milli>(Duration).count();

		if (Milliseconds < 1000.0)
			return std::format("{:.0f} ms", Milliseconds);

		return std::format("{:.1f} s", Milliseconds / 1000.0);
	}

	std::string CountText(size_t Count, const char* Noun)
	{
		return std::format("{} {}{}", Count, Noun, Count == 1 ? "" : "s");
	}

	/* The functions below expect State.Mutex to be locked. */

	bool HasConsole()
	{
		return State.Console != INVALID_HANDLE_VALUE;
	}

	void WriteConsoleText(const std::wstring& Text)
	{
		if (!HasConsole())
			return;

		DWORD NumWritten = 0;
		WriteConsoleW(State.Console, Text.data(), static_cast<DWORD>(Text.size()), &NumWritten, nullptr);
	}

	void WriteFileLine(std::string&& Line)
	{
		if (State.File.is_open())
		{
			/* Flushed per line, so a crash of the game loses nothing. */
			State.File << Line << '\n';
			State.File.flush();
		}
		else if (State.bKeepLinesForFile)
		{
			State.KeptFileLines.push_back(std::move(Line));
		}
	}

	void HideProgress()
	{
		if (!State.bIsProgressVisible)
			return;

		WriteConsoleText(ClearLine);
		State.bIsProgressVisible = false;
	}

	void DrawProgress()
	{
		const int32_t NumFilled = State.ProgressTotal > 0 ? static_cast<int32_t>(static_cast<int64_t>(State.ProgressCurrent) * ProgressBarWidth / State.ProgressTotal) : 0;

		std::wstring Line = ClearLine;
		Line += L"  ";
		Line += Gray;
		Line += LevelStyles[static_cast<int>(Log::ELevel::Info)].Glyph;
		Line += Reset;
		Line += ToWide(std::format(" {:<{}} [", State.StepLabel, StepLabelWidth));
		Line += Repeat(BarFullGlyph, NumFilled);
		Line += Repeat(BarEmptyGlyph, ProgressBarWidth - NumFilled);
		Line += ToWide(std::format("] {}/{}", State.ProgressCurrent, State.ProgressTotal));

		WriteConsoleText(Line);

		State.bIsProgressVisible = true;
		State.LastProgressDraw = std::chrono::steady_clock::now();
	}

	/* Writes one finished line to both outputs, keeping a visible progress bar below it. */
	void EmitLine(const std::wstring& ConsoleText, std::string&& FileText)
	{
		const bool bWasProgressVisible = State.bIsProgressVisible;

		HideProgress();
		WriteConsoleText(ConsoleText + L"\n");
		WriteFileLine(std::move(FileText));

		if (bWasProgressVisible)
			DrawProgress();
	}

	void EmitRule()
	{
		std::wstring ConsoleText;

		if (State.bHasVirtualTerminal)
		{
			ConsoleText = Gray + Repeat(RuleGlyph, RuleWidth) + Reset;
		}
		else
		{
			ConsoleText = std::wstring(RuleWidth, L'-');
		}

		EmitLine(ConsoleText, std::string(RuleWidth, '-'));
	}

	void FlushPendingSection()
	{
		if (State.PendingSection.empty())
			return;

		State.CurrentSection = std::move(State.PendingSection);
		State.PendingSection.clear();
		State.bIsIndented = true;

		std::wstring ConsoleText;

		if (State.bHasVirtualTerminal)
		{
			ConsoleText = SectionColor + std::wstring(SectionGlyph) + L" " + ToWide(State.CurrentSection) + Reset;
		}
		else
		{
			ConsoleText = L"> " + ToWide(State.CurrentSection);
		}

		EmitLine(ConsoleText, "> " + State.CurrentSection);
	}

	void WriteLine(Log::ELevel Level, std::string_view Message, bool bRecordIssue)
	{
		FlushPendingSection();

		const FLevelStyle& Style = LevelStyles[static_cast<int>(Level)];
		const bool bUseVirtualTerminal = State.bHasVirtualTerminal;
		const bool bHasTextColor = bUseVirtualTerminal && Style.TextColor[0] != L'\0';

		const wchar_t* ConsoleIndent = State.bIsIndented ? L"  " : L"";
		const char* FileIndent = State.bIsIndented ? "  " : "";

		/* A message with line breaks is written as several lines, the glyph and label only on the first one. */
		size_t LineStart = 0;
		bool bIsFirstLine = true;

		while (true)
		{
			const size_t LineEnd = Message.find('\n', LineStart);
			std::string_view Line = Message.substr(LineStart, LineEnd == std::string_view::npos ? std::string_view::npos : LineEnd - LineStart);

			if (!Line.empty() && Line.back() == '\r')
				Line.remove_suffix(1);

			std::wstring ConsoleText;

			if (HasConsole())
			{
				ConsoleText = ConsoleIndent;

				if (bUseVirtualTerminal)
					ConsoleText += Style.GlyphColor;

				ConsoleText += bIsFirstLine ? (bUseVirtualTerminal ? Style.Glyph : Style.AsciiGlyph) : L" ";

				if (bUseVirtualTerminal)
					ConsoleText += Reset;

				ConsoleText += L' ';

				if (bHasTextColor)
					ConsoleText += Style.TextColor;

				ConsoleText += ToWide(Line);

				if (bHasTextColor)
					ConsoleText += Reset;
			}

			EmitLine(ConsoleText, std::format("{}{} {}", FileIndent, bIsFirstLine ? Style.FileLabel : "     ", Line));

			if (LineEnd == std::string_view::npos)
				break;

			LineStart = LineEnd + 1;
			bIsFirstLine = false;
		}

		if (bRecordIssue && (Level == Log::ELevel::Warning || Level == Log::ELevel::Error))
			State.Issues.emplace_back(Level, std::string(Message));
	}
}

void Log::Init()
{
	std::scoped_lock Lock(State.Mutex);

	/* Fails if the game already has a console, which is then used. */
	AllocConsole();

	State.Console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

	DWORD Mode = 0;
	if (HasConsole() && GetConsoleMode(State.Console, &Mode))
		State.bHasVirtualTerminal = SetConsoleMode(State.Console, Mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;

	State.OriginalCerrBuffer = std::cerr.rdbuf(&State.CerrCapture);

	const std::wstring HeaderConsoleText = State.bHasVirtualTerminal ? (Bold + ToWide(HeaderText) + Reset) : ToWide(HeaderText);

	EmitLine(HeaderConsoleText, HeaderText);
	EmitRule();
}

void Log::OpenFile(const std::wstring& Path)
{
	std::scoped_lock Lock(State.Mutex);

	if (!Path.empty())
	{
		State.File.open(Path, std::ios::out | std::ios::trunc);

		if (State.File.is_open())
		{
			for (const std::string& Line : State.KeptFileLines)
				State.File << Line << '\n';

			State.File.flush();
		}
	}

	State.bKeepLinesForFile = false;
	State.KeptFileLines.clear();
	State.KeptFileLines.shrink_to_fit();

	if (!Path.empty() && !State.File.is_open())
		WriteLine(ELevel::Warning, "Failed to open log file, logging to console instead.", true);
}

void Log::Shutdown()
{
	/* Outside of the lock: the capture writes its last line through Log::Write(). */
	std::cerr.flush();
	State.CerrCapture.FlushPendingLine();

	std::scoped_lock Lock(State.Mutex);

	if (State.OriginalCerrBuffer)
	{
		std::cerr.rdbuf(State.OriginalCerrBuffer);
		State.OriginalCerrBuffer = nullptr;
	}

	HideProgress();

	if (State.File.is_open())
		State.File.close();

	if (HasConsole())
	{
		CloseHandle(State.Console);
		State.Console = INVALID_HANDLE_VALUE;
	}

	FreeConsole();
}

void Log::Write(ELevel Level, std::string_view Message)
{
	std::scoped_lock Lock(State.Mutex);

	WriteLine(Level, Message, true);
}

void Log::Section(std::string_view Title)
{
	std::scoped_lock Lock(State.Mutex);

	/* Already the current section: the next lines continue it. */
	if (State.bIsIndented && Title == State.CurrentSection)
	{
		State.PendingSection.clear();
		return;
	}

	State.PendingSection = Title;
}

void Log::Milestone(ELevel Level, std::string_view Message)
{
	std::scoped_lock Lock(State.Mutex);

	State.PendingSection.clear();
	State.CurrentSection.clear();
	State.bIsIndented = false;

	EmitRule();
	WriteLine(Level, Message, true);
}

void Log::WriteIssueSummary()
{
	std::scoped_lock Lock(State.Mutex);

	if (State.Issues.empty())
		return;

	size_t NumErrors = 0;

	for (const auto& [Level, Message] : State.Issues)
	{
		if (Level == ELevel::Error)
			NumErrors++;
	}

	const size_t NumWarnings = State.Issues.size() - NumErrors;

	std::string Summary;

	if (NumWarnings > 0 && NumErrors > 0)
	{
		Summary = std::format("{} and {} during the dump:", CountText(NumWarnings, "warning"), CountText(NumErrors, "error"));
	}
	else
	{
		Summary = std::format("{} during the dump:", NumErrors > 0 ? CountText(NumErrors, "error") : CountText(NumWarnings, "warning"));
	}

	WriteLine(NumErrors > 0 ? ELevel::Error : ELevel::Warning, Summary, false);

	const bool bWasIndented = State.bIsIndented;
	State.bIsIndented = true;

	for (const auto& [Level, Message] : State.Issues)
		WriteLine(Level, Message, false);

	State.bIsIndented = bWasIndented;
}

void Log::SetProgressTotal(int32_t Total)
{
	std::scoped_lock Lock(State.Mutex);

	if (!State.bIsStepActive)
		return;

	State.ProgressTotal = Total;
	State.ProgressCurrent = 0;

	if (State.bHasVirtualTerminal && Total > 0)
		DrawProgress();
}

void Log::AdvanceProgress()
{
	std::scoped_lock Lock(State.Mutex);

	if (!State.bIsStepActive || State.ProgressTotal <= 0)
		return;

	State.ProgressCurrent++;

	if (State.bHasVirtualTerminal && (std::chrono::steady_clock::now() - State.LastProgressDraw) >= ProgressRedrawInterval)
		DrawProgress();
}

Log::FStep::FStep(std::string_view Label)
	: StartTime(std::chrono::steady_clock::now()), NumUncaughtExceptions(std::uncaught_exceptions())
{
	std::scoped_lock Lock(State.Mutex);

	State.bIsStepActive = true;
	State.StepLabel = Label;
	State.ProgressTotal = 0;
	State.ProgressCurrent = 0;
}

Log::FStep::~FStep()
{
	std::scoped_lock Lock(State.Mutex);

	HideProgress();

	State.bIsStepActive = false;
	State.ProgressTotal = 0;

	/* Unwound by an exception, a memory fault included: the error boundary in MainThread reports it. */
	if (std::uncaught_exceptions() > NumUncaughtExceptions)
		return;

	WriteLine(ELevel::Success, std::format("{:<{}} {}", State.StepLabel, StepLabelWidth, FormatDuration(std::chrono::steady_clock::now() - StartTime)), true);
}
