#include <cstdlib>
#include <fstream>
#include <gtest/gtest.h>

#include "il_test_files.hpp"

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace
{
	std::string QuotePath(const std::string& path)
	{
#ifdef _WIN32
		return "\"" + path + "\"";
#else
		std::string quoted = "'";
		for (auto ch : path)
		{
			if (ch == '\'') quoted += "'\\''";
			else quoted.push_back(ch);
		}
		return quoted + "'";
#endif
	}

	void CheckCompilerCommand(const char* arguments, int expectedStatus, const char* expectedOutput)
	{
		ILTestFiles files;
		ASSERT_TRUE(files.created) << files.directory;
		auto outputPath = (files.directory / "cli.txt").string();

		auto command = QuotePath(HXSL_TEST_COMPILER) + " " + arguments + " > " + QuotePath(outputPath) + " 2>&1";
#ifdef _WIN32
		command = "\"" + command + "\"";
#endif
		auto status = std::system(command.c_str());
#ifndef _WIN32
		ASSERT_NE(status, -1);
		ASSERT_TRUE(WIFEXITED(status));
		status = WEXITSTATUS(status);
#endif

		std::ifstream output(outputPath);
		ASSERT_TRUE(output.is_open());
		std::string text{ std::istreambuf_iterator<char>(output), {} };
		EXPECT_EQ(status, expectedStatus) << text;
		EXPECT_NE(text.find(expectedOutput), std::string::npos) << text;
	}

	TEST(CompilerCliTest, ListsTypeOfRegisteredOption)
	{
		CheckCompilerCommand("--help", 0, "Inliner.InlineExtern=<true|false>");
	}

	TEST(CompilerCliTest, ListsOptimizationSwitch)
	{
		CheckCompilerCommand("--option Optimizer.Disable=true --help", 0, "Optimizer.Disable=<true|false>");
	}

	TEST(CompilerCliTest, RejectsUnknownOption)
	{
		CheckCompilerCommand("--option Inliner.InlineExtren=true", 2, "Unknown compiler option");
	}

	TEST(CompilerCliTest, RejectsInvalidOptionValue)
	{
		CheckCompilerCommand("--option Inliner.InlineExtern=maybe", 2, "Invalid value");
	}
}
