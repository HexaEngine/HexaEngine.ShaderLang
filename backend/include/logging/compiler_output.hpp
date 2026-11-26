#pragma once

#include <iosfwd>

namespace HXSL
{
	// Routes compiler output for the current thread without redirecting process streams.
	class ScopedCompilerOutput
	{
		static thread_local std::ostream* traceStream;
		static thread_local std::ostream* diagnosticStream;
		std::ostream* previousTrace;
		std::ostream* previousDiagnostics;

	public:
		ScopedCompilerOutput(std::ostream& trace, std::ostream& diagnostics);
		~ScopedCompilerOutput();

		ScopedCompilerOutput(const ScopedCompilerOutput&) = delete;
		ScopedCompilerOutput& operator=(const ScopedCompilerOutput&) = delete;

		static std::ostream& Trace();
		static std::ostream& Diagnostics();
	};
}
