#include "logging/compiler_output.hpp"
#include "hxls_compiler.hpp"

#include <filesystem>
#include "compiler_context.hpp"

#include "ast_modules/ast_context.hpp"
#include "ast_modules/ast_validator.hpp"
#include "pch/localization.hpp"
#include "preprocessing/preprocessor.hpp"
#include "parsers/parser.hpp"
#include "semantics/semantic_analyzer.hpp"
#include "il/assembly_resolver.hpp"
#include "il/assembly_builder.hpp"
#include "il/assembly_writer.hpp"
#include "middleware/module_builder.hpp"
#include "il/control_flow_analyzer.hpp"
#include "il/il_code_blob.hpp"
#include "optimizers/il_optimizer.hpp"
#include "middleware/module_decompiler.hpp"
#include "ast_modules/debug_visitor.hpp"

namespace HXSL
{
	static StringSpan textSpanGetSpan(const TextSpan& span)
	{
		if (span.source == INVALID_SOURCE_ID) return {};
		auto& manger = ASTContext::GetCurrentContext()->GetSourceManager();
		auto source = manger.GetSource(span.source);
		return source->GetSpan(span.start, span.length);
	}

	static std::string textSpanGetStr(const TextSpan& span)
	{
		if (span.source == INVALID_SOURCE_ID) return {};
		auto& manger = ASTContext::GetCurrentContext()->GetSourceManager();
		auto source = manger.GetSource(span.source);
		return source->GetString(span.start, span.length);
	}

	static std::unique_ptr<Backend::Module> CompileFrontend(ILogger* logger, const std::vector<std::string>& files, const AssemblyCollection& references)
	{
		Parser::InitializeSubSystems();

		uptr<ASTContext> context = make_uptr<ASTContext>();
		ASTContext::SetCurrentContext(context.get());
		CompilationUnitBuilder builder = CompilationUnitBuilder(logger);
		for (auto& file : files)
		{
			auto fs = FileStream::OpenRead(file.c_str());

			if (!fs)
			{
				ScopedCompilerOutput::Diagnostics() << "Could not open source file: " << file << std::endl;
				return nullptr;
			}

			auto source = context->GetSourceManager().AddSource(fs, true);

			if (!source->PrepareInputStream())
			{
				ScopedCompilerOutput::Diagnostics() << "Could not read source file: " << file << std::endl;
				return nullptr;
			}

			Preprocessor preprocessor = Preprocessor(logger);
			preprocessor.Process(source);

			LexerContext lexerContext = LexerContext(context->GetIdentifierTable(), source, source->GetInputStream().get(), logger, HXSLLexerConfig::Instance());
			TokenStream tokenStream = TokenStream(&lexerContext);

			Parser parser = Parser(logger, tokenStream);

			parser.Parse(builder);
		}

		CompilationUnit* compilation = builder.Build();

#if HXSL_DEBUG
		ASTValidator validator = ASTValidator(logger); // this is just for debugging purposes to check if child parent relations are not broken.
		validator.Validate(compilation);
#endif

		SemanticAnalyzer::InitializeSubSystems();
		SemanticAnalyzer analyzer = SemanticAnalyzer(logger, compilation, references);
		analyzer.Analyze();

		if (logger->HasErrors())
		{
			return nullptr;
		}

		ModuleBuilder conv;
		for (auto& stub : analyzer.GetStubManager().GetAllStubs())
		{
			conv.AddExternModule(stub.get());
		}

		return conv.Convert(compilation);
	}

	bool Compiler::Compile(const std::vector<std::string>& files, const std::string& output, const ConstSpan<AssemblyReference>& references)
	{
		auto context = CompilerContext::Create();
		AssemblyResolver& resolver = context->GetResolver();
		for (const auto& reference : references)
		{
			auto directory = std::filesystem::path(reference.name).parent_path();
			if (!directory.empty()) resolver.AddSearchPath(directory.string());
		}
		for (const auto& reference : references)
		{
			if (!resolver.Resolve(reference))
			{
				ScopedCompilerOutput::Diagnostics() << "Could not resolve reference: " << reference.name << std::endl;
				return false;
			}
		}
		auto& loadContext = context->GetAssemblyLoadContext();
		auto collection = loadContext.BuildCollection();
		return CompileCore(files, output, collection);
	}

	bool Compiler::Compile(const std::vector<std::string>& files, const std::string& output, const AssemblyCollection& references)
	{
		auto context = CompilerContext::Create();
		return CompileCore(files, output, references);
	}

	bool Compiler::CompileCore(const std::vector<std::string>& files, const std::string& output, const AssemblyCollection& references)
	{
		TextSpan::textSpanGetSpan = textSpanGetSpan;
		TextSpan::textSpanGetStr = textSpanGetStr;
		DiagnosticCode::encodeDiagnosticCode = EncodeCodeId;
		DiagnosticCode::getMessageForCode = GetMessageForCode;
		DiagnosticCode::getStringForCode = GetStringForCode;

		std::unique_ptr<ILogger> logger = std::make_unique<ILogger>();

		auto module = CompileFrontend(logger.get(), files, references);
		if (!module)
		{
			return false;
		}

		auto pModule = module.get();
		Backend::FunctionLayout* entryPoint = nullptr;
		if (!entryPointName.empty())
		{
			for (auto* function : pModule->GetAllFunctions())
			{
				if (!Backend::isa<Backend::FunctionLayout>(function) || function->IsExtern() ||
					function->GetName().str() != entryPointName) continue;

				entryPoint = function;
				break;
			}
			if (!entryPoint)
			{
				ScopedCompilerOutput::Diagnostics() << "Entry point not found: " << entryPointName << std::endl;
				return false;
			}
		}

		AssemblyBuilder builder = AssemblyBuilder(output);
		builder.SetModule(std::move(module))
			.SetArchitecture(Architecture::Any)
			.SetLanguageId(LanguageIdentifier::HXSL_1_0)
			.SetEntryPoint(entryPoint);

		auto assembly = builder.Build();

		Backend::ControlFlowAnalyzer cfAnalyzer = Backend::ControlFlowAnalyzer(logger.get(), pModule);
		cfAnalyzer.Analyze();

		if (options.Get<Backend::OptimizerDisable>())
		{
			for (auto function : pModule->GetAllFunctions())
			{
				auto context = function->GetContext();
				if (context->empty() || context->IsExtern()) continue;

				auto code = pModule->GetAllocator().Alloc<Backend::ILCodeBlob>();
				code->FromContext(context);
				function->SetCodeBlob(code);
			}
		}
		else
		{
			Backend::ILOptimizer optimizer = Backend::ILOptimizer(logger.get(), pModule, options);
			optimizer.Optimize();
		}

		if (!logger->HasErrors())
		{
			if (entryPoint && !entryPoint->GetCodeBlob())
			{
				ScopedCompilerOutput::Diagnostics() << "Entry point has no executable IL: " << entryPointName << std::endl;
				return false;
			}

			auto outputStream = FileStream::OpenCreate(output.c_str());
			if (outputStream == nullptr)
			{
				ScopedCompilerOutput::Diagnostics() << "Could not open output file: " << output << std::endl;
				return false;
			}

			AssemblyWriter writer = { outputStream };
			writer.Write(assembly.get());
			return true;
		}
		return false;
	}

	void Compiler::SetIncludeHandler(IncludeOpen includeOpen, IncludeClose includeClose)
	{
		includeOpen_ = includeOpen;
		includeClose_ = includeClose;
	}
}
