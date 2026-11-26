#include <gtest/gtest.h>

#include "expect_file.hpp"
#include "il_test_files.hpp"
#include "hxls_compiler.hpp"
#include "il/assembly_loader.hpp"
#include "il/il_code_blob.hpp"
#include "logging/compiler_output.hpp"
#include "lang/operator.hpp"

namespace
{
	std::string NormalizeIL(const std::string& il)
	{
		std::istringstream input(il);
		std::string result;
		std::string line;
		while (std::getline(input, line))
		{
			auto last = line.find_last_not_of(" \t\r");
			if (last == std::string::npos) continue;

			result.append(line, 0, last + 1);
			result.push_back('\n');
		}
		return result;
	}

	void NameDecodedOperators(Backend::ILCodeBlob& code)
	{
		auto& metadata = code.GetMetadata();
		for (auto call : metadata.functions)
		{
			auto op = Backend::dyn_cast<Backend::OperatorLayout>(call->func);
			if (!op || !op->GetName().empty()) continue;

			// Operator records store the operator enum without the display name.
			auto operation = op->GetOperator();
			auto name = operation == Operator_Cast ? "operator cast" : "operator " + ToString(operation);
			op->SetName(metadata.allocator.CopyString(name));
		}
	}

	TEST(ILLoweringTest, EmitsFieldAddressLoadsAndStores)
	{
		auto path = fs::path(HXSL_TEST_FIXTURE_DIR) / "il_optimization_tests" / "member_access.txt";
		ILTestFiles files;
		ASSERT_TRUE(files.created) << files.directory;

		std::ostringstream trace;
		std::ostringstream diagnostics;
		ScopedCompilerOutput output(trace, diagnostics);
		OptionCollection options;
		options.Set<Backend::OptimizerDisable>(true);
		Compiler compiler(options);
		compiler.SetEntryPoint("main");
		ASSERT_TRUE(compiler.Compile({ path.string() }, (files.directory / "output.hlib").string()))
			<< diagnostics.str();

		auto listing = trace.str();
		EXPECT_NE(listing.find(" = offs %var0_1: Value*, Value::field"), std::string::npos);
		EXPECT_NE(listing.find("    sta %tmp0_1: int*, %var0_0: int"), std::string::npos);
		EXPECT_NE(listing.find(" = lda %tmp0_3: int*"), std::string::npos);
	}

	struct LoweringFixture
	{
		const char* testName;
		const char* name;
		Backend::ILOpCode opcode;
	};

	void CheckLoweringFixture(const LoweringFixture& fixture)
	{
		auto path = fs::path(HXSL_TEST_FIXTURE_DIR) / "il_optimization_tests" / fixture.name;
		ILTestFiles files;
		ASSERT_TRUE(files.created) << files.directory;
		auto assemblyPath = (files.directory / "output.hlib").string();

		std::ostringstream trace;
		std::ostringstream diagnostics;
		ScopedCompilerOutput output(trace, diagnostics);
		OptionCollection options;
		options.Set<Backend::OptimizerDisable>(true);
		Compiler compiler(options);
		compiler.SetEntryPoint("main");
		ASSERT_TRUE(compiler.Compile({ path.string() }, assemblyPath)) << diagnostics.str();

		AssemblyLoadContext context;
		auto assembly = context.LoadFromFile(assemblyPath);
		ASSERT_NE(assembly, nullptr);
		auto entry = assembly->GetEntryPoint();
		ASSERT_NE(entry, nullptr);
		auto code = entry->GetCodeBlob();
		ASSERT_NE(code, nullptr);

		bool found = false;
		for (const auto& instruction : code->GetInstructions())
		{
			if (!instruction.IsOp(fixture.opcode)) continue;
			found = true;
			if (fixture.opcode == Backend::OpCode_OffsetAddress)
			{
				auto* access = Backend::dyn_cast<Backend::FieldAccess>(instruction.GetOperands()[1]);
				ASSERT_NE(access, nullptr);
				ASSERT_NE(access->field.typeId, nullptr);
				EXPECT_EQ(code->GetMetadata().GetTypeName(access->field.typeId).str(), "Value");
				EXPECT_EQ(code->GetMetadata().GetFieldName(access->field).str(), "field");
				continue;
			}
			break;
		}
		EXPECT_TRUE(found) << path;
	}

	class ILLoweringDeathTest : public ::testing::TestWithParam<LoweringFixture>
	{
	};

	TEST_P(ILLoweringDeathTest, CompilesAndReloads)
	{
		SCOPED_TRACE(GetParam().name);
		ASSERT_EXIT(
			{
				CheckLoweringFixture(GetParam());
				std::exit(::testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
			},
			::testing::ExitedWithCode(EXIT_SUCCESS), "");
	}

	std::string GetLoweringFixtureName(const ::testing::TestParamInfo<LoweringFixture>& info)
	{
		return info.param.testName;
	}

	INSTANTIATE_TEST_SUITE_P
	(
		LoweringNodes,
		ILLoweringDeathTest,
		::testing::Values(
			LoweringFixture{ "MemberAccess", "member_access.txt", Backend::OpCode_OffsetAddress },
			LoweringFixture{ "Swizzle", "swizzle.txt", Backend::OpCode_VecSwizzle },
			LoweringFixture{ "Indexer", "indexer.txt", Backend::OpCode_Load },
			LoweringFixture{ "InitializerList", "initializer_list.txt", Backend::OpCode_Store },
			LoweringFixture{ "Constructor", "constructor.txt", Backend::OpCode_Call }
		),
		GetLoweringFixtureName
	);

	struct ILFixture
	{
		const char* name;
		bool optimize;
	};

	class ILOptimizationTest : public ::testing::TestWithParam<ILFixture>
	{
	};

	TEST_P(ILOptimizationTest, EmitsExpectedIL)
	{
		auto path = fs::path(HXSL_TEST_FIXTURE_DIR) / "il_optimization_tests" / GetParam().name;
		auto fixture = ParseTestFile(path.string());
		ASSERT_FALSE(fixture.content.empty()) << path;

		ILTestFiles files;
		ASSERT_TRUE(files.created) << files.directory;
		const auto& directory = files.directory;
		auto sourcePath = (directory / "input.txt").string();
		auto assemblyPath = (directory / "output.hlib").string();

		for (const auto& test : fixture.content)
		{
			SCOPED_TRACE(test.input);
			ASSERT_FALSE(test.input.empty());
			ASSERT_FALSE(test.expected.empty()) << "Missing #il expectation in " << path;
			{
				std::ofstream source(sourcePath);
				ASSERT_TRUE(source << test.input);
			}

			std::ostringstream trace;
			std::ostringstream diagnostics;
			ScopedCompilerOutput output(trace, diagnostics);
			OptionCollection options;
			options.Set<Backend::OptimizerDisable>(!GetParam().optimize);
			Compiler compiler(options);
			compiler.SetEntryPoint("main");
			ASSERT_TRUE(compiler.Compile({ sourcePath }, assemblyPath)) << diagnostics.str();

			AssemblyLoadContext context;
			auto assembly = context.LoadFromFile(assemblyPath);
			ASSERT_NE(assembly, nullptr);
			auto entryPoint = assembly->GetEntryPoint();
			ASSERT_NE(entryPoint, nullptr);
			auto code = entryPoint->GetCodeBlob();
			ASSERT_NE(code, nullptr);

			NameDecodedOperators(*code);
			std::ostringstream listing;
			code->Print(listing);
			EXPECT_EQ(NormalizeIL(listing.str()), NormalizeIL(test.expected));
		}
	}

	INSTANTIATE_TEST_SUITE_P
	(
		OptimizationPasses,
		ILOptimizationTest,
		::testing::Values(
			ILFixture{ "unoptimized_arithmetic.txt", false },
			ILFixture{ "unoptimized_statements.txt", false },
			ILFixture{ "unoptimized_custom_operators.txt", false },
			ILFixture{ "rpo_merger.txt", true },
			ILFixture{ "constant_folding.txt", true },
			ILFixture{ "dead_code_elimination.txt", true },
			ILFixture{ "algebraic_simplification.txt", true }
		)
	);
}
