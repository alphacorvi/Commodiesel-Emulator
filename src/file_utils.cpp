#include "file_utils.hpp"

#include <fstream>
#include <limits>

namespace {

bool IsWithin(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    auto rootPart = root.begin();
    auto candidatePart = candidate.begin();
    for (; rootPart != root.end(); ++rootPart, ++candidatePart) {
        if (candidatePart == candidate.end() || *rootPart != *candidatePart) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::optional<std::filesystem::path> ResolvePathWithinRoot(
    const std::filesystem::path& root,
    const std::filesystem::path& relativePath) {
    if (relativePath.empty() || relativePath.is_absolute()) {
        return std::nullopt;
    }

    std::error_code error;
    const auto normalizedRoot = std::filesystem::weakly_canonical(root, error);
    if (error) {
        return std::nullopt;
    }

    const auto normalizedCandidate = std::filesystem::weakly_canonical(normalizedRoot / relativePath, error);
    if (error || !IsWithin(normalizedRoot, normalizedCandidate)) {
        return std::nullopt;
    }
    return normalizedCandidate;
}

bool ReadTextFile(const std::filesystem::path& path, std::string& contents) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto end = input.tellg();
    if (end < 0) return false;
    const auto size = static_cast<std::uintmax_t>(end);
    if (size > contents.max_size() ||
        size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) return false;
    input.seekg(0);
    if (!input) return false;
    std::string result(static_cast<std::size_t>(size), '\0');
    if (size && !input.read(result.data(), static_cast<std::streamsize>(size))) return false;
    contents.swap(result);
    return true;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& contents) {
    std::error_code error;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
        if (error) {
            return false;
        }
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    return static_cast<bool>(output);
}

std::string ReadShellPathArgument(std::istream& input) {
    std::string path;
    std::getline(input >> std::ws, path);
    const auto end = path.find_last_not_of(" \t\r");
    if (end == std::string::npos) return {};
    path.resize(end + 1);
    return path;
}
