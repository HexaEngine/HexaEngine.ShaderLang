#include <charconv>
#include <il/assembly_loader.hpp>
#include "il_interpreter.hpp"

using namespace HXSL;
using namespace HXSL::Backend;

static Number ParseArgument(std::string_view text)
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

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::cerr << "Usage: HXSLInterpreter <assembly> [scalar arguments...]\n";
		return 1;
	}

	try
	{
		SetLocale("en_US");
		AssemblyLoadContext loadContext;
		auto* assembly = loadContext.LoadFromFile(argv[1]);
		auto* entryPoint = assembly->GetEntryPoint();
		if (!entryPoint)
		{
			throw std::invalid_argument("Assembly has no entry point.");
		}
		if (!entryPoint->GetCodeBlob())
		{
			throw std::invalid_argument("Assembly entry point has no executable IL.");
		}

		std::vector<Number> arguments;
		for (int i = 2; i < argc; ++i)
		{
			arguments.push_back(ParseArgument(argv[i]));
		}
		if (entryPoint->GetParameters().size() != arguments.size())
		{
			throw std::invalid_argument("Argument count does not match the assembly entry point.");
		}

		ILInterpreter interpreter;
		auto result = interpreter.Execute(entryPoint->GetCodeBlob(), arguments);
		if (result.Kind != NumberType_Unknown)
		{
			std::cout << result.ToString() << '\n';
		}
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
