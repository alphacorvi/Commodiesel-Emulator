#pragma once

#include <filesystem>
#include <istream>
#include <optional>
#include <string>

std::optional<std::filesystem::path> ResolvePathWithinRoot(
    const std::filesystem::path& root,
    const std::filesystem::path& relativePath);

bool ReadTextFile(const std::filesystem::path& path, std::string& contents);
bool WriteTextFile(const std::filesystem::path& path, const std::string& contents);

// Read a single path from the rest of a shell command, preserving internal spaces.
std::string ReadShellPathArgument(std::istream& input);
