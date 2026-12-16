#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <deque>
#include <string>
#include <string_view>
#include <vector>
#include "terminal_font.hpp"
#include "terminal_editor.hpp"

// Independent of SDL and of emulated VRAM. 0 means inherit current text colour.
struct TerminalCell { char ch; std::uint32_t colour = 0; };
using TerminalLine = std::vector<TerminalCell>;
struct TerminalModel {
    static constexpr int rows = 27;
    // Maximum possible glyph count; actual wrap is proportional, in fixed text pixels.
    static constexpr int columns = TerminalFont::usable / (3*TerminalFont::unit);
    static constexpr std::size_t maxChars = 50000;
    std::deque<TerminalLine> lines{1};
    std::size_t chars = 0;
    std::uint64_t revision = 1;
    std::string input, prompt = "shell:/>", draft;
    std::size_t cursor = 0, historyPos = 0;
    std::vector<std::string> history;
    std::deque<std::string> commands;
    int scroll = 0;
    bool editing = false;
    TerminalEditor editor;
    std::string status;

    void changed() { ++revision; }
    void clear() { lines.assign(1, {}); chars=0; scroll=0; changed(); }
    void trim() {
        while ((chars > maxChars || lines.size() > 50001) && lines.size()>1) {
            chars -= lines.front().size()+1; lines.pop_front();
        }
        if (chars > maxChars) { auto& l=lines.front(); l.erase(l.begin(), l.begin()+static_cast<std::ptrdiff_t>(chars-maxChars)); chars=maxChars; }
    }
    static int hex(char c) {
        if(c>='0'&&c<='9') return c-'0';
        if(c>='a'&&c<='f') return c-'a'+10;
        if(c>='A'&&c<='F') return c-'A'+10;
        return -1;
    }
    static std::uint32_t parseColour(std::string_view s) {
        std::uint32_t v=0;
        if(s.size()==7&&s[0]=='#') {
            for(char c:s.substr(1)) { int d=hex(c); if(d<0)return 0; v=(v<<4)|static_cast<unsigned>(d); }
            return 0xff000000u|v;
        }
        if(s.size()==4&&s[0]=='#') {
            for(char c:s.substr(1)) { int d=hex(c); if(d<0)return 0; v=(v<<8)|static_cast<unsigned>(d*17); }
            return 0xff000000u|v;
        }
        if(s.size()>=9 && s.substr(0,4)=="rgb(" && s.back()==')') {
            s.remove_prefix(4); s.remove_suffix(1);
            for(int k=0;k<3;++k) {
                while(!s.empty()&&std::isspace(static_cast<unsigned char>(s.front())))s.remove_prefix(1);
                int n=0,digits=0;
                while(!s.empty()&&s.front()>='0'&&s.front()<='9') { n=n*10+s.front()-'0';s.remove_prefix(1);++digits;if(n>255||digits>3)return 0; }
                if(!digits)return 0;
                while(!s.empty()&&std::isspace(static_cast<unsigned char>(s.front())))s.remove_prefix(1);
                if(k<2) { if(s.empty()||s.front()!=',')return 0;s.remove_prefix(1); }
                else if(!s.empty())return 0;
                v=(v<<8)|static_cast<unsigned>(n);
            }
            return 0xff000000u|v;
        }
        return 0;
    }
    void put(char c, std::uint32_t colour) {
        if(c=='\r') return;
        if(c=='\n') { lines.emplace_back(); ++chars; }
        else if(c=='\t') { int n=4; while(n--) { lines.back().push_back({' ',colour}); ++chars; } }
        else if(static_cast<unsigned char>(c)>=32) { lines.back().push_back({c,colour}); ++chars; }
    }
    // Roblox RichText font tags; preserve nested colours and common escaped entities.
    static TerminalLine parse(std::string_view s, std::uint32_t base=0, bool rich=true) {
        TerminalLine out; std::vector<std::uint32_t> stack{base};
        for(std::size_t i=0;i<s.size();) {
            if(rich && s.substr(i,5)=="<font") {
                auto end=s.find('>',i+5); if(end!=s.npos) {
                    auto tag=s.substr(i,end-i+1); auto at=tag.find("color");
                    if(at!=tag.npos) { auto q=tag.find_first_of("\"'",at+5); if(q!=tag.npos) {
                        auto e=tag.find(tag[q],q+1); if(e!=tag.npos) { auto v=parseColour(tag.substr(q+1,e-q-1));
                        if(v) { stack.push_back(v); i=end+1; continue; } }
                    } }
                }
            }
            if(rich && s.substr(i,7)=="</font>" && stack.size()>1) { stack.pop_back(); i+=7; continue; }
            bool entity=false;
            for(auto p: {std::pair<std::string_view,char>{"&lt;",'<'},{"&gt;",'>'},{"&amp;",'&'},{"&quot;",'"'},{"&apos;",'\''}}) {
                if(rich && s.substr(i,p.first.size())==p.first) { out.push_back({p.second,stack.back()}); i+=p.first.size(); entity=true; break; }
            }
            if(entity) continue;
            unsigned char c=static_cast<unsigned char>(s[i++]);
            if(c>=128) { while(i<s.size()&&(static_cast<unsigned char>(s[i])&0xc0)==0x80) ++i; c='?'; }
            out.push_back({static_cast<char>(c),stack.back()});
        }
        return out;
    }
    void append(std::string_view s, bool rich=false, std::uint32_t colour=0) {
        if(rich) { for(auto c:parse(s,colour)) put(c.ch,c.colour); }
        else {
            // Stream and command echo are literal. Retain only bounded recent output.
            std::size_t count=0;
            for(char c:s) { put(c,colour); if(++count%4096==0)trim(); }
        }
        trim(); scroll=0; changed();
    }
    void print(std::string_view s) { append(s,true); append("\n"); }
    bool setLine(int row, std::string_view s) {
        if(row<1||row>500||s.find_first_of("\r\n")!=s.npos) return false;
        while(lines.size()<static_cast<std::size_t>(row)) { lines.emplace_back(); ++chars; }
        auto& l=lines[static_cast<std::size_t>(row-1)]; chars-=l.size(); l.clear();
        for(auto c:parse(s)) {
            if(c.ch=='\t'){const auto n=4;for(std::size_t i=0;i<n;++i)l.push_back({' ',c.colour});}
            else if(static_cast<unsigned char>(c.ch)>=32)l.push_back(c);
        }
        chars+=l.size();
        if(static_cast<std::size_t>(row)==lines.size()){lines.emplace_back();++chars;}
        trim(); changed(); return true;
    }
    void insert(std::string_view s) {
        // Commands are UTF-8 bytes; newline submission is handled by paste().
        if(input.size()+s.size()>20*1024*1024) return;
        input.insert(cursor,s); cursor+=s.size(); scroll=0; changed();
    }
    void left(){ if(cursor) { --cursor; while(cursor&&(static_cast<unsigned char>(input[cursor])&0xc0)==0x80)--cursor; changed(); } }
    void right(){ if(cursor<input.size()) { ++cursor; while(cursor<input.size()&&(static_cast<unsigned char>(input[cursor])&0xc0)==0x80)++cursor; changed(); } }
    void backspace(){ auto old=cursor; left(); input.erase(cursor,old-cursor); changed(); }
    void eraseNext(){ auto old=cursor; right(); input.erase(old,cursor-old); cursor=old; changed(); }
    void submit(){
        append(prompt+" "+input+"\n"); commands.push_back(input);
        if(!editing&&!input.empty()&&input.size()<=4096&&(history.empty()||history.back()!=input)) { history.push_back(input); if(history.size()>256)history.erase(history.begin()); }
        input.clear(); cursor=0; historyPos=history.size(); draft.clear(); changed();
    }
    std::string plainText() const {
        std::string out;out.reserve(chars);
        for(std::size_t i=0;i<lines.size();++i) {if(i)out+='\n'; for(auto cell:lines[i])out+=cell.ch;}
        return out;
    }
    static std::size_t wrapEnd(const TerminalLine& line,std::size_t start) {
        int used=0; auto end=start; auto wordBoundary=start;
        while(end<line.size()) {
            const int width=TerminalFont::advance(line[end].ch);
            if(used+width>TerminalFont::usable&&end>start)break;
            used+=width; ++end;
            if(line[end-1].ch==' ')wordBoundary=end;
        }
        if(end<line.size()&&wordBoundary>start)return wordBoundary;
        return end;
    }
    int maxScroll() const {
        int count=0;
        for(const auto& l:lines) {
            if(l.empty()) ++count;
            else for(std::size_t i=0;i<l.size();i=wrapEnd(l,i))++count;
        }
        return std::max(0,count-(rows-1));
    }
    void scrollBy(int amount){scroll=std::clamp(scroll+amount,0,maxScroll());changed();}
    void paste(std::string_view s) { for(std::size_t i=0;i<s.size();) { auto end=s.find_first_of("\r\n",i); if(end==s.npos){insert(s.substr(i));break;} insert(s.substr(i,end-i));submit();i=end+1;if(s[end]=='\r'&&i<s.size()&&s[i]=='\n')++i; } }
    void browse(int direction) {
        if(history.empty())return;
        if(historyPos==history.size())draft=input;
        if(direction<0&&historyPos>0)--historyPos; else if(direction>0&&historyPos<history.size())++historyPos;
        input=historyPos==history.size()?draft:history[historyPos];cursor=input.size();changed();
    }
    struct PromptView { TerminalLine line; int cursorColumn; int cursorX; };
    PromptView promptView() const {
        const auto prefix=prompt+" ";
        const auto startByte=cursor>static_cast<std::size_t>(columns)*4?cursor-columns*4:0;
        auto start=startByte;
        while(start<cursor&&(static_cast<unsigned char>(input[start])&0xc0)==0x80)++start;
        const std::string head=start==0?prefix:std::string{};
        auto pre=parse(head+input.substr(start,cursor-start),0,false);
        auto line=parse(head,0,false);
        auto entered=parse(input.substr(start,std::min(input.size()-start,cursor-start+static_cast<std::size_t>(columns)*4)),0xffc0c0c0u,false);
        line.insert(line.end(),entered.begin(),entered.end());
        int used=0; for(const auto& c:pre) used+=TerminalFont::advance(c.ch);
        std::size_t first=0;
        while(first<pre.size()&&used+TerminalFont::cursorWidth>TerminalFont::usable)used-=TerminalFont::advance(pre[first++].ch);
        if(first)line.erase(line.begin(),line.begin()+static_cast<std::ptrdiff_t>(std::min(first,line.size())));
        int drawWidth=0;std::size_t end=0;while(end<line.size()&&drawWidth+TerminalFont::advance(line[end].ch)<=TerminalFont::usable){drawWidth+=TerminalFont::advance(line[end].ch);++end;}line.resize(end);
        return {std::move(line),static_cast<int>(pre.size()-first),TerminalFont::left+used};
    }
    std::vector<TerminalLine> visible() const {
        std::vector<TerminalLine> wrapped;
        for(const auto& l:lines) {
            if(l.empty())wrapped.emplace_back();
            for(std::size_t i=0;i<l.size();) {
                const auto end=wrapEnd(l,i);
                wrapped.emplace_back(l.begin()+static_cast<std::ptrdiff_t>(i),l.begin()+static_cast<std::ptrdiff_t>(end));i=end;
            }
        }
        const auto total=static_cast<int>(wrapped.size());
        const int end=std::max(0,total-std::min(scroll,std::max(0,total-(rows-1))));
        const int start=std::max(0,end-(rows-1));
        return {wrapped.begin()+start,wrapped.begin()+end};
    }
};
