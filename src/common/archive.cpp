#include "common/archive.h"
#include "common/paths.h"
#include "common/sha256.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace RetroRecomp {
	namespace {

		std::string lowerExtension(const std::string &path) {
			return fileExtensionLower(path);
		}

		std::wstring quoteArgument(const std::wstring &value) {
			std::wstring out;
			out.reserve(value.size() + 2);
			out.push_back(L'"');
			size_t backslashes = 0;
			for (wchar_t c : value) {
				if (c == L'\\') {
					++backslashes;
					out.push_back(c);
				} else if (c == L'"') {
					out.append(backslashes + 1, L'\\');
					out.push_back(L'"');
					backslashes = 0;
				} else {
					out.push_back(c);
					backslashes = 0;
				}
			}
			out.append(backslashes, L'\\');
			out.push_back(L'"');
			return out;
		}

		bool pathExists(const std::string &path) {
			std::error_code ec;
			return !path.empty() && std::filesystem::exists(toWide(path), ec);
		}

		std::wstring searchPath(const wchar_t* name) {
			wchar_t found[MAX_PATH * 2] {};
			const DWORD n = SearchPathW(nullptr, name, nullptr, static_cast<DWORD>(std::size(found)), found, nullptr);
			if (n == 0 || n >= std::size(found)) {
				return {};
			}
			return std::wstring(found, n);
		}

		std::wstring findTarExecutable() {
			wchar_t systemDir[MAX_PATH * 2] {};
			const UINT n = GetSystemDirectoryW(systemDir, static_cast<UINT>(std::size(systemDir)));
			if (n > 0 && n < std::size(systemDir)) {
				const std::filesystem::path candidate = std::filesystem::path(systemDir) / L"tar.exe";
				std::error_code ec;
				if (std::filesystem::exists(candidate, ec)) {
					return candidate.wstring();
				}
			}
			std::wstring found = searchPath(L"tar.exe");
			if (!found.empty()) {
				return found;
			}
			return searchPath(L"bsdtar.exe");
		}

		std::wstring find7zExecutable() {
			std::vector<std::string> candidates;
			const std::string exeDir = executableDirectory();
			if (!exeDir.empty()) {
				candidates.push_back(joinPath(exeDir, "7zr.exe"));
				candidates.push_back(joinPath(exeDir, "7z.exe"));
			}
			const std::string root = findProjectRoot();
			if (!root.empty()) {
				candidates.push_back(joinPath(joinPath(joinPath(root, "third_party"), "7zip"), "7zr.exe"));
				candidates.push_back(joinPath(joinPath(joinPath(root, "third_party"), "7zip"), "7z.exe"));
			}
			const std::string cwd = currentDirectory();
			if (!cwd.empty()) {
				candidates.push_back(joinPath(joinPath(joinPath(cwd, "third_party"), "7zip"), "7zr.exe"));
				candidates.push_back(joinPath(joinPath(joinPath(cwd, "third_party"), "7zip"), "7z.exe"));
			}
			const wchar_t* programFiles = _wgetenv(L"ProgramFiles");
			const wchar_t* programFilesX86 = _wgetenv(L"ProgramFiles(x86)");
			for (const wchar_t* base : { programFiles, programFilesX86 }) {
				if (!base || !*base) {
					continue;
				}
				const std::filesystem::path dir = std::filesystem::path(base) / L"7-Zip";
				candidates.push_back(toUtf8((dir / L"7zr.exe").wstring()));
				candidates.push_back(toUtf8((dir / L"7z.exe").wstring()));
			}
			for (const std::string &candidate : candidates) {
				if (pathExists(candidate)) {
					return toWide(candidate);
				}
			}
			std::wstring found = searchPath(L"7zr.exe");
			if (!found.empty()) {
				return found;
			}
			return searchPath(L"7z.exe");
		}

		bool runTool(const std::wstring &commandLine, DWORD &exitCode, std::string &error) {
			std::wstring cmd = commandLine;
			STARTUPINFOW si {};
			si.cb = sizeof(si);
			PROCESS_INFORMATION pi {};
			if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
				error = "could not start archive tool (Win32 error " + std::to_string(GetLastError()) + ")";
				return false;
			}
			WaitForSingleObject(pi.hProcess, INFINITE);
			exitCode = 0;
			const bool gotCode = GetExitCodeProcess(pi.hProcess, &exitCode) != 0;
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			if (!gotCode) {
				error = "could not read archive tool exit code";
				return false;
			}
			return true;
		}

		void collectFiles(const std::filesystem::path &root, std::vector<std::string> &out) {
			std::error_code ec;
			if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
				return;
			}
			for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
				if (!it->is_regular_file(ec)) {
					continue;
				}
				if (it->path().filename() == L".complete") {
					continue;
				}
				out.push_back(toUtf8(it->path().wstring()));
			}
			std::sort(out.begin(), out.end());
		}

	} // namespace

	bool isArchivePath(const std::string &path) {
		const std::string ext = lowerExtension(path);
		return ext == ".zip" || ext == ".rar" || ext == ".7z";
	}

	bool isRomImageExtension(const std::string &path) {
		const std::string ext = lowerExtension(path);
		return ext == ".bin" || ext == ".md" || ext == ".gen" || ext == ".smd" ||
		       ext == ".smc" || ext == ".sfc" || ext == ".swc" || ext == ".fig" ||
		       ext == ".cue" || ext == ".iso";
	}

	ArchiveExtraction extractArchive(const std::string &archivePath, const std::string &destinationDirectory) {
		ArchiveExtraction result;
		if (!isArchivePath(archivePath)) {
			result.error = "unsupported archive extension (expected .zip, .rar or .7z)";
			return result;
		}
		std::error_code ec;
		if (!std::filesystem::exists(toWide(archivePath), ec)) {
			result.error = "archive not found: " + archivePath;
			return result;
		}
		if (destinationDirectory.empty()) {
			result.error = "extraction directory is empty";
			return result;
		}
		std::filesystem::create_directories(toWide(destinationDirectory), ec);
		if (ec) {
			result.error = "cannot create extraction directory: " + ec.message();
			return result;
		}
		const std::wstring archiveAbs = std::filesystem::absolute(toWide(archivePath)).wstring();
		const std::wstring destinationAbs = std::filesystem::absolute(toWide(destinationDirectory)).wstring();
		const std::string ext = lowerExtension(archivePath);
		std::wstring tool;
		std::wstring commandLine;
		if (ext == ".7z") {
			tool = find7zExecutable();
			if (tool.empty()) {
				result.error = "7zr.exe not found; run compile.bat to fetch the 7-Zip console extractor or install 7-Zip";
				return result;
			}
			commandLine = quoteArgument(tool) + L" x -y -bd -o" + quoteArgument(destinationAbs) + L" " + quoteArgument(archiveAbs);
		} else {
			tool = findTarExecutable();
			if (tool.empty()) {
				result.error = "tar.exe not found; Windows 10 1803+ is required for .zip/.rar extraction";
				return result;
			}
			commandLine = quoteArgument(tool) + L" -xf " + quoteArgument(archiveAbs) + L" -C " + quoteArgument(destinationAbs);
		}
		DWORD exitCode = 0;
		std::string processError;
		if (!runTool(commandLine, exitCode, processError)) {
			result.error = processError;
			return result;
		}
		if (exitCode != 0) {
			result.error = std::filesystem::path(tool).filename().string() + " failed to extract the archive (exit code " + std::to_string(exitCode) + ")";
			return result;
		}
		collectFiles(std::filesystem::path(destinationAbs), result.files);
		result.ok = true;
		return result;
	}

	bool extractArchiveCached(const std::string &archivePath, const std::string &cacheRoot,
	                          std::vector<std::string> &files, std::string &directory, std::string &error) {
		files.clear();
		directory.clear();
		error.clear();
		if (!isArchivePath(archivePath)) {
			error = "unsupported archive extension (expected .zip, .rar or .7z)";
			return false;
		}
		std::ifstream input(toWide(archivePath), std::ios::binary);
		if (!input) {
			error = "cannot open archive: " + archivePath;
			return false;
		}
		Sha256 hash;
		std::array<char, 64 * 1024> buffer {};
		while (input) {
			input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize got = input.gcount();
			if (got > 0) {
				hash.update(buffer.data(), static_cast<size_t>(got));
			}
		}
		if (input.bad()) {
			error = "failed while reading archive: " + archivePath;
			return false;
		}
		const std::string digest = hash.hexDigest();
		directory = joinPath(cacheRoot, digest);
		const std::string marker = joinPath(directory, ".complete");
		std::error_code ec;
		if (std::filesystem::exists(toWide(marker), ec)) {
			collectFiles(std::filesystem::path(toWide(directory)), files);
			return true;
		}
		std::filesystem::remove_all(toWide(directory), ec);
		std::filesystem::create_directories(toWide(directory), ec);
		if (ec) {
			error = "cannot create archive cache directory: " + ec.message();
			return false;
		}
		ArchiveExtraction extraction = extractArchive(archivePath, directory);
		if (!extraction.ok) {
			std::filesystem::remove_all(toWide(directory), ec);
			error = extraction.error;
			return false;
		}
		std::ofstream markerFile(toWide(marker), std::ios::binary | std::ios::trunc);
		if (markerFile) {
			markerFile << digest << "\n";
		}
		files = std::move(extraction.files);
		return true;
	}

} // namespace RetroRecomp
