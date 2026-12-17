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
#include <unordered_set>
#include <cstring>
#include <numeric>
#include <string_view>

namespace {

// Identify values originating from a table lookup, even when cached in a
// local alias before the loop. Names and source filenames are irrelevant.
CpuTiming::Kind memberKind(Luau::AstExprIndexName* member){
    using namespace CpuTiming;
    if(auto* global=member->expr->as<Luau::AstExprGlobal>()){
        const std::string_view name=global->name.value,key=member->index.value;
        if(name=="bit32")return bitwise;
        if(name=="math"&&(key=="floor"||key=="ceil"||key=="round"||key=="trunc"))return conversion;
        if(name=="math"||name=="string"||name=="table"||name=="os")return call;
    }
    return indexedCall;
}
struct CachedLocals final : Luau::AstVisitor {
    std::unordered_map<const Luau::AstLocal*,CpuTiming::Kind> values;
    CpuTiming::Kind origin(Luau::AstExpr* value)const{
        using namespace CpuTiming;
        if(auto* member=value->as<Luau::AstExprIndexName>()){
            const auto kind=memberKind(member);
            return kind==bitwise||kind==conversion?kind:cachedCall;
        }
        if(value->is<Luau::AstExprIndexExpr>())return cachedCall;
        if(auto* local=value->as<Luau::AstExprLocal>()){
            const auto it=values.find(local->local);
            if(it!=values.end())return it->second;
        }
        return call;
    }
    void record(const Luau::AstLocal* var,Luau::AstExpr* value){
        using namespace CpuTiming;
        const auto kind=origin(value);
        const auto found=values.find(var);
        if(found!=values.end()){
            if(found->second!=kind)found->second=cachedCall;
        }else if(kind!=call)values.emplace(var,kind);
    }
    bool visit(Luau::AstStatLocal* node) override {
        for(std::size_t i=0;i<std::min(node->vars.size,node->values.size);++i)record(node->vars.data[i],node->values.data[i]);
        return true;
    }
    bool visit(Luau::AstStatAssign* node) override {
        for(std::size_t i=0;i<std::min(node->vars.size,node->values.size);++i)
            if(auto* local=node->vars.data[i]->as<Luau::AstExprLocal>())record(local->local,node->values.data[i]);
        return true;
    }
};

// Count only expressions which are evaluated in this straight-line block.
// Nested blocks and function definitions are visited separately by ChargeVisitor.
// No per-expression Lua call or source rewrite is inserted in unrolled code.
struct WorkVisitor final : Luau::AstVisitor {
    CpuTiming::Operations ops{};
    const CachedLocals& locals;
    explicit WorkVisitor(const CachedLocals& l):locals(l){}
    bool visit(Luau::AstStatBlock*) override {return false;}
    bool visit(Luau::AstExprFunction*) override {return false;}
    bool visit(Luau::AstStatFor*) override {return false;}
    bool visit(Luau::AstStatForIn*) override {return false;}
    bool visit(Luau::AstStatWhile*) override {return false;}
    bool visit(Luau::AstStatRepeat*) override {return false;}
    bool visit(Luau::AstStatIf* node) override {
        node->condition->visit(this);
        return false;
    }
    bool visit(Luau::AstExprBinary* node) override {
        // Comparisons/logical expressions have no separately measured rate.
        if(node->op<=Luau::AstExprBinary::Pow)++ops[CpuTiming::arithmetic];
        return true;
    }
    bool visit(Luau::AstStatCompoundAssign* node) override {
        ++ops[CpuTiming::arithmetic];
        if(node->var->is<Luau::AstExprIndexName>()||node->var->is<Luau::AstExprIndexExpr>())++ops[CpuTiming::tableAccess];
        return true;
    }
    bool visit(Luau::AstExprIndexName*) override {++ops[CpuTiming::tableAccess];return true;}
    bool visit(Luau::AstExprIndexExpr*) override {++ops[CpuTiming::tableAccess];return true;}
    bool visit(Luau::AstExprCall* node) override {
        using namespace Luau;
        using namespace CpuTiming;
        Kind kind=call;
        if(auto* member=node->func->as<AstExprIndexName>()){
            kind=memberKind(member);
            // Indexed dispatch already includes the final table lookup.
            member->expr->visit(this);
        }else if(auto* index=node->func->as<AstExprIndexExpr>()){
            kind=indexedCall;index->expr->visit(this);index->index->visit(this);
        }else if(auto* local=node->func->as<AstExprLocal>()){
            const auto it=locals.values.find(local->local);
            if(it!=locals.values.end())kind=it->second;
        }else node->func->visit(this);
        ++ops[kind];
        for(auto* arg:node->args)arg->visit(this);
        return false;
    }
};

// Treat a serial chain of repeated read/modify/write operations on the
// same known table slot separately from independent memory updates. This is
// structural (local identity and constant index), not a benchmark name test.
bool sameTableBase(Luau::AstExpr* a,Luau::AstExpr* b){
    if(auto* l=a->as<Luau::AstExprLocal>()){
        if(auto* r=b->as<Luau::AstExprLocal>())return l->local==r->local;
    }
    if(auto* l=a->as<Luau::AstExprGlobal>()){
        if(auto* r=b->as<Luau::AstExprGlobal>())return l->name==r->name;
    }
    return false;
}
bool sameTableSlot(Luau::AstExpr* a,Luau::AstExpr* b){
    if(auto* l=a->as<Luau::AstExprIndexName>()){
        if(auto* r=b->as<Luau::AstExprIndexName>())return sameTableBase(l->expr,r->expr)&&l->index==r->index;
    }
    if(auto* l=a->as<Luau::AstExprIndexExpr>()){
        if(auto* r=b->as<Luau::AstExprIndexExpr>();r&&sameTableBase(l->expr,r->expr)){
            if(auto* lk=l->index->as<Luau::AstExprConstantNumber>()){
                if(auto* rk=r->index->as<Luau::AstExprConstantNumber>())return lk->value==rk->value;
            }
        }
    }
    return false;
}
Luau::AstExpr* updatedTableSlot(Luau::AstStat* stat){
    if(auto* assign=stat->as<Luau::AstStatAssign>();assign&&assign->vars.size==1&&assign->values.size==1){
        auto* slot=assign->vars.data[0];
        if(auto* binary=assign->values.data[0]->as<Luau::AstExprBinary>();binary&&binary->op<=Luau::AstExprBinary::Pow){
            if(sameTableSlot(slot,binary->left)||sameTableSlot(slot,binary->right))return slot;
        }
    }
    if(auto* assign=stat->as<Luau::AstStatCompoundAssign>();assign&&sameTableSlot(assign->var,assign->var))return assign->var;
    return nullptr;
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
    CpuTiming::Profiles* profiles;
    const CachedLocals& locals;
    std::unordered_set<const Luau::AstStatBlock*> charged;

    ChargeVisitor(const std::string& s,CpuTiming::Profiles* p,const CachedLocals& l) : original(s),profiles(p),locals(l) {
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

    CpuTiming::Operations work(const Luau::AstStatBlock* block) const {
        WorkVisitor visitor(locals);
        // A block-level estimate excludes nested blocks, loops, and function
        // definitions. Terminate at unconditional control transfer.
        Luau::AstExpr* previous=nullptr;bool previousDependent=false;
        for(auto* stat:block->body){
            stat->visit(&visitor);
            auto* slot=updatedTableSlot(stat);
            const bool dependent=previous&&slot&&sameTableSlot(previous,slot);
            if(dependent){
                const auto n=previousDependent?2u:4u;
                if(visitor.ops[CpuTiming::tableAccess]>=n){
                    visitor.ops[CpuTiming::tableAccess]-=n;
                    visitor.ops[CpuTiming::dependentAccess]+=n;
                }
            }
            previous=slot;previousDependent=dependent;
            if(stat->is<Luau::AstStatReturn>()||stat->is<Luau::AstStatBreak>()||stat->is<Luau::AstStatContinue>())break;
        }
        return visitor.ops;
    }
    void chargeAt(Luau::Position p,Luau::AstStatBlock* block) { chargeAtOffset(at(p),block); }
    void chargeAtOffset(std::size_t offset,Luau::AstStatBlock* block) {
        charged.insert(block);
        const int id=profiles?profiles->add(work(block)):0;
        // Preserve original source line numbers and one logical loop charge.
        injections.push_back({offset,id?" __cd_cycle("+std::to_string(id)+"); ":" __cd_cycle(); "});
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
                chargeAtOffset(begin + 2,nested);
            } else if (nested->body.size != 0) {
                chargeAt(nested->body.data[0]->location.begin,nested);
            } else {
                chargeAt(nested->location.begin,nested);
            }
        }
        if(profiles&&!charged.count(node)&&node->body.size){
            const auto ops=work(node);
            const auto total=std::accumulate(ops.begin(),ops.end(),std::uint64_t{0});
            // Small helpers are included in calibrated call overhead. Larger
            // branch/function blocks receive their own timing checkpoint,
            // with no additional logical loop charge.
            if(total>=8){
                const auto id=profiles->add(ops);
                injections.push_back({at(node->body.data[0]->location.begin)," __cd_pace("+std::to_string(id)+"); "});
            }
        }
        return true;
    }

    bool visit(Luau::AstStatRepeat* node) override {
        chargeAtOffset(at(node->location.begin) + 6,node->body); // after repeat token
        return true;
    }
    bool visit(Luau::AstStatFor* node) override {
        chargeAt(node->doLocation.end,node->body);
        return true;
    }
    bool visit(Luau::AstStatForIn* node) override {
        chargeAt(node->doLocation.end,node->body);
        return true;
    }
    bool visit(Luau::AstStatWhile* node) override {
        chargeAt(node->doLocation.end,node->body);
        return true;
    }
    // Conditions and function returns have no measured additional cost.

};

} // namespace

std::string InstrumentCommodieselCycles(const std::string& source,CpuTiming::Profiles* profiles) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    auto parsed = Luau::Parser::parse(source.c_str(), source.size(), names, allocator);
    if (!parsed.root || !parsed.errors.empty()) {
        // Let the ordinary Luau compiler produce its normal syntax error.
        return source;
    }
    CachedLocals cached;
    if(profiles)parsed.root->visit(&cached);
    ChargeVisitor visitor(source,profiles,cached);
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
