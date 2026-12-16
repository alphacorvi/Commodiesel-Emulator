#include "cpu_instrument.hpp"

#include "Luau/Allocator.h"
#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <cstddef>
#include <cctype>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// Luau reports source locations as zero-based line/column offsets.
struct ChargeVisitor final : Luau::AstVisitor {
    struct Injection {
        std::size_t at;
        std::string text;
    };
    const std::string& original;
    std::vector<std::size_t> lineStart{0};
    std::vector<Injection> injections;

    explicit ChargeVisitor(const std::string& s) : original(s) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\n') lineStart.push_back(i + 1);
        }
    }

    std::size_t at(Luau::Position p) const {
        if (p.line >= lineStart.size()) throw std::runtime_error("Luau location outside source");
        const std::size_t pos = lineStart[p.line] + p.column;
        if (pos > original.size()) throw std::runtime_error("Luau column outside source");
        return pos;
    }

    void chargeAt(Luau::Position p) { chargeAtOffset(at(p)); }

    void chargeAtOffset(std::size_t offset) {
        // No added newlines: compiler error and debug line numbers stay intact.
        injections.push_back({offset, " __cd_cycle(); "});
    }

    bool visit(Luau::AstStatBlock* node) override {
        // Explicit do/end is represented by an AstStatBlock statement directly
        // within a surrounding block. Control-flow-owned bodies are not direct
        // block statements and must not be charged a second time.
        for (std::size_t i = 0; i < node->body.size; ++i) {
            auto* nested = node->body.data[i]->as<Luau::AstStatBlock>();
            if (!nested) continue;
            const auto begin = at(nested->location.begin);
            if (original.compare(begin, 2, "do") == 0 &&
                (begin + 2 == original.size() ||
                 !(std::isalnum(static_cast<unsigned char>(original[begin+2])) || original[begin+2] == '_'))) {
                chargeAtOffset(begin + 2);
            } else if (nested->body.size != 0) {
                chargeAt(nested->body.data[0]->location.begin);
            } else {
                chargeAt(nested->location.begin);
            }
        }
        return true;
    }

    bool visit(Luau::AstStatRepeat* node) override {
        chargeAtOffset(at(node->location.begin) + 6); // after repeat token
        return true;
    }
    bool visit(Luau::AstStatFor* node) override {
        chargeAt(node->doLocation.end);
        return true;
    }
    bool visit(Luau::AstStatForIn* node) override {
        chargeAt(node->doLocation.end);
        return true;
    }
    bool visit(Luau::AstStatWhile* node) override {
        chargeAt(node->doLocation.end);
        return true;
    }
    // Conditions and function returns have no measured additional cost.

};

} // namespace

std::string InstrumentCommodieselCycles(const std::string& source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    auto parsed = Luau::Parser::parse(source.c_str(), source.size(), names, allocator);
    if (!parsed.root || !parsed.errors.empty()) {
        // Let the ordinary Luau compiler produce its normal syntax error.
        return source;
    }
    ChargeVisitor visitor(source);
    parsed.root->visit(&visitor);
    std::sort(visitor.injections.begin(), visitor.injections.end(),
              [](const ChargeVisitor::Injection& a, const ChargeVisitor::Injection& b) {
                  return a.at < b.at;
              });
    std::string output;
    output.reserve(source.size() + visitor.injections.size() * 15);
    std::size_t cursor = 0;
    for (const auto& injection : visitor.injections) {
        output.append(source, cursor, injection.at - cursor);
        output += injection.text;
        cursor = injection.at;
    }
    output.append(source, cursor, std::string::npos);
    return output;
}
