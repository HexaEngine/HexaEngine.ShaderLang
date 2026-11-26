#include <gtest/gtest.h>

#include "expect_file.hpp"
#include "hxls_compiler.hpp"
#include "il/assembly_loader.hpp"
#include "il_test_files.hpp"
#include "interpreter_entry_point.hpp"
#include "logging/compiler_output.hpp"

namespace
{
	void CheckInterpreterFixture(const char* name)
	{
		auto path = fs::path(HXSL_TEST_FIXTURE_DIR) / "interpreter_tests" / name;
		auto fixture = ParseTestFile(path.string());
		ASSERT_FALSE(fixture.content.empty()) << path;

		ILTestFiles files;
		ASSERT_TRUE(files.created) << files.directory;
		auto sourcePath = (files.directory / "input.txt").string();
		auto assemblyPath = (files.directory / "output.hlib").string();

		for (const auto& test : fixture.content)
		{
			ASSERT_FALSE(test.runs.empty()) << "Missing #run expectation in " << path;
			{
				std::ofstream source(sourcePath);
				ASSERT_TRUE(source << test.input);
			}

			std::ostringstream trace;
			std::ostringstream diagnostics;
			ScopedCompilerOutput output(trace, diagnostics);
			OptionCollection options;
			options.Set<Backend::InlinerInlineExtern>(false);
			Compiler compiler(options);
			compiler.SetEntryPoint("main");
			ASSERT_TRUE(compiler.Compile({ sourcePath }, assemblyPath)) << diagnostics.str();

			AssemblyLoadContext context;
			auto assembly = context.LoadFromFile(assemblyPath);
			ASSERT_NE(assembly, nullptr);
			for (const auto& run : test.runs)
			{
				SCOPED_TRACE(run);
				std::istringstream row(run);
				std::string argument;
				std::string expected;
				ASSERT_TRUE(row >> argument >> expected);
				Backend::InterpretationLimits limits{ 10000, 128 };
				auto result = Backend::ExecuteEntryPoint(*assembly, { argument }, &limits);
				EXPECT_EQ(result.ToString(), expected);
			}
		}
	}

	TEST(InterpreterTest, ExecutesBothBranches)
	{
		CheckInterpreterFixture("branch.txt");
	}

	TEST(InterpreterTest, ExecutesRecursiveShaderCall)
	{
		CheckInterpreterFixture("call.txt");
	}

	TEST(InterpreterTest, ExecutesSwitchAndUpdates)
	{
		CheckInterpreterFixture("switch_and_updates.txt");
	}

	TEST(InterpreterDeathTest, ExecutesSwitchInsideLoop)
	{
		ASSERT_EXIT(
			{
				CheckInterpreterFixture("switch_loop.txt");
				std::exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
			},
			::testing::ExitedWithCode(EXIT_SUCCESS), "");
	}
}
