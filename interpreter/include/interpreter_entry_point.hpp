#pragma once

#include <charconv>
#include <il/assembly.hpp>
#include "il_interpreter.hpp"

namespace HXSL::Backend
{
	inline Number ParseArgument(std::string_view text)
	{
		if (text == "true") return Number(true);
		if (text == "false") return Number(false);

		auto* end = text.data() + text.size();
		int64_t integer;
		auto signedResult = std::from_chars(text.data(), end, integer);
		if (signedResult.ec == std::errc{} && signedResult.ptr == end) return Number(integer);

		uint64_t unsignedInteger;
		auto unsignedResult = std::from_chars(text.data(), end, unsignedInteger);
		if (unsignedResult.ec == std::errc{} && unsignedResult.ptr == end) return Number(unsignedInteger);

		double real;
		auto realResult = std::from_chars(text.data(), end, real);
		if (realResult.ec == std::errc{} && realResult.ptr == end) return Number(real);

		throw std::invalid_argument("Invalid scalar argument: " + std::string(text));
	}

	inline Number ExecuteEntryPoint(Assembly& assembly, const std::vector<std::string_view>& input,
		InterpretationLimits* limits = nullptr)
	{
		auto* entryPoint = assembly.GetEntryPoint();
		if (!entryPoint)
		{
			throw std::invalid_argument("Assembly has no entry point.");
		}
		if (!entryPoint->GetCodeBlob())
		{
			throw std::invalid_argument("Assembly entry point has no executable IL.");
		}

		std::vector<Number> arguments;
		arguments.reserve(input.size());
		for (auto argument : input)
		{
			arguments.push_back(ParseArgument(argument));
		}
		if (entryPoint->GetParameters().size() != arguments.size())
		{
			throw std::invalid_argument("Argument count does not match the assembly entry point.");
		}

		ILInterpreter interpreter;
		return interpreter.Execute(entryPoint->GetCodeBlob(), arguments, limits);
	}
}
