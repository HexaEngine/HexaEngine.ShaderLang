#include "logging/compiler_output.hpp"

#include <iostream>
#include <utility>

namespace HXSL
{
	thread_local std::ostream* ScopedCompilerOutput::traceStream = nullptr;
	thread_local std::ostream* ScopedCompilerOutput::diagnosticStream = nullptr;

	ScopedCompilerOutput::ScopedCompilerOutput(std::ostream& trace, std::ostream& diagnostics)
		: previousTrace(std::exchange(traceStream, &trace)),
		previousDiagnostics(std::exchange(diagnosticStream, &diagnostics))
	{
	}

	ScopedCompilerOutput::~ScopedCompilerOutput()
	{
		traceStream = previousTrace;
		diagnosticStream = previousDiagnostics;
	}

	std::ostream& ScopedCompilerOutput::Trace()
	{
		// An unbound stream discards traces when the caller has not requested them.
		thread_local std::ostream discarded(nullptr);
		return traceStream ? *traceStream : discarded;
	}

	std::ostream& ScopedCompilerOutput::Diagnostics()
	{
		return diagnosticStream ? *diagnosticStream : std::cerr;
	}
}
