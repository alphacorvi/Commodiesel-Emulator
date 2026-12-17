#pragma once
#include "terminal_model.hpp"
namespace TerminalPixels {
inline constexpr int W=TerminalFont::width, H=TerminalFont::height;
// Keep all geometry and hit-testing at 300x246 logical pixels. An internal
// two-sample vertical texture permits a thinner underline without changing
// the guest resolution, letter size, cursor positions or graphics VRAM.
inline constexpr int verticalSamples=2, textureW=W, textureH=H*verticalSamples;
inline constexpr std::uint32_t green=0xff00ff00u;
static_assert(W==300&&H==246);
using TerminalFont::glyph;
// One bitmap dot is one actual text pixel. Integer glyph advances
// keep every gap consistent on the 300x246 raster.
inline void rasterGlyph(std::vector<std::uint32_t>& pixels,int x,int y,char c,std::uint32_t colour,
                        int clipLeft=0,int clipRight=W) {
    if(c==' ')return;
    using namespace TerminalFont;
    const auto g=glyph(c);
    const int rounded=x+subpixel/2;
    const int px=rounded/subpixel-(rounded<0&&rounded%subpixel!=0),py=y/subpixel;
    auto sample=[&](int dx,int dy,int sampleCount){
        const int xx=px+dx,yy=py+dy;
        if(xx<clipLeft||xx>=clipRight||xx<0||xx>=W||yy<0||yy>=H)return;
        const auto offset=static_cast<std::size_t>(yy)*verticalSamples*W+xx;
        for(int j=0;j<sampleCount;++j)pixels[offset+j*W]=colour;
    };
    auto dot=[&](int dx,int dy){sample(dx,dy,verticalSamples);};
    if(c=='|')for(int r=-1;r<6;++r)dot(0,r);
    else if(c=='_')for(int k=0;k<g.width;++k)dot(k,underlineRow);
    else {
        for(int r=0;r<5;++r)for(int k=0;k<g.width;++k)
            if(g.rows[r]&(1u<<(g.width-1-k)))dot(k,r);
        // Extend one logical pixel on both sides, so neighboring capitals
        // meet across the two-column gap. Draw only half a logical pixel
        // vertically. Lowercase, digits and punctuation remain unmarked.
        if(isUpper(c))for(int k=-1;k<=g.width;++k)sample(k,underlineRow,1);
        if(c==',')dot(0,5);
    }
}
inline void rasterLine(std::vector<std::uint32_t>& pixels,const TerminalLine& line,int y,std::uint32_t fg,int x=TerminalFont::left) {
    using namespace TerminalFont;
    const int clipLeft=x<left?left/unit:std::max(0,left/unit-1),clipRight=W-right/unit;
    for(std::size_t i=0;i<line.size();++i) {
        const auto& cell=line[i];const int adv=advance(cell.ch);
        if(x>clipRight*unit)break;
        if(x+adv>=clipLeft*unit) {
            rasterGlyph(pixels,x,y,cell.ch,cell.colour?cell.colour:fg,clipLeft,clipRight);
        }
        x+=adv;
    }
}
inline void rect(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::uint32_t c){
    for(int yy=std::max(0,y)*verticalSamples;yy<std::min(H,y+h)*verticalSamples;++yy)
        for(int xx=std::max(0,x);xx<std::min(W,x+w);++xx)p[yy*W+xx]=c;
}
inline void outline(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::uint32_t c){rect(p,x,y,w,1,c);rect(p,x,y+h-1,w,1,c);rect(p,x,y,1,h,c);rect(p,x+w-1,y,1,h,c);}
inline int measure(std::string_view s){int n=0;for(char c:s)n+=TerminalFont::advance(c);return n;}
inline void label(std::vector<std::uint32_t>& p,std::string_view s,int center,int y,std::uint32_t c){rasterLine(p,TerminalModel::parse(s,c,false),y*TerminalFont::subpixel,c,center*TerminalFont::subpixel-measure(s)/2);}
inline void button(std::vector<std::uint32_t>& p,int x,int y,int w,int h,std::string_view title,std::uint32_t c){outline(p,x,y,w,h,c);label(p,title,x+w/2,y+(h-5)/2,c);}
inline std::vector<std::uint32_t> editorRaster(const TerminalEditor& e,bool blink){
    using namespace TerminalFont;
    constexpr std::uint32_t bg=0xff0f0f0fu,white=0xffeeeeeeu,red=0xffff1616u;
    std::vector<std::uint32_t> p(textureW*textureH,bg);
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
    if(!e.error.empty()){rect(p,0,H-9,W,9,bg);rasterLine(p,TerminalModel::parse(e.error,red,false),(H-cellHeight)*subpixel,red);}
    if(e.confirm){rect(p,74,85,152,76,bg);outline(p,74,85,152,76,white);label(p,"are you sure you want to close",150,99,white);label(p,"without saving?",150,108,white);button(p,82,134,60,18,"exit",red);button(p,157,134,60,18,"save & quit",green);}
    return p;
}
inline std::vector<std::uint32_t> raster(const TerminalModel& model,std::uint32_t fg,std::uint32_t bg,bool blink,bool includeEditor=true) {
    if(includeEditor&&model.editing)return editorRaster(model.editor,blink);
    using namespace TerminalFont;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(textureW*textureH),bg);
    const auto visible=model.visibleRows();
    const int statusRows=model.status.empty()?0:1;
    if(statusRows)rasterLine(pixels,TerminalModel::parse(model.status,0,false),top,fg);
    const int first=std::max(0,static_cast<int>(visible.size())-(TerminalModel::rows-1-statusRows));
    const auto [sa,sb]=model.outputSelection();
    const int pan=model.horizontalOffset(visible);
    for(int row=first;row<static_cast<int>(visible.size());++row){
        const auto& r=visible[row];const int y=top+(row-first+statusRows)*lineStep;int x=left-pan;
        for(std::size_t i=0;i<r.cells.size();++i){const int adv=advance(r.cells[i].ch);
            if(includeEditor&&r.offset+i>=sa&&r.offset+i<sb){
                const int l=std::max(left/unit,x/unit),rightEdge=std::min(W-right/unit,(x+adv)/unit);
                rect(pixels,l,y/unit,std::max(0,rightEdge-l),cellHeight+1,0xff35516au);
            }
            x+=adv;
        }
        rasterLine(pixels,r.cells,y,fg,left-pan);
    }
    const auto view=model.promptView();
    if(includeEditor){int x=left;for(std::size_t i=0;i<view.line.size();++i){int adv=advance(view.line[i].ch);if(view.selected[i])rect(pixels,x/subpixel,promptY/subpixel,adv/subpixel,cellHeight,0xff35516au);x+=adv;}}
    rasterLine(pixels,view.line,promptY,fg);
    if(blink) {
        const int x=view.cursorX/subpixel,y=H-2;
        rect(pixels,x,y,4,1,0xffc0c0c0u);
    }
    return pixels;
}
} // namespace TerminalPixels
