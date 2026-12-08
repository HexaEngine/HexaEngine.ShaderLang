#include "hxls_compiler.hpp"

#include "il/assembly_loader.hpp"
#include <core/module_reader.hpp>
#include <il/il_code_blob.hpp>
#include <logging/compiler_output.hpp>
#include <interpreter_entry_point.hpp>

#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#include <misc/cpp/imgui_stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <GLFW/glfw3.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <sstream>

namespace
{
	namespace fs = std::filesystem;

	struct CompileRequest
	{
		std::string sources;
		std::string references;
		std::string output = "shader.hlib";
		std::string entryPoint;
		bool inlineExtern = false;
		bool disableOptimizer = false;
	};

	struct Report
	{
		std::string text;
		std::vector<size_t> lines;
		std::string query;
		std::vector<int> matches;
		size_t match = 0;
		bool revealMatch = false;

		void Assign(std::string value)
		{
			text = std::move(value);
			lines.clear();
			if (text.empty()) return;

			lines.push_back(0);
			for (size_t i = 0; i + 1 < text.size(); ++i)
			{
				if (text[i] == '\n') lines.push_back(i + 1);
			}
		}

		std::string_view Line(size_t index) const
		{
			const auto begin = lines[index];
			const auto end = index + 1 < lines.size() ? lines[index + 1] : text.size();
			auto line = std::string_view(text).substr(begin, end - begin);
			while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.remove_suffix(1);
			return line;
		}

		void FindMatches()
		{
			matches.clear();
			match = 0;
			revealMatch = false;
			if (query.empty()) return;
			for (size_t i = 0; i < lines.size(); ++i)
			{
				if (Line(i).find(query) != std::string_view::npos) matches.push_back(static_cast<int>(i));
			}
			revealMatch = !matches.empty();
		}
	};

	struct CompiledAssembly
	{
		fs::path path;
		std::string entryPoint;
		std::vector<HXSL::AssemblyReference> references;

		HXSL::Assembly& Load(HXSL::AssemblyLoadContext& context) const
		{
			context.GetResolver().AddSearchPath(path.parent_path().string());
			for (const auto& reference : references)
			{
				context.GetResolver().AddSearchPath(fs::path(reference.name).parent_path().string());
			}
			return *context.LoadFromFile(path.string());
		}
	};

	struct CompileResult
	{
		bool success = false;
		std::string summary;
		Report diagnostics;
		Report trace;
		Report il;
		CompiledAssembly assembly;
	};

	std::string Trim(std::string_view text)
	{
		const auto first = text.find_first_not_of(" \t\r\n");
		if (first == std::string_view::npos) return {};
		return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
	}

	std::vector<std::string> ReadPaths(const std::string& text)
	{
		std::istringstream input(text);
		std::vector<std::string> paths;
		for (std::string line; std::getline(input, line);)
		{
			auto path = Trim(line);
			if (!path.empty()) paths.push_back(std::move(path));
		}
		return paths;
	}

	std::string ReadSourceText(const fs::path& path)
	{
		std::ifstream input(path, std::ios::binary);
		if (!input) throw std::runtime_error("Could not open the source file.");
		std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
		if (text.find('\0') != std::string::npos) throw std::runtime_error("The source file contains binary data.");
		return text;
	}

	void ReplaceSourceText(const fs::path& path, const std::string& text)
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		fs::path staging;
		for (unsigned attempt = 0;; ++attempt)
		{
			staging = path.parent_path() / (".hxsl-save-" + std::to_string(stamp) + "-" + std::to_string(attempt));
			if (fs::create_directory(staging)) break;
		}

		const auto temporary = staging / "source";
		try
		{
			std::ofstream output(temporary, std::ios::binary);
			output.exceptions(std::ios::badbit | std::ios::failbit);
			output.write(text.data(), static_cast<std::streamsize>(text.size()));
			output.close();
			fs::permissions(temporary, fs::status(path).permissions());
			fs::rename(temporary, path);
		}
		catch (...)
		{
			std::error_code ignored;
			fs::remove(temporary, ignored);
			fs::remove(staging, ignored);
			throw;
		}
		std::error_code ignored;
		fs::remove(staging, ignored);
	}

	class SourceEditor
	{
		fs::path path;
		std::string original;
		std::string text;
		std::string error;
		unsigned documentId = 0;
		bool dirty = false;

	public:
		bool IsDirty() const { return dirty; }

		void Open(const fs::path& source)
		{
			try
			{
				auto resolved = fs::canonical(source);
				if (!fs::is_regular_file(resolved)) throw std::runtime_error("Choose a regular source file.");
				auto contents = ReadSourceText(resolved);
				path = std::move(resolved);
				original = contents;
				text = std::move(contents);
				dirty = false;
				error.clear();
				++documentId;
			}
			catch (const std::exception& exception)
			{
				error = exception.what();
			}
		}

		bool Save()
		{
			if (!dirty) return true;
			try
			{
				if (ReadSourceText(path) != original)
					throw std::runtime_error("The file changed on disk. Copy your edits before reloading it.");
				ReplaceSourceText(path, text);
				original = text;
				dirty = false;
				error.clear();
				return true;
			}
			catch (const std::exception& exception)
			{
				error = exception.what();
				return false;
			}
		}

		void Draw(const std::string& sources, bool compiling)
		{
			const auto filename = path.empty() ? std::string("Choose a source file") : path.filename().string();
			ImGui::BeginDisabled(dirty || compiling);
			ImGui::SetNextItemWidth(240);
			if (ImGui::BeginCombo("##EditorSource", filename.c_str()))
			{
				const auto paths = ReadPaths(sources);
				if (paths.empty()) ImGui::TextDisabled("Add a path under Source files.");
				for (size_t index = 0; index < paths.size(); ++index)
				{
					ImGui::PushID(static_cast<int>(index));
					if (ImGui::Selectable(paths[index].c_str())) Open(paths[index]);
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			if (!path.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				ImGui::SetTooltip("%s", path.string().c_str());
			ImGui::EndDisabled();

			ImGui::SameLine();
			ImGui::BeginDisabled(!dirty || compiling);
			if (ImGui::Button("Save") || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S)) Save();
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(path.empty() || compiling);
			if (ImGui::Button(dirty ? "Discard edits" : "Reload")) Open(path);
			ImGui::EndDisabled();
			if (dirty)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(1, 0.75f, 0.42f, 1), "Unsaved");
			}

			if (!error.empty())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.51f, 0.51f, 1));
				ImGui::TextWrapped("%s", error.c_str());
				ImGui::PopStyleColor();
			}

			if (path.empty())
			{
				ImGui::TextDisabled("Select a source file to edit.");
				return;
			}
			ImGui::PushID(static_cast<int>(documentId));
			const auto flags = ImGuiInputTextFlags_AllowTabInput |
				(compiling ? ImGuiInputTextFlags_ReadOnly : ImGuiInputTextFlags_None);
			if (ImGui::InputTextMultiline("##SourceCode", &text, ImGui::GetContentRegionAvail(), flags))
				dirty = text != original;
			ImGui::PopID();
		}
	};

	void ValidateInput(const fs::path& input, const fs::path& output, bool outputExists)
	{
		if (!fs::is_regular_file(input))
		{
			throw std::invalid_argument("Input file does not exist or is not a regular file: " + input.string());
		}
		if (outputExists && fs::equivalent(input, output))
		{
			throw std::invalid_argument("The output path identifies an input file: " + input.string());
		}
	}

	void ReadAssemblyIL(const CompiledAssembly& compiled, std::ostream& listing)
	{
		HXSL::AssemblyLoadContext context;
		auto& assembly = compiled.Load(context);
		auto* entryPoint = assembly.GetEntryPoint();
		auto* module = assembly.GetModule();
		auto& exports = module->GetExportTable();
		bool hasCode = false;
		for (size_t index = 0; index < exports.size(); ++index)
		{
			using HXSL::Backend::LayoutType;
			const auto type = exports[index].type;
			if (type != LayoutType::FunctionLayoutType && type != LayoutType::OperatorLayoutType &&
				type != LayoutType::ConstructorLayoutType) continue;

			auto* function = static_cast<HXSL::Backend::FunctionLayout*>(
				module->GetReader()->ReadSymbol(exports.IndexToId(index)));
			if (auto* code = function->GetCodeBlob())
			{
				hasCode = true;
				if (function == entryPoint) listing << "[entry point] ";
				listing << function->ToString() << '\n';
				code->Print(listing);
				listing << '\n';
			}
		}
		if (!hasCode) listing << "The assembly contains no executable IL.\n";
	}

	CompileResult Compile(const CompileRequest& request)
	{
		CompileResult result;
		result.summary = "Compilation failed";
		std::ostringstream diagnostics;
		std::ostringstream trace;
		HXSL::ScopedCompilerOutput compilerOutput(trace, diagnostics);
		try
		{
			auto sources = ReadPaths(request.sources);
			if (sources.empty()) throw std::invalid_argument("Enter at least one source file.");

			auto outputText = Trim(request.output);
			if (outputText.empty()) throw std::invalid_argument("Enter an output assembly path.");
			const auto output = fs::absolute(outputText);
			const bool outputExists = fs::exists(output);
			if (outputExists && !fs::is_regular_file(output))
			{
				throw std::invalid_argument("The output path must identify a regular file.");
			}

			for (const auto& source : sources) ValidateInput(source, output, outputExists);

			std::vector<HXSL::AssemblyReference> references;
			for (const auto& path : ReadPaths(request.references))
			{
				ValidateInput(path, output, outputExists);
				references.emplace_back(fs::absolute(path).string());
			}

			HXSL::SetLocale("en_US");
			HXSL::OptionCollection options;
			options.Set<HXSL::Backend::InlinerInlineExtern>(request.inlineExtern);
			options.Set<HXSL::Backend::OptimizerDisable>(request.disableOptimizer);
			HXSL::Compiler compiler(options);
			auto entryPoint = Trim(request.entryPoint);
			compiler.SetEntryPoint(entryPoint);
			result.success = compiler.Compile(sources, output.string(), references);

			if (result.success)
			{
				result.summary = "Generated " + output.string();
				result.assembly = { output, std::move(entryPoint), std::move(references) };
				std::ostringstream listing;
				try
				{
					ReadAssemblyIL(result.assembly, listing);
					result.il.Assign(std::move(listing).str());
				}
				catch (const std::exception& error)
				{
					result.summary = "Assembly generated, but IL inspection failed";
					diagnostics << "[Error] Could not inspect the generated assembly: " << error.what() << '\n';
				}
			}
		}
		catch (const std::exception& error)
		{
			diagnostics << "[Error] " << error.what() << '\n';
		}
		result.diagnostics.Assign(std::move(diagnostics).str());
		result.trace.Assign(std::move(trace).str());
		return result;
	}

	Report RunInterpreter(const CompiledAssembly& compiled, const std::string& input)
	{
		Report report;
		std::ostringstream trace;
		std::ostringstream diagnostics;
		HXSL::ScopedCompilerOutput output(trace, diagnostics);
		try
		{
			std::istringstream tokens(input);
			std::vector<std::string> arguments{ std::istream_iterator<std::string>(tokens), {} };
			std::vector<std::string_view> views(arguments.begin(), arguments.end());
			HXSL::AssemblyLoadContext context;
			auto& assembly = compiled.Load(context);
			HXSL::Backend::InterpretationLimits limits{ 1'000'000, 128 };
			const auto value = HXSL::Backend::ExecuteEntryPoint(assembly, views, &limits);
			diagnostics << "[Result] " << (value.Kind == HXSL::NumberType_Unknown
				? "No scalar value returned." : value.ToString()) << '\n';
		}
		catch (const std::exception& error)
		{
			diagnostics << "[Error] " << error.what() << '\n';
		}
		report.Assign(std::move(diagnostics).str());
		return report;
	}

	enum class ReportKind { Diagnostics, IL, Trace };

	ImVec4 LineColor(std::string_view line, ReportKind kind, bool match)
	{
		if (match) return ImVec4(1, 0.83f, 0.34f, 1);
		if (kind == ReportKind::Diagnostics)
		{
			if (line.starts_with("[Result]")) return ImVec4(0.55f, 0.90f, 0.71f, 1);
			if (line.starts_with("[Warn]")) return ImVec4(1, 0.75f, 0.42f, 1);
			if (line.starts_with("[Error]") || line.starts_with("[Critical]"))
				return ImVec4(1, 0.51f, 0.51f, 1);
			if (line.starts_with("[")) return ImVec4(0.64f, 0.75f, 0.88f, 1);
		}
		if (line.starts_with("[entry point]")) return ImVec4(0.55f, 0.90f, 0.71f, 1);
		if (line.starts_with("loc_") || line.starts_with("Node ") || line.starts_with("Pass:") ||
			(!line.empty() && line.back() == ':'))
			return ImVec4(0.54f, 0.79f, 1, 1);
		if (kind == ReportKind::IL && !line.empty() && line.front() != ' ' && line.front() != '{' && line.front() != '}')
			return ImVec4(0.75f, 0.66f, 1, 1);
		return ImGui::GetStyleColorVec4(ImGuiCol_Text);
	}

	void DrawReport(Report& report, ReportKind kind, const char* emptyMessage)
	{
		ImGui::BeginDisabled(report.text.empty());
		ImGui::SetNextItemWidth(170);
		if (ImGui::InputTextWithHint("##Find", "Find text", &report.query)) report.FindMatches();
		ImGui::SameLine();
		ImGui::BeginDisabled(report.matches.empty());
		if (ImGui::Button("Previous"))
		{
			report.match = (report.match + report.matches.size() - 1) % report.matches.size();
			report.revealMatch = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Next"))
		{
			report.match = (report.match + 1) % report.matches.size();
			report.revealMatch = true;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Copy all")) ImGui::SetClipboardText(report.text.c_str());
		ImGui::EndDisabled();
		if (!report.query.empty())
		{
			ImGui::SameLine();
			if (report.matches.empty()) ImGui::TextDisabled("No matches");
			else ImGui::TextDisabled("%zu / %zu", report.match + 1, report.matches.size());
		}

		if (ImGui::BeginChild("Report", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar))
		{
			if (report.lines.empty()) ImGui::TextDisabled("%s", emptyMessage);

			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(report.lines.size()), ImGui::GetTextLineHeightWithSpacing());
			const int currentMatch = report.matches.empty() ? -1 : report.matches[report.match];
			if (report.revealMatch) clipper.IncludeItemByIndex(currentMatch);
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
				{
					ImGui::TextDisabled("%5d", i + 1);
					ImGui::SameLine();
					auto line = report.Line(i);
					if (line.empty()) line = " ";
					ImGui::PushStyleColor(ImGuiCol_Text, LineColor(line, kind, i == currentMatch));
					ImGui::TextUnformatted(line.data(), line.data() + line.size());
					ImGui::PopStyleColor();
					if (i == currentMatch && report.revealMatch) ImGui::SetScrollHereY(0.5f);
				}
			}
			report.revealMatch = false;
		}
		ImGui::EndChild();
	}

	class Workbench
	{
		CompileRequest request;
		std::future<CompileResult> pending;
		std::future<Report> running;
		CompileResult result;
		Report interpreterOutput;
		std::string arguments;
		std::string_view selectedTab;
		SourceEditor editor;

	public:
		void AddSources(int count, const char** paths)
		{
			if (pending.valid()) return;
			for (int i = 0; i < count; ++i)
			{
				if (!request.sources.empty() && request.sources.back() != '\n') request.sources += '\n';
				request.sources += paths[i];
			}
		}

		void Draw(GLFWwindow* window)
		{
			using namespace std::chrono_literals;
			if (pending.valid() && pending.wait_for(0ms) == std::future_status::ready)
			{
				result = pending.get();
				selectedTab = result.success && !result.il.text.empty() ? "Assembly IL" : "Diagnostics";
			}
			if (running.valid() && running.wait_for(0ms) == std::future_status::ready)
				interpreterOutput = running.get();

			const auto* viewport = ImGui::GetMainViewport();
			ImGui::SetNextWindowPos(viewport->WorkPos);
			ImGui::SetNextWindowSize(viewport->WorkSize);
			ImGui::Begin("HXSL Compiler", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
				ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

			const float inputWidth = ImGui::GetContentRegionAvail().x * 0.34f;
			ImGui::BeginChild("Inputs", ImVec2(inputWidth, 0), ImGuiChildFlags_Borders);
			ImGui::BeginDisabled(pending.valid() || running.valid());
			ImGui::TextUnformatted("Source files");
			ImGui::TextDisabled("One path per line, or drop files into the window.");
			ImGui::InputTextMultiline("##Sources", &request.sources, ImVec2(-1, ImGui::GetTextLineHeightWithSpacing() * 5));
			ImGui::BeginDisabled(editor.IsDirty());
			if (ImGui::Button("Load bundled example"))
			{
				request.sources = HXSL_GUI_EXAMPLE;
				request.references.clear();
				request.entryPoint = "main";
				editor.Open(HXSL_GUI_EXAMPLE);
				selectedTab = "Source editor";
			}
			ImGui::EndDisabled();

			ImGui::Spacing();
			ImGui::TextUnformatted("Reference assemblies");
			ImGui::TextDisabled("Optional, one path per line");
			ImGui::InputTextMultiline("##References", &request.references, ImVec2(-1, ImGui::GetTextLineHeightWithSpacing() * 3));

			ImGui::Spacing();
			ImGui::TextUnformatted("Output assembly");
			ImGui::SetNextItemWidth(-1);
			ImGui::InputText("##Output", &request.output);

			ImGui::Spacing();
			ImGui::TextUnformatted("Entry point");
			ImGui::SetNextItemWidth(-1);
			ImGui::InputTextWithHint("##EntryPoint", "Optional", &request.entryPoint);
			ImGui::Checkbox("Inline external functions", &request.inlineExtern);
			ImGui::SetItemTooltip("%s", HXSL::Backend::InlinerInlineExtern::Description.data());
			ImGui::Checkbox("Disable optimizer", &request.disableOptimizer);
			ImGui::SetItemTooltip("%s", HXSL::Backend::OptimizerDisable::Description.data());

			ImGui::Spacing();
			ImGui::BeginDisabled(editor.IsDirty());
			if (ImGui::Button("Compile", ImVec2(-1, 0)))
			{
				try
				{
					pending = std::async(std::launch::async, Compile, request);
					result = {};
					interpreterOutput = {};
				}
				catch (const std::exception& error)
				{
					result = {};
					result.summary = "Could not start compilation";
					result.diagnostics.Assign(error.what());
					selectedTab = "Diagnostics";
				}
			}
			ImGui::EndDisabled();
			if (editor.IsDirty()) ImGui::TextDisabled("Save source edits before compiling.");
			ImGui::EndDisabled();
			ImGui::EndChild();

			ImGui::SameLine();
			ImGui::BeginChild("Results", ImVec2(0, 0), ImGuiChildFlags_Borders);
			ImGui::TextWrapped("%s", pending.valid() ? "Compiling..." :
				result.summary.empty() ? "Ready to compile" : result.summary.c_str());

			if (ImGui::BeginTabBar("Output"))
			{
				const auto editorFlags = selectedTab == "Source editor" ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
				const auto modifiedFlag = editor.IsDirty() ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
				if (ImGui::BeginTabItem("Source editor", nullptr, editorFlags | modifiedFlag))
				{
					editor.Draw(request.sources, pending.valid());
					ImGui::EndTabItem();
				}
				DrawTab("Diagnostics", result.diagnostics, ReportKind::Diagnostics, "No diagnostics.");
				DrawTab("Assembly IL", result.il, ReportKind::IL, "Compile successfully to inspect the generated assembly.");
				DrawTab("Compiler trace", result.trace, ReportKind::Trace, "No trace output. Debug builds include optimizer pass dumps.");
				if (ImGui::BeginTabItem("Interpreter"))
				{
					DrawInterpreter();
					ImGui::EndTabItem();
				}
				ImGui::EndTabBar();
			}
			selectedTab = {};
			ImGui::EndChild();
			DrawClosePrompt(window);
			ImGui::End();
		}

	private:
		void DrawInterpreter()
		{
			if (result.assembly.entryPoint.empty())
			{
				ImGui::TextDisabled("Compile an assembly with an entry point to run it here.");
				return;
			}

			ImGui::Text("Entry point: %s", result.assembly.entryPoint.c_str());
			ImGui::TextDisabled("Separate scalar arguments with spaces.");
			ImGui::BeginDisabled(running.valid());
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 64);
			const bool submitted = ImGui::InputTextWithHint("##Arguments", "e.g. 5 true 0.5", &arguments,
				ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine();
			if (ImGui::Button("Run") || submitted)
			{
				try
				{
					running = std::async(std::launch::async, RunInterpreter, result.assembly, arguments);
					interpreterOutput = {};
				}
				catch (const std::exception& error)
				{
					interpreterOutput.Assign(std::string("[Error] ") + error.what());
				}
			}
			ImGui::EndDisabled();
			DrawReport(interpreterOutput, ReportKind::Diagnostics,
				running.valid() ? "Running entry point..." : "Run the entry point to see its result.");
		}

		void DrawClosePrompt(GLFWwindow* window)
		{
			if (glfwWindowShouldClose(window) && editor.IsDirty())
			{
				glfwSetWindowShouldClose(window, GLFW_FALSE);
				ImGui::OpenPopup("Unsaved source");
			}
			if (ImGui::BeginPopupModal("Unsaved source", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
			{
				ImGui::TextUnformatted("Save your source edits before closing?");
				if (ImGui::Button("Save and close"))
				{
					if (editor.Save())
						glfwSetWindowShouldClose(window, GLFW_TRUE);
					else
						selectedTab = "Source editor";
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Discard and close"))
				{
					glfwSetWindowShouldClose(window, GLFW_TRUE);
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Keep editing")) ImGui::CloseCurrentPopup();
				ImGui::EndPopup();
			}
		}

		void DrawTab(const char* name, Report& report, ReportKind kind, const char* emptyMessage)
		{
			const auto flags = selectedTab == name ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
			if (ImGui::BeginTabItem(name, nullptr, flags))
			{
				DrawReport(report, kind, emptyMessage);
				ImGui::EndTabItem();
			}
		}
	};
}

int RunWorkbench()
{
	glfwSetErrorCallback([](int code, const char* message) { std::fprintf(stderr, "GLFW error %d: %s\n", code, message); });
	if (!glfwInit()) return 1;

	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
	float main_scale = ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor());
	auto* window = glfwCreateWindow(1200 * main_scale, 760 * main_scale, "HXSL Compiler Workbench", nullptr, nullptr);
	if (!window)
	{
		glfwTerminate();
		return 1;
	}
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);


	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_DockingEnable;
	io.IniFilename = nullptr;
	ImGui::StyleColorsDark();

	auto& style = ImGui::GetStyle();
	style.WindowPadding = ImVec2(14, 12);
	style.FramePadding = ImVec2(8, 5);
	style.ItemSpacing = ImVec2(8, 8);
	style.FrameRounding = 4;
	style.ChildRounding = 5;

	// Setup scaling
	style.ScaleAllSizes(main_scale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
	style.FontScaleDpi = main_scale;        // Set initial font scale. (in docking branch: using io.ConfigDpiScaleFonts=true automatically overrides this for every window depending on the current monitor)
#if GLFW_VERSION_MAJOR >= 3 && GLFW_VERSION_MINOR >= 3
	io.ConfigDpiScaleFonts = true;          // [Experimental] Automatically overwrite style.FontScaleDpi in Begin() when Monitor DPI changes. This will scale fonts but _NOT_ scale sizes/padding for now.
	io.ConfigDpiScaleViewports = true;      // [Experimental] Scale Dear ImGui and Platform Windows when Monitor DPI changes.
#endif

	const bool platformReady = ImGui_ImplGlfw_InitForOpenGL(window, true);
	const bool rendererReady = platformReady && ImGui_ImplOpenGL3_Init("#version 150");
	if (rendererReady)
	{
		Workbench workbench;
		glfwSetWindowUserPointer(window, &workbench);
		glfwSetDropCallback(window, [](GLFWwindow* target, int count, const char** paths)
		{
			static_cast<Workbench*>(glfwGetWindowUserPointer(target))->AddSources(count, paths);
		});

		while (!glfwWindowShouldClose(window))
		{
			glfwPollEvents();
			ImGui_ImplOpenGL3_NewFrame();
			ImGui_ImplGlfw_NewFrame();
			ImGui::NewFrame();
			workbench.Draw(window);
			ImGui::Render();

			int width, height;
			glfwGetFramebufferSize(window, &width, &height);
			glViewport(0, 0, width, height);
			glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
			glfwSwapBuffers(window);
		}
		ImGui_ImplOpenGL3_Shutdown();
	}
	if (platformReady) ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return rendererReady ? 0 : 1;
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	const auto status = RunWorkbench();
	if (status != 0)
	{
		MessageBoxW(nullptr, L"Could not start the compiler workbench. An OpenGL 3.2 context is required.",
			L"HXSL Compiler Workbench", MB_OK | MB_ICONERROR);
	}
	return status;
}
#else
int main()
{
	return RunWorkbench();
}
#endif
