#pragma once
#include "terminal_model.hpp"
namespace TerminalPixels {
inline constexpr int W=TerminalFont::width, H=TerminalFont::height;
inline constexpr std::uint32_t green=0xff00ff00u;
static_assert(W==300&&H==246);
using TerminalFont::glyph;
// One bitmap dot is one actual text pixel. Integer glyph advances
// keep every gap consistent on the 300x246 raster.
inline void rasterGlyph(std::vector<std::uint32_t>& pixels,int x,int y,char c,std::uint32_t colour) {
    if(c==' ')return;
    using namespace TerminalFont;
    const auto g=glyph(c);
    const int px=(x+subpixel/2)/subpixel,py=(y+subpixel/2)/subpixel;
    auto dot=[&](int dx,int dy){
        const int xx=px+dx,yy=py+dy;
        if(xx>=0&&xx<W&&yy>=0&&yy<H)pixels[static_cast<std::size_t>(yy)*W+xx]=colour;
    };
    if(c=='|')for(int r=-1;r<6;++r)dot(0,r);
    else if(c=='_')for(int k=0;k<g.width;++k)dot(k,6);
    else {
        for(int r=0;r<5;++r)for(int k=0;k<g.width;++k)
            if(g.rows[r]&(1u<<(g.width-1-k)))dot(k,r);
        if(c>='A'&&c<='Z')for(int k=0;k<g.width;++k)dot(k,6);
        if(c==',')dot(0,5);
    }
}
inline void rasterLine(std::vector<std::uint32_t>& pixels,const TerminalLine& line,int y,std::uint32_t fg,int x=TerminalFont::left) {
    for(const auto& cell:line) {
        if(x+TerminalFont::advance(cell.ch)>W*TerminalFont::subpixel)break;
        rasterGlyph(pixels,x,y,cell.ch,cell.colour?cell.colour:fg);
        x+=TerminalFont::advance(cell.ch);
    }
}
inline void rect(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::uint32_t c){
    for(int yy=std::max(0,y);yy<std::min(H,y+h);++yy)for(int xx=std::max(0,x);xx<std::min(W,x+w);++xx)p[yy*W+xx]=c;
}
inline void outline(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::uint32_t c){rect(p,x,y,w,1,c);rect(p,x,y+h-1,w,1,c);rect(p,x,y,1,h,c);rect(p,x+w-1,y,1,h,c);}
inline int measure(std::string_view s){int n=0;for(char c:s)n+=TerminalFont::advance(c);return n;}
inline void label(std::vector<std::uint32_t>& p,std::string_view s,int center,int y,std::uint32_t c){rasterLine(p,TerminalModel::parse(s,c,false),y*TerminalFont::subpixel,c,center*TerminalFont::subpixel-measure(s)/2);}
inline void button(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::string_view title,std::uint32_t c){outline(p,x,y,w,h,c);label(p,title,x+w/2,y+(h-5)/2,c);}
inline std::vector<std::uint32_t> editorRaster(const TerminalEditor& e,bool blink){
    using namespace TerminalFont;
    constexpr std::uint32_t bg=0xff0f0f0fu,white=0xffeeeeeeu,red=0xffff1616u;
    std::vector<std::uint32_t> p(W*H,bg);
    button(p,207,0,45,17,"exit",red);button(p,255,0,45,17,"save",green);
    const auto& rows=e.rows();const auto selected=e.selection();
    for(int r=0;r<TerminalEditor::visibleRows&&e.scroll+r<static_cast<int>(rows.size());++r){
        const auto row=rows[e.scroll+r];int y=TerminalEditor::firstY*subpixel+r*lineStep,x=left;
        for(auto i=row.start;i<row.end;i=e.next(i)){
            char c=e.text[i];if(c=='\r')continue;int adv=TerminalEditor::advance(c);
            if(i>=selected.first&&i<selected.second)rect(p,x/subpixel,y/subpixel,std::max(1,adv/subpixel),7,0xff454545u);
            if(c!='\t')rasterGlyph(p,x,y,static_cast<unsigned char>(c)>=128?'?':c,white);
            x+=adv;
        }
        if(blink&&e.rowOf(rows)==static_cast<std::size_t>(e.scroll+r))rect(p,(left+e.xAt(row,e.cursor))/subpixel,y/subpixel-1,1,8,white);
    }
    if(!e.error.empty()){rect(p,0,H-9,W,9,bg);rasterLine(p,TerminalModel::parse(e.error,red,false),(H-7)*subpixel,red);}
    if(e.confirm){rect(p,74,85,152,76,bg);outline(p,74,85,152,76,white);label(p,"are you sure you want to close",150,99,white);label(p,"without saving?",150,108,white);button(p,82,134,60,18,"exit",red);button(p,157,134,60,18,"save & quit",green);}
    return p;
}
inline std::vector<std::uint32_t> raster(const TerminalModel& model,std::uint32_t fg,std::uint32_t bg,bool blink,bool includeEditor=true) {
    if(includeEditor&&model.editing)return editorRaster(model.editor,blink);
    using namespace TerminalFont;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(W*H),bg);
    const auto visible=model.visibleRows();
    const int statusRows=model.status.empty()?0:1;
    if(statusRows)rasterLine(pixels,TerminalModel::parse(model.status,0,false),top,fg);
    const int first=std::max(0,static_cast<int>(visible.size())-(TerminalModel::rows-1-statusRows));
    const auto [sa,sb]=model.outputSelection();
    for(int row=first;row<static_cast<int>(visible.size());++row){
        const auto& r=visible[row];const int y=top+(row-first+statusRows)*lineStep;int x=left;
        for(std::size_t i=0;i<r.cells.size();++i){const int adv=advance(r.cells[i].ch);
            if(includeEditor&&r.offset+i>=sa&&r.offset+i<sb)rect(pixels,x/subpixel,y/subpixel,adv/subpixel,8,0xff35516au);
            x+=adv;
        }
        rasterLine(pixels,r.cells,y,fg);
    }
    const auto view=model.promptView();
    constexpr int promptY=(H-6)*subpixel;
    if(includeEditor){int x=left;for(std::size_t i=0;i<view.line.size();++i){int adv=advance(view.line[i].ch);if(view.selected[i])rect(pixels,x/subpixel,promptY/subpixel,adv/subpixel,6,0xff35516au);x+=adv;}}
    rasterLine(pixels,view.line,promptY,fg);
    if(blink) {
        const int x=view.cursorX/subpixel,y=H-2;
        for(int k=0;k<4&&x+k<W;++k)pixels[y*W+x+k]=0xffc0c0c0u;
    }
    return pixels;
}
} // namespace TerminalPixels
