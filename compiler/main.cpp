#include "hxls_compiler.hpp"
#include "logging/compiler_output.hpp"
#include <charconv>
#include <cmath>

namespace
{
	using HXSL::OptionCollection;
	using HXSL::Backend::CompilerOptionRegistry;
	using HXSL::Backend::OptionType;

	template<typename Descriptor>
	void SetOption(OptionCollection& options, std::string_view text)
	{
		using Type = HXSL::Backend::OptionTypeT<Descriptor::Type>;
		using ValueType = typename Type::T;
		ValueType parsed{};
		bool valid;
		if constexpr (Descriptor::Type == OptionType::Bool)
		{
			valid = text == "true" || text == "false";
			parsed = text == "true";
		}
		else if constexpr (Descriptor::Type == OptionType::String)
		{
			// The value is the null-terminated suffix of an argv string.
			valid = true;
			parsed = text.data();
		}
		else
		{
			static_assert(std::is_arithmetic_v<ValueType>, "This option type cannot be set from the command line.");
			auto end = text.data() + text.size();
			auto result = std::from_chars(text.data(), end, parsed);
			valid = result.ec == std::errc{} && result.ptr == end;
			if constexpr (std::is_floating_point_v<ValueType>)
			{
				valid = valid && std::isfinite(parsed);
			}
		}

		if (!valid)
		{
			auto message = "Invalid value '" + std::string(text) + "' for compiler option " + Descriptor::Key.str();
			if constexpr (Descriptor::Type == OptionType::Bool) message += ". Expected true or false.";
			throw std::invalid_argument(message);
		}

		HXSL::Backend::OptionValue value{};
		value.type = Descriptor::Type;
		Type::WriteValue(value, parsed);
		options.Set(Descriptor::Key, value);
	}

	template<OptionType type>
	constexpr std::string_view OptionValueName()
	{
		using Value = HXSL::Backend::OptionTypeT_t<type>;
		if constexpr (type == OptionType::Bool) return "true|false";
		if constexpr (type == OptionType::String) return "text";
		if constexpr (std::is_floating_point_v<Value>) return "number";
		return "integer";
	}

	struct CommandLine
	{
		std::vector<std::string> sources;
		std::vector<HXSL::AssemblyReference> references;
		std::string output;
		std::string entryPoint;
		bool help = false;
	};

	void PrintUsage(std::ostream& output)
	{
		output << "Usage: HXSLCompiler -o <assembly> [options] <source>...\n"
			<< "  -o, --output <path>       Output assembly path\n"
			<< "  -r, --reference <path>    Reference assembly (repeatable)\n"
			<< "  -e, --entry-point <name>  Function to record as the assembly entry point\n"
			<< "      --option <key>=<value>     Set a compiler option (repeatable)\n"
			<< "  -h, --help               Show this help\n"
			<< "      --                   Treat remaining arguments as source paths\n";
		output << "\nCompiler options\n";
		CompilerOptionRegistry::ForEach([&]<typename Descriptor>()
		{
			output << "  " << Descriptor::Key.view() << "=<" << OptionValueName<Descriptor::Type>() << ">  "
				<< Descriptor::Description << '\n';
		});
	}

	CommandLine ParseCommandLine(int argc, char** argv, OptionCollection& options)
	{
		CommandLine command;
		bool sourceOnly = false;
		for (int i = 1; i < argc; ++i)
		{
			std::string_view argument = argv[i];
			if (sourceOnly || !argument.starts_with('-'))
			{
				command.sources.emplace_back(argument);
				continue;
			}

			auto readValue = [&]() -> std::string_view
			{
				if (i + 1 == argc || std::string_view(argv[i + 1]).empty() ||
					std::string_view(argv[i + 1]).starts_with('-'))
				{
					throw std::invalid_argument("Missing value for " + std::string(argument));
				}
				return argv[++i];
			};

			if (argument == "--")
			{
				sourceOnly = true;
			}
			else if (argument == "-h" || argument == "--help")
			{
				command.help = true;
				return command;
			}
			else if (argument == "-o" || argument == "--output")
			{
				if (!command.output.empty()) throw std::invalid_argument("Output path was specified more than once.");
				command.output = readValue();
			}
			else if (argument == "-r" || argument == "--reference")
			{
				command.references.emplace_back(std::string(readValue()));
			}
			else if (argument == "-e" || argument == "--entry-point")
			{
				if (!command.entryPoint.empty()) throw std::invalid_argument("Entry point was specified more than once.");
				command.entryPoint = readValue();
			}
			else if (argument == "--option")
			{
				auto option = readValue();
				auto separator = option.find('=');
				if (separator == std::string_view::npos || separator == 0)
				{
					throw std::invalid_argument("Expected a compiler option in key=value form.");
				}
				auto key = option.substr(0, separator);
				bool found = CompilerOptionRegistry::Visit(key, [&]<typename Descriptor>()
				{
					SetOption<Descriptor>(options, option.substr(separator + 1));
				});
				if (!found)
				{
					throw std::invalid_argument("Unknown compiler option: " + std::string(key));
				}
			}
			else
			{
				throw std::invalid_argument("Unknown option: " + std::string(argument));
			}
		}

		if (command.sources.empty()) throw std::invalid_argument("At least one source file is required.");
		if (command.output.empty()) throw std::invalid_argument("An output path is required.");
		return command;
	}
}

int main(int argc, char** argv)
{
	auto& standardOutput = std::cout;
	CommandLine command;
	HXSL::OptionCollection options;
	try
	{
		command = ParseCommandLine(argc, argv, options);
	}
	catch (const std::invalid_argument& error)
	{
		std::cerr << error.what() << '\n';
		PrintUsage(std::cerr);
		return 2;
	}

	if (command.help)
	{
		PrintUsage(standardOutput);
		return 0;
	}

	try
	{
		HXSL::ScopedCompilerOutput compilerOutput(standardOutput, std::cerr);
		HXSL::SetLocale("en_US");
		HXSL::Compiler compiler(options);
		compiler.SetEntryPoint(std::move(command.entryPoint));
		return compiler.Compile(command.sources, command.output, command.references) ? 0 : 1;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
