#pragma once

#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

struct ILTestFiles
{
	fs::path directory = fs::temp_directory_path() / ("hxsl-il-test-" + std::to_string(
		std::chrono::steady_clock::now().time_since_epoch().count()));

	~ILTestFiles()
	{
		if (directory.empty()) return;

		std::error_code error;
		fs::remove(directory / "input.txt", error);
		fs::remove(directory / "output.hlib", error);
		fs::remove(directory / "cli.txt", error);
		fs::remove(directory, error);
	}
};
