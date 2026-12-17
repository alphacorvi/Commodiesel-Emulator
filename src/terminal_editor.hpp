#pragma once
#include "terminal_font.hpp"
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <optional>

// Text editor keeps the original bytes (including lowercase) independently of display glyphs.
struct TerminalEditor {
    enum class Action { none, save, discard, saveQuit };
    static constexpr std::size_t maxBytes=20*1024*1024;
    static constexpr int firstY=20, visibleRows=(TerminalFont::height-firstY)*TerminalFont::unit/TerminalFont::lineStep;
    struct Row { std::size_t start,end; };
    std::string text,original,error;
    std::size_t cursor=0;
    std::optional<std::size_t> anchor;
    int scroll=0;
    bool confirm=false;
    Action action=Action::none;
    mutable std::vector<Row> rowCache;
    mutable bool rowsDirty=true;
    void invalidateRows(){rowsDirty=true;}
    bool dirty()const{return text!=original;}
    void open(std::string value){invalidateRows();text=std::move(value);original=text;if(text.empty()){std::string{}.swap(original);std::vector<Row>{}.swap(rowCache);}cursor=0;scroll=0;anchor.reset();confirm=false;error.clear();action=Action::none;}
    bool continuation(std::size_t i)const{return i<text.size()&&(static_cast<unsigned char>(text[i])&0xc0)==0x80;}
    std::size_t next(std::size_t i)const{if(i<text.size()){++i;while(continuation(i))++i;}return i;}
    std::size_t prev(std::size_t i)const{if(i){--i;while(i&&continuation(i))--i;}return i;}
    static int advance(char c){return c=='\t'?4*TerminalFont::advance(' '):TerminalFont::advance(static_cast<unsigned char>(c)>=128?'?':c);}
    const std::vector<Row>& rows()const{
        if(!rowsDirty)return rowCache;
        auto& r=rowCache;r.clear();std::size_t begin=0;int x=0;
        for(std::size_t i=0;i<text.size();){char c=text[i];if(c=='\n'){r.push_back({begin,i});begin=++i;x=0;continue;}
            const int a=c=='\r'?0:advance(c);if(x+a>TerminalFont::usable&&i>begin){r.push_back({begin,i});begin=i;x=0;}
            x+=a;i=next(i);
        }r.push_back({begin,text.size()});rowsDirty=false;return r;
    }
    std::size_t rowOf(const std::vector<Row>& r)const{
        auto it=std::upper_bound(r.begin(),r.end(),cursor,[](std::size_t pos,const Row& a){return pos<a.start;});
        return it==r.begin()?0:static_cast<std::size_t>(it-r.begin()-1);
    }
    int xAt(Row row,std::size_t pos)const{int x=0;for(auto i=row.start;i<std::min(pos,row.end);i=next(i))if(text[i]!='\r')x+=advance(text[i]);return x;}
    std::size_t posAt(Row row,int x)const{int p=0;auto i=row.start;while(i<row.end){int a=text[i]=='\r'?0:advance(text[i]);if(x<p+a/2)break;p+=a;i=next(i);}return i;}
    void ensureVisible(){const auto& r=rows();int row=static_cast<int>(rowOf(r));if(row<scroll)scroll=row;if(row>=scroll+visibleRows)scroll=row-visibleRows+1;scroll=std::clamp(scroll,0,std::max(0,static_cast<int>(r.size())-visibleRows));}
    void scrollBy(int delta){scroll=std::clamp(scroll+delta,0,std::max(0,static_cast<int>(rows().size())-visibleRows));}
    void move(std::size_t pos,bool selecting=false){if(selecting){if(!anchor)anchor=cursor;}else anchor.reset();cursor=std::min(pos,text.size());ensureVisible();}
    void vertical(int d,bool selecting=false){const auto& r=rows();auto i=rowOf(r);auto j=std::clamp(static_cast<int>(i)+d,0,static_cast<int>(r.size())-1);move(posAt(r[j],xAt(r[i],cursor)),selecting);}
    void home(bool selecting=false){const auto& r=rows();move(r[rowOf(r)].start,selecting);}
    void end(bool selecting=false){const auto& r=rows();move(r[rowOf(r)].end,selecting);}
    void click(int x,int y,bool selecting=false){const auto& r=rows();int row=std::clamp(scroll+std::max(0,(y-firstY)*TerminalFont::subpixel/TerminalFont::lineStep),0,static_cast<int>(r.size())-1);move(posAt(r[row],x*TerminalFont::subpixel-TerminalFont::left),selecting);}
    std::pair<std::size_t,std::size_t> selection()const{return anchor?std::pair<std::size_t,std::size_t>{std::min(*anchor,cursor),std::max(*anchor,cursor)}:std::pair<std::size_t,std::size_t>{cursor,cursor};}
    std::string selected()const{auto [a,b]=selection();return text.substr(a,b-a);}
    bool eraseSelection(){auto [a,b]=selection();anchor.reset();if(a==b)return false;text.erase(a,b-a);invalidateRows();cursor=a;return true;}
    void insert(std::string_view s){auto [a,b]=selection();if(s.size()>maxBytes||text.size()-(b-a)>maxBytes-s.size())return;eraseSelection();std::string v;v.reserve(s.size());for(std::size_t i=0;i<s.size();++i){if(s[i]=='\r'){if(i+1<s.size()&&s[i+1]=='\n')++i;v+='\n';}else if(s[i]!='\0')v+=s[i];}text.insert(cursor,v);invalidateRows();cursor+=v.size();error.clear();ensureVisible();}
    void backspace(){if(!eraseSelection()&&cursor){auto p=prev(cursor);text.erase(p,cursor-p);invalidateRows();cursor=p;}ensureVisible();}
    void del(){if(!eraseSelection()&&cursor<text.size()){text.erase(cursor,next(cursor)-cursor);invalidateRows();}ensureVisible();}
    void selectAll(){anchor=0;cursor=text.size();ensureVisible();}
    void requestExit(){if(dirty())confirm=true;else action=Action::discard;}
};
