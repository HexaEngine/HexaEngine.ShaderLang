#ifndef COMMON_HPP
#define COMMON_HPP

#include <gtest/gtest.h>
#include "parsers/parser.hpp"
#include "parsers/hybrid_expr_parser.hpp"
#include "pch/ast_analyzers.hpp"
#include "expect_file.hpp"

using namespace HXSL;

class ASTValidatorVisitor : ASTVisitor<EmptyDeferralContext>
{
	std::ostringstream debugOutput;

	TraversalBehavior Visit(ASTNode*& node, size_t depth, bool deferred, EmptyDeferralContext& context) override
	{
		std::string indentation(depth * 2, ' ');
		auto& span = node->GetSpan();
		debugOutput << indentation << node->DebugName() << " (Line: " << span.line << " Column: " << span.column << ")" << std::endl;
		return TraversalBehavior_Keep;
	}

	static std::vector<std::string> GetLines(std::string input)
	{
		std::vector<std::string> lines;
		std::string line;
		std::istringstream stream(input);

		while (std::getline(stream, line))
		{
			lines.push_back(line);
		}

		return lines;
	}

public:
	ASTValidatorVisitor()
	{
	}

	void Validate(ILogger* log, ASTNode* actualAst, const ExpectFileSubContent& expected)
	{
		auto& expectedAst = expected.expected;
		debugOutput.clear();
		if (actualAst)
		{
			Traverse(actualAst);
		}
		auto actualAstStr = debugOutput.str();
		auto actualLines = GetLines(actualAstStr);
		auto expectedLines = GetLines(expectedAst);

		bool hadError = false;

		if (actualLines.size() != expectedLines.size())
		{
			EXPECT_EQ(actualLines.size(), expectedLines.size())
				<< "The number of nodes in the actual and expected ASTs don't match." << std::endl;
			hadError = true;
		}

		size_t size = std::min(actualLines.size(), expectedLines.size());

		for (size_t i = 0; i < size; ++i)
		{
			if (actualLines[i] != expectedLines[i])
			{
				hadError = true;
				EXPECT_EQ(actualLines[i], expectedLines[i])
					<< "Mismatch at node " << i + 1 << std::endl
					<< ": Expected Node: " << expectedLines[i] << std::endl
					<< "Actual Node: " << actualLines[i] << std::endl;
			}
		}

		auto& actualMessages = log->GetMessages();
		auto& expectedMessages = expected.expectedLogs;

		if (actualMessages.size() != expectedMessages.size())
		{
			EXPECT_EQ(actualMessages.size(), expectedMessages.size())
				<< "The number of messages the actual and expected don't match." << std::endl;
			hadError = true;
		}

		auto messageCount = std::min(actualMessages.size(), expectedMessages.size());

		for (size_t i = 0; i < messageCount; ++i)
		{
			auto& act = actualMessages[i];
			auto& exp = expectedMessages[i];
			if (act.Level != exp.Level || std::strcmp(act.Message, exp.Message) != 0)
			{
				hadError = true;
				EXPECT_EQ(act.Level, exp.Level)
					<< "Mismatch at message " << i + 1 << std::endl
					<< ": Expected message type: " << ToString(exp.Level) << std::endl
					<< "Actual message type: " << ToString(act.Level) << std::endl;

				EXPECT_STREQ(act.Message, exp.Message)
					<< "Mismatch at message " << i + 1 << std::endl
					<< ": Expected message: " << exp.Message << std::endl
					<< "Actual message: " << act.Message << std::endl;
			}
		}

		if (hadError)
		{
			std::string str;
			for (auto& msg : actualMessages)
			{
				str.append(msg.ToString());
				str.push_back('\n');
			}
			FAIL() << std::endl
				<< "Expected AST:" << std::endl
				<< expectedAst << std::endl
				<< "Actual AST:" << std::endl
				<< actualAstStr << std::endl
				<< "Messages:" << std::endl
				<< str << std::endl;
		}
	}
};

class ASTTestBase : public ::testing::TestWithParam<std::tuple<std::string, std::string>>
{
protected:
	virtual ASTNode* Parse(Parser& parser, TokenStream& stream) = 0;

	void Act()
	{
		auto expected = ParseTestFile(std::string(HXSL_TEST_FIXTURE_DIR) + "/" + std::get<0>(GetParam()));
		ASSERT_FALSE(expected.content.empty()) << std::get<0>(GetParam());
		Parser::InitializeSubSystems();

		for (auto& content : expected.content)
		{
			SCOPED_TRACE(content.input);
			ASTContext context;
			ASTContext::SetCurrentContext(&context);
			ILogger logger;
			auto input = MemoryStream::Create(reinterpret_cast<uint8_t*>(content.input.data()), content.input.size(), false);
			auto* source = context.GetSourceManager().AddSource(input, false);
			ASSERT_TRUE(source->PrepareInputStream());
			LexerContext lexer(context.GetIdentifierTable(), source, source->GetInputStream().get(), &logger, HXSLLexerConfig::Instance());
			TokenStream stream(&lexer);
			Parser parser(&logger, stream);
			stream.TryAdvance();

			auto* node = Parse(parser, stream);
			ASTValidatorVisitor validator;
			validator.Validate(&logger, node, content);
		}
	}
};

#endif
