#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <optional>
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
    static constexpr int rows = TerminalFont::outputRows+1;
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
    // One logical output record per display row by default. Full output is
    // retained, and Shift+wheel pans sideways. Wrapping remains available.
    bool wrapOutput = false;
    int scrollX = 0;
    int outputCapacity() const { return rows-1-(status.empty()?0:1); }
    // Offsets into the unwrapped scrollback; soft wraps never enter copied text.
    std::optional<std::size_t> outputAnchor, outputEnd, inputAnchor;
    bool outputDragging = false;
    std::pair<std::size_t,std::size_t> outputSelection() const {
        if (!outputAnchor || !outputEnd) return {0,0};
        return std::minmax(*outputAnchor,*outputEnd);
    }
    std::pair<std::size_t,std::size_t> inputSelection() const {
        return inputAnchor ? std::pair<std::size_t,std::size_t>{std::min(*inputAnchor,cursor),std::max(*inputAnchor,cursor)} : std::pair<std::size_t,std::size_t>{cursor,cursor};
    }
    void clearOutputSelection() { outputAnchor.reset(); outputEnd.reset(); outputDragging=false; }
    bool hasSelection() const { auto [a,b]=outputSelection();auto [c,d]=inputSelection();return a!=b||c!=d; }
    std::string selectedText() const {
        auto [a,b]=outputSelection(); if(a!=b)return plainText().substr(a,b-a);
        auto [c,d]=inputSelection();return input.substr(c,d-c);
    }
    void selectAll() {
        clearOutputSelection(); inputAnchor.reset();
        if (!input.empty()) {inputAnchor=0;cursor=input.size();}
        else {outputAnchor=0;outputEnd=plainText().size();}
        changed();
    }
    bool eraseInputSelection() {
        auto [a,b]=inputSelection();inputAnchor.reset();
        if(a==b)return false;
        input.erase(a,b-a);cursor=a;return true;
    }
    void moveCursor(std::size_t pos,bool selecting=false) {
        clearOutputSelection();if(selecting){if(!inputAnchor)inputAnchor=cursor;}else inputAnchor.reset();
        cursor=std::min(pos,input.size());changed();
    }
    bool editing = false;
    TerminalEditor editor;
    std::string status;

    void changed() { ++revision; }
    void clear() { clearOutputSelection(); lines.assign(1, {}); chars=0; scroll=0; scrollX=0; changed(); }
    void trim() {
        std::size_t removed=0;
        while ((chars > maxChars || lines.size() > 50001) && lines.size()>1) {
            const auto n=lines.front().size()+1; removed+=n; chars-=n; lines.pop_front();
        }
        if (chars > maxChars) { auto& l=lines.front(); const auto n=chars-maxChars; l.erase(l.begin(),l.begin()+static_cast<std::ptrdiff_t>(n)); removed+=n; chars=maxChars; }
        if(removed) {
            auto adjust=[removed](auto& pos){if(pos)*pos=*pos>removed?*pos-removed:0;};
            adjust(outputAnchor);adjust(outputEnd);
        }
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
    template<class Emit> static void parseEach(std::string_view s, std::uint32_t base, bool rich, Emit emit) {
        std::vector<std::uint32_t> stack{base};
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
                if(rich && s.substr(i,p.first.size())==p.first) { emit(TerminalCell{p.second,stack.back()}); i+=p.first.size(); entity=true; break; }
            }
            if(entity) continue;
            unsigned char c=static_cast<unsigned char>(s[i++]);
            if(c>=128) { while(i<s.size()&&(static_cast<unsigned char>(s[i])&0xc0)==0x80) ++i; c='?'; }
            emit(TerminalCell{static_cast<char>(c),stack.back()});
        }
    }
    static TerminalLine parse(std::string_view s,std::uint32_t base=0,bool rich=true) {
        TerminalLine out;
        parseEach(s,base,rich,[&](TerminalCell c){out.push_back(c);});
        return out;
    }
    void append(std::string_view s, bool rich=false, std::uint32_t colour=0) {
        const bool hold=scroll>0||outputDragging||hasSelection();
        const int oldMax=hold?maxScroll():0;
        std::size_t count=0;
        auto emit=[&](TerminalCell c){put(c.ch,c.colour);if(++count%4096==0)trim();};
        if(rich)parseEach(s,colour,true,emit);
        else for(char c:s)emit({c,colour});
        trim();
        if(hold){const int newMax=maxScroll();scroll=std::clamp(scroll+newMax-oldMax,0,newMax);}
        else scroll=0;
        changed();
    }
    void print(std::string_view s) { append(s,true); append("\n"); }
    bool setLine(int row, std::string_view s) {
        if(row<1||row>500||s.find_first_of("\r\n")!=s.npos) return false;
        clearOutputSelection();
        while(lines.size()<static_cast<std::size_t>(row)) { lines.emplace_back(); ++chars; }
        auto& l=lines[static_cast<std::size_t>(row-1)]; chars-=l.size(); l.clear();
        for(auto c:parse(s)) {
            if(c.ch=='\t'){const auto n=4;for(std::size_t i=0;i<n;++i)l.push_back({' ',c.colour});}
            else if(static_cast<unsigned char>(c.ch)>=32)l.push_back(c);
        }
        chars+=l.size();
        if(static_cast<std::size_t>(row)==lines.size()){lines.emplace_back();++chars;}
        trim(); if(scroll>0)scroll=std::min(scroll,maxScroll()); changed(); return true;
    }
    void insert(std::string_view s) {
        // Commands are UTF-8 bytes; newline submission is handled by paste().
        auto [a,b]=inputSelection();
        if(s.size()>20*1024*1024 || input.size()-(b-a)>20*1024*1024-s.size()) return;
        clearOutputSelection();eraseInputSelection();
        input.insert(cursor,s); cursor+=s.size(); scroll=0; changed();
    }
    void left(bool selecting=false){
        auto [a,b]=inputSelection();auto p=cursor;
        if(!selecting&&a!=b)p=a;else if(p){--p;while(p&&(static_cast<unsigned char>(input[p])&0xc0)==0x80)--p;}
        moveCursor(p,selecting);
    }
    void right(bool selecting=false){
        auto [a,b]=inputSelection();auto p=cursor;
        if(!selecting&&a!=b)p=b;else if(p<input.size()){++p;while(p<input.size()&&(static_cast<unsigned char>(input[p])&0xc0)==0x80)++p;}
        moveCursor(p,selecting);
    }
    void backspace(){clearOutputSelection();if(!eraseInputSelection()){auto old=cursor;left();input.erase(cursor,old-cursor);}changed();}
    void eraseNext(){clearOutputSelection();if(!eraseInputSelection()){auto old=cursor;right();input.erase(old,cursor-old);cursor=old;}changed();}
    static std::string asciiLower(std::string_view text){
        std::string result(text);
        for(char& c:result)if(TerminalFont::isUpper(c))c=static_cast<char>(c-'A'+'a');
        return result;
    }
    static bool isEchoCommand(std::string_view text){
        const auto first=text.find_first_not_of(" \t\r\n");
        if(first==text.npos)return false;
        const auto end=text.find_first_of(" \t\r\n",first);
        return asciiLower(text.substr(first,end==text.npos?text.npos:end-first))=="echo";
    }
    void submit(bool shellCommand=true){
        clearOutputSelection();inputAnchor.reset();
        // Echo transcripts on the original shell render unmarked lowercase.
        // Do not fold raw Lua source, filenames, program arguments or input.
        append(prompt+" "+(shellCommand&&isEchoCommand(input)?asciiLower(input):input)+"\n");
        commands.push_back(input);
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
        if(!wrapOutput)return std::max(0,static_cast<int>(lines.size())-outputCapacity());
        for(const auto& l:lines) {
            if(l.empty()) ++count;
            else for(std::size_t i=0;i<l.size();i=wrapEnd(l,i))++count;
        }
        return std::max(0,count-outputCapacity());
    }
    void scrollBy(int amount){scroll=std::clamp(scroll+amount,0,maxScroll());changed();}
    void toggleOutputWrap(){
        wrapOutput=!wrapOutput;scroll=0;scrollX=0;clearOutputSelection();changed();
    }
    void paste(std::string_view s) { for(std::size_t i=0;i<s.size();) { auto end=s.find_first_of("\r\n",i); if(end==s.npos){insert(s.substr(i));break;} insert(s.substr(i,end-i));submit();i=end+1;if(s[end]=='\r'&&i<s.size()&&s[i]=='\n')++i; } }
    // Interactive clipboard paste never submits a command implicitly.
    void pasteClipboard(std::string_view s) {
        std::string text; text.reserve(std::min(s.size(),std::size_t(20*1024*1024)));
        if(s.size()>20*1024*1024)return;
        for(std::size_t i=0;i<s.size();++i){
            if(s[i]=='\r'||s[i]=='\n'){if(s[i]=='\r'&&i+1<s.size()&&s[i+1]=='\n')++i;text+=' ';}
            else if(s[i]=='\t')text+=' ';else if(s[i]!='\0')text+=s[i];
        }
        insert(text);
    }
    void browse(int direction) {
        if(history.empty())return;
        if(historyPos==history.size())draft=input;
        if(direction<0&&historyPos>0)--historyPos; else if(direction>0&&historyPos<history.size())++historyPos;
        clearOutputSelection();inputAnchor.reset();input=historyPos==history.size()?draft:history[historyPos];cursor=input.size();changed();
    }
    struct PromptView { TerminalLine line; int cursorColumn; int cursorX; std::vector<bool> selected; std::vector<std::size_t> positions; };
    PromptView promptView() const {
        const auto prefix=prompt+" ";
        const auto startByte=cursor>static_cast<std::size_t>(columns)*4?cursor-columns*4:0;
        auto start=startByte;
        while(start<cursor&&(static_cast<unsigned char>(input[start])&0xc0)==0x80)++start;
        const std::string head=start==0?prefix:std::string{};
        auto pre=parse(head+input.substr(start,cursor-start),0,false);
        auto line=parse(head,0,false);
        auto entered=parse(input.substr(start,std::min(input.size()-start,cursor-start+static_cast<std::size_t>(columns)*4)),0xffc0c0c0u,false);
        std::vector<bool> selected(line.size(),false);
        std::vector<std::size_t> positions(line.size(),start);
        auto [sa,sb]=inputSelection();auto pos=start;
        for(std::size_t j=0;j<entered.size();++j){positions.push_back(pos);selected.push_back(pos>=sa&&pos<sb);++pos;while(pos<input.size()&&(static_cast<unsigned char>(input[pos])&0xc0)==0x80)++pos;}
        positions.push_back(pos);
        line.insert(line.end(),entered.begin(),entered.end());
        int used=0; for(const auto& c:pre) used+=TerminalFont::advance(c.ch);
        std::size_t first=0;
        while(first<pre.size()&&used+TerminalFont::cursorWidth>TerminalFont::usable)used-=TerminalFont::advance(pre[first++].ch);
        if(first){const auto n=std::min(first,line.size());line.erase(line.begin(),line.begin()+static_cast<std::ptrdiff_t>(n));selected.erase(selected.begin(),selected.begin()+static_cast<std::ptrdiff_t>(n));positions.erase(positions.begin(),positions.begin()+static_cast<std::ptrdiff_t>(n));}
        int drawWidth=0;std::size_t end=0;while(end<line.size()&&drawWidth+TerminalFont::advance(line[end].ch)<=TerminalFont::usable){drawWidth+=TerminalFont::advance(line[end].ch);++end;}line.resize(end);
        selected.resize(end);positions.resize(end+1);return {std::move(line),static_cast<int>(pre.size()-first),TerminalFont::left+used,std::move(selected),std::move(positions)};
    }
    std::size_t inputAt(float x) const {
        const auto view=promptView();float dx=x*TerminalFont::subpixel-TerminalFont::left;int used=0;std::size_t col=0;
        for(const auto& c:view.line){const int adv=TerminalFont::advance(c.ch);if(dx<used+adv/2.0f)break;used+=adv;++col;}
        return view.positions[col];
    }
    struct VisibleRow { TerminalLine cells; std::size_t offset; };
    std::vector<VisibleRow> visibleRows() const {
        // Walk backward and copy only the on-screen logical/soft-wrapped rows.
        std::vector<VisibleRow> result;const int capacity=outputCapacity();result.reserve(capacity);
        std::vector<std::size_t> starts;
        int skip=scroll;
        std::size_t offset=chars+1;
        for(auto it=lines.rbegin();it!=lines.rend()&&result.size()<static_cast<std::size_t>(capacity);++it){
            const auto& l=*it;offset-=l.size()+1;
            starts.clear();starts.push_back(0);
            if(wrapOutput)for(std::size_t i=0;i<l.size();){i=wrapEnd(l,i);if(i<l.size())starts.push_back(i);}
            for(std::size_t j=starts.size();j>0&&result.size()<static_cast<std::size_t>(capacity);--j){
                if(skip>0){--skip;continue;}
                const auto a=starts[j-1],b=j<starts.size()?starts[j]:l.size();
                result.push_back({TerminalLine(l.begin()+static_cast<std::ptrdiff_t>(a),l.begin()+static_cast<std::ptrdiff_t>(b)),offset+a});
            }
        }
        std::reverse(result.begin(),result.end());return result;
    }
    int maxHorizontal(const std::vector<VisibleRow>& visible) const {
        if(wrapOutput)return 0;
        int width=0;
        for(const auto& row:visible) {
            int used=0;for(const auto& cell:row.cells)used+=TerminalFont::advance(cell.ch);
            width=std::max(width,used);
        }
        return std::max(0,(width-TerminalFont::usable)/TerminalFont::unit);
    }
    int horizontalOffset(const std::vector<VisibleRow>& visible) const {
        return scrollX>0?std::min(scrollX,maxHorizontal(visible))*TerminalFont::unit:0;
    }
    void scrollHorizontalBy(int amount) {
        const auto visible=visibleRows();
        scrollX=std::clamp(horizontalOffset(visible)/TerminalFont::unit+amount,0,maxHorizontal(visible));changed();
    }
    std::vector<TerminalLine> visible() const {
        std::vector<TerminalLine> result;for(auto& row:visibleRows())result.push_back(std::move(row.cells));return result;
    }
    // Same row/column geometry as the raster, including the optional status row.
    std::optional<std::size_t> outputAt(float x,float y,bool clamp=false) const {
        using namespace TerminalFont;
        auto v=visibleRows();const int statusRows=status.empty()?0:1;
        const int first=std::max(0,static_cast<int>(v.size())-(rows-1-statusRows));
        if(first>=static_cast<int>(v.size()))return std::nullopt;
        const float row=(y*subpixel-top)/lineStep-statusRows;
        if(!clamp&&(row<0||row>=static_cast<int>(v.size())-first))return std::nullopt;
        if(row<0)return v[first].offset;
        if(row>=static_cast<int>(v.size())-first)return v.back().offset+v.back().cells.size();
        const auto& r=v[first+static_cast<int>(row)];float dx=x*subpixel-TerminalFont::left+horizontalOffset(v);int used=0;std::size_t col=0;
        for(const auto& c:r.cells){int adv=advance(c.ch);if(dx<used+adv/2.0f)break;used+=adv;++col;}
        return r.offset+col;
    }
    void beginOutputSelection(std::size_t pos){inputAnchor.reset();outputAnchor=outputEnd=pos;outputDragging=true;changed();}
    void extendOutputSelection(std::size_t pos){if(outputAnchor){outputEnd=pos;changed();}}
};
