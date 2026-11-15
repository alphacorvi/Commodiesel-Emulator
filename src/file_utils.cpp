#include "file_utils.hpp"

#include <fstream>
#include <sstream>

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
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }

    std::ostringstream stream;
    stream << input.rdbuf();
    contents = stream.str();
    return static_cast<bool>(input) || input.eof();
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
