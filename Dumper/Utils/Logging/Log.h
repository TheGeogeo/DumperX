#pragma once

#include <chrono>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

/*
* Every message of the dumper goes through this logger. Each line is written to the console (glyph and color per level,
* indented under its section) and, once OpenFile() is called with a path, to the log file as well (plain text, level label).
* Lines written to std::cerr are captured as Info lines.
*/
namespace Log
{
	enum class ELevel
	{
		Info,
		Success,
		Warning,
		Error,
		Prompt,
	};

	/* Opens the console and prints the header. Lines are kept until OpenFile() is called, so the log file starts with them. */
	void Init();

	/* Writes the kept lines, and every later line, to the file at 'Path'. An empty path only stops keeping lines. */
	void OpenFile(const std::wstring& Path);

	/* Restores std::cerr, closes the log file and frees the console. Must be called before the DLL unloads. */
	void Shutdown();

	void Write(ELevel Level, std::string_view Message);

	/* Starts a group of lines. Its title is printed before its first line, so a group without lines prints nothing. */
	void Section(std::string_view Title);

	/* Ends the current group with a separator line, then writes 'Message' unindented. */
	void Milestone(ELevel Level, std::string_view Message);

	/* Writes the warnings and errors of the whole run again, if there were any. */
	void WriteIssueSummary();

	/* Progress of the current FStep, drawn in the console only. */
	void SetProgressTotal(int32_t Total);
	void AdvanceProgress();

	/* Times a step and writes "<Label>  <duration>" when it ends. Writes nothing when an exception ends it: the step did not succeed. */
	class FStep
	{
	private:
		std::chrono::steady_clock::time_point StartTime;
		int NumUncaughtExceptions;

	public:
		explicit FStep(std::string_view Label);
		~FStep();

		FStep(const FStep&) = delete;
		FStep& operator=(const FStep&) = delete;
	};

	template<typename... ArgTypes>
	inline void Info(std::format_string<ArgTypes...> Format, ArgTypes&&... Args)
	{
		Write(ELevel::Info, std::format(Format, std::forward<ArgTypes>(Args)...));
	}

	template<typename... ArgTypes>
	inline void Success(std::format_string<ArgTypes...> Format, ArgTypes&&... Args)
	{
		Write(ELevel::Success, std::format(Format, std::forward<ArgTypes>(Args)...));
	}

	template<typename... ArgTypes>
	inline void Warning(std::format_string<ArgTypes...> Format, ArgTypes&&... Args)
	{
		Write(ELevel::Warning, std::format(Format, std::forward<ArgTypes>(Args)...));
	}

	template<typename... ArgTypes>
	inline void Error(std::format_string<ArgTypes...> Format, ArgTypes&&... Args)
	{
		Write(ELevel::Error, std::format(Format, std::forward<ArgTypes>(Args)...));
	}

	template<typename... ArgTypes>
	inline void Prompt(std::format_string<ArgTypes...> Format, ArgTypes&&... Args)
	{
		Write(ELevel::Prompt, std::format(Format, std::forward<ArgTypes>(Args)...));
	}
}
