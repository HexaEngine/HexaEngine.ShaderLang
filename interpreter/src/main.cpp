#include <il/assembly_loader.hpp>
#include "interpreter_entry_point.hpp"

using namespace HXSL;
using namespace HXSL::Backend;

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
		std::vector<std::string_view> arguments(argv + 2, argv + argc);
		auto result = ExecuteEntryPoint(*assembly, arguments);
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
