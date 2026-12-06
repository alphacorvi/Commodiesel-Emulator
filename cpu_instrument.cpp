#include "cpu_instrument.hpp"

#include "Luau/Allocator.h"
#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

bool TerminatesBlock(const Luau::AstStatBlock* block) {
    if (!block || block->body.size == 0) return false;
    const Luau::AstStat* last = block->body.data[block->body.size - 1];
    return last->is<Luau::AstStatReturn>() || last->is<Luau::AstStatBreak>() ||
           last->is<Luau::AstStatContinue>();
}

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

    void chargeAt(Luau::Position p) {
        injections.push_back({at(p), "\n__cd_cycle();\n"});
    }

    bool visit(Luau::AstStatRepeat* node) override {
        // No turbo cycle is charged; this only checks the shared 8ms slice.
        injections.push_back({at(node->body->location.begin), "\n__cd_timeslice();\n"});
        return true;
    }
    bool visit(Luau::AstStatFor* node) override {
        // A numeric for pays one CPU cycle on each pass, including a continue.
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
    bool visit(Luau::AstStatIf* node) override {
        // Commodiesel charges branch fall-through; explicit return/break/continue
        // avoids it. An elseif (even 'elseif false') avoids the THEN epilogue.
        // A bare ELSE remains charged; 'elseif true then' is the fast form.
        if (!node->elsebody && !TerminatesBlock(node->thenbody)) {
            chargeAt(node->thenbody->location.end);
        }
        if (node->elsebody && node->elsebody->is<Luau::AstStatBlock>()) {
            auto* body = node->elsebody->as<Luau::AstStatBlock>();
            if (!TerminatesBlock(body)) chargeAt(body->location.end);
        }
        return true;
    }
    bool visit(Luau::AstExprFunction* node) override {
        // Charge only if control reaches a function's end without an explicit
        // return. Appending a statement after a top-level return is invalid Lua.
        if (!TerminatesBlock(node->body)) chargeAt(node->body->location.end);
        return true;
    }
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
                  return a.at > b.at;
              });
    // Append source spans once instead of repeatedly shifting megabytes of
    // asset data for each inserted checkpoint. Reverse traversal preserves
    // the old insertion ordering, including coincident source positions.
    std::size_t extra = 0;
    for (const auto& injection : visitor.injections) extra += injection.text.size();
    std::string output;
    output.reserve(source.size() + extra);
    std::size_t cursor = 0;
    for (auto it = visitor.injections.rbegin(); it != visitor.injections.rend(); ++it) {
        output.append(source, cursor, it->at - cursor);
        output.append(it->text);
        cursor = it->at;
    }
    output.append(source, cursor, source.size() - cursor);
    return output;
}
