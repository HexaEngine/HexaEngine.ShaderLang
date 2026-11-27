#include <gtest/gtest.h>

#include "expect_file.hpp"
#include "hxls_compiler.hpp"
#include "il/assembly_loader.hpp"
#include "il_test_files.hpp"
#include "interpreter_entry_point.hpp"
#include "logging/compiler_output.hpp"

namespace
{
	void CheckInterpreterFixture(const char* name, bool optimize)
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
			options.Set<Backend::OptimizerDisable>(!optimize);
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
				std::vector<std::string> tokens{ std::istream_iterator<std::string>(row), {} };
				ASSERT_FALSE(tokens.empty());
				std::vector<std::string_view> arguments(tokens.begin(), tokens.end() - 1);
				Backend::InterpretationLimits limits{ 10000, 128 };
				auto result = Backend::ExecuteEntryPoint(*assembly, arguments, &limits);
				EXPECT_EQ(result.ToString(), tokens.back());
			}
		}
	}

	class InterpreterTest : public ::testing::TestWithParam<bool>
	{
	};

	TEST_P(InterpreterTest, ExecutesBothBranches)
	{
		CheckInterpreterFixture("branch.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesRecursiveShaderCall)
	{
		CheckInterpreterFixture("call.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesSwitchAndUpdates)
	{
		CheckInterpreterFixture("switch_and_updates.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesInlinedMixedReturns)
	{
		CheckInterpreterFixture("mixed_returns.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesConditionalsAndNestedBlocks)
	{
		CheckInterpreterFixture("conditionals.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesWhileAndDoWhile)
	{
		CheckInterpreterFixture("loops.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesEnergySimulationLoop)
	{
		CheckInterpreterFixture("energy_simulation.txt", GetParam());
	}

	TEST_P(InterpreterTest, ExecutesScalarExpressions)
	{
		CheckInterpreterFixture("scalar_expressions.txt", GetParam());
	}

	TEST(LoweringTest, ExecutesUnoptimizedTernary)
	{
		CheckInterpreterFixture("ternary.txt", false);
	}

	TEST(InlinerTest, ExecutesInlinedLoop)
	{
		CheckInterpreterFixture("inlined_loop.txt", true);
	}

	TEST(CustomOperatorTest, ExecutesInlinedCustomOperators)
	{
		CheckInterpreterFixture("custom_operators.txt", true);
	}

	TEST(CustomOperatorTest, ExecutesCustomCast)
	{
		CheckInterpreterFixture("custom_cast.txt", true);
	}

	class InterpreterDeathTest : public ::testing::TestWithParam<bool>
	{
	};

	TEST_P(InterpreterDeathTest, ExecutesSwitchInsideLoop)
	{
		ASSERT_EXIT(
			{
				CheckInterpreterFixture("switch_loop.txt", GetParam());
				std::exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
			},
			::testing::ExitedWithCode(EXIT_SUCCESS), "");
	}
	TEST(InterpreterLoweringDeathTest, ExecutesOptimizedTernary)
	{
		ASSERT_EXIT(
			{
				CheckInterpreterFixture("ternary.txt", true);
				std::exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
			},
			::testing::ExitedWithCode(EXIT_SUCCESS), "");
	}

	TEST_P(InterpreterDeathTest, ExecutesVoidCall)
	{
		ASSERT_EXIT(
			{
				CheckInterpreterFixture("void_call.txt", GetParam());
				std::exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
			},
			::testing::ExitedWithCode(EXIT_SUCCESS), "");
	}

	INSTANTIATE_TEST_SUITE_P(OptimizationModes, InterpreterTest, ::testing::Values(false, true));
	INSTANTIATE_TEST_SUITE_P(OptimizationModes, InterpreterDeathTest, ::testing::Values(false, true));

}
