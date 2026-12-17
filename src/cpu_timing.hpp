#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>
#include <unordered_map>

// Empirical execution pacing is independent from the measured logical loop
// budget. These are source-operation estimates, NOT official VM cycle costs.
// Rates are millions of operations/sec measured on the real device.
namespace CpuTiming {
enum Kind : std::size_t { arithmetic, call, indexedCall, cachedCall, tableAccess, dependentAccess, conversion, bitwise, count };
using Operations = std::array<std::uint32_t, count>;
constexpr std::array<int,6> levels{30,60,100,200,300,600};
// Independent table read/modify/write and a serial dependency on the
// same table slot are separate measured patterns. A read or write is half
// that pair's time after the arithmetic component.
// Low-Turbo conversion runs are loop-budget bound, so use the observed
// high-Turbo conversion ceiling rather than charging the loop limit twice.
// Samples taken after the reported overheating warning at 600 are not used
// as normal-temperature CPU ceilings.
constexpr std::array<std::array<double,6>,count> rates{{
    {283.9, 283.0, 273.3, 282.5, 280.5, 287.1}, // arithmetic
    {20.37,40.20,35.89,37.40,17.23,42.22}, // direct call
    {11.68,13.42,14.99,9.48,12.51,12.19}, // table dispatch
    {16.81,21.08,21.11,11.81,15.03,15.03}, // previously looked-up handler
    {22.45,23.97,21.17,19.50,24.57,24.57}, // independent read/modify/write pair
    {22.45,23.97,10.40,21.30,23.55,23.55}, // repeated same-slot dependency chain
    {42.0,42.0,42.0,44.15,41.06,41.06}, // conversion + add
    {5.98,8.82,5.89,6.98,5.03,5.03}, // bitwise
}};
inline double rate(Kind k,int turbo) {
    const auto& r=rates[k];
    if(turbo<=levels.front())return r.front();
    if(turbo>=levels.back())return r.back();
    for(std::size_t i=1;i<levels.size();++i)if(turbo<=levels[i]){
        const double t=double(turbo-levels[i-1])/double(levels[i]-levels[i-1]);
        return r[i-1]+(r[i]-r[i-1])*t;
    }
    return r.back();
}
// Picoseconds permit cheap integer additions even for 3.5 ns operations.
inline std::array<std::uint64_t,count> costs(int turbo) {
    std::array<std::uint64_t,count> c{};
    const double alu=1e6/rate(arithmetic,turbo);
    for(std::size_t i=0;i<count;++i){
        double ps=1e6/rate(static_cast<Kind>(i),turbo);
        if(i==tableAccess||i==dependentAccess)ps=(ps-alu)/2;
        if(i==conversion)ps-=alu;
        c[i]=static_cast<std::uint64_t>(std::max(1.0,ps)+0.5);
    }
    return c;
}
inline std::uint64_t estimate(const Operations& ops,const std::array<std::uint64_t,count>& c) {
    std::uint64_t total=0;
    for(std::size_t i=0;i<count;++i)total+=static_cast<std::uint64_t>(ops[i])*c[i];
    return total;
}
struct Profile { Operations ops{};std::uint64_t picoseconds=0; };
struct OperationsHash {
    std::size_t operator()(const Operations& ops)const noexcept{
        std::size_t hash=0;
        for(auto n:ops)hash^=static_cast<std::size_t>(n)+0x9e3779b9u+(hash<<6)+(hash>>2);
        return hash;
    }
};
struct Profiles {
    // ID zero is the legacy/no-work checkpoint. The remaining IDs are shared
    // by all VM threads in the current script, including load()/require().
    std::vector<Profile> entries{{}};
    std::unordered_map<Operations,int,OperationsHash> interned;
    std::array<std::uint64_t,count> unitCosts=costs(20);
    int turbo=20;
    void clear(){entries.assign(1,{});interned.clear();}
    void setTurbo(int level){
        if(turbo==level)return;
        turbo=level;unitCosts=costs(level);
        for(auto& p:entries)p.picoseconds=estimate(p.ops,unitCosts);
    }
    int add(const Operations& ops){
        const auto value=estimate(ops,unitCosts);
        if(value==0)return 0;
        const int next=static_cast<int>(entries.size());
        const auto [it,inserted]=interned.emplace(ops,next);
        if(inserted)entries.push_back({ops,value});
        return it->second;
    }
    std::uint64_t work(int id)const{
        if(id<=0||static_cast<std::size_t>(id)>=entries.size())return 0;
        return entries[static_cast<std::size_t>(id)].picoseconds;
    }
};
} // namespace CpuTiming
