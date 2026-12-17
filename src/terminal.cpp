#include "terminal.hpp"
#include "bindings.hpp"
#include "palette.hpp"
#include "terminal_pixels.hpp"
#include <array>
#include <cmath>
#include <iostream>

namespace {
using namespace TerminalPixels;
std::uint32_t foreground(const Runtime& rt) { return rt.render.textcolour?PaletteIndexToARGB(rt.render.textcolour):green; }
std::uint32_t background(const Runtime& rt,bool overlay) {
    return (!overlay&&rt.render.textbg<=1)?0xff0f0f0fu:(rt.render.textbg?PaletteIndexToARGB(rt.render.textbg):0u);
}
// Housing dimensions are fixed in window units, not derived from text scale.
// Keep the CRT opening independent from the aspect-fitted text raster.
struct TerminalLayout { SDL_FRect opening, screen; float bevel; };
TerminalLayout terminalLayout(int w,int h,float density) {
    const float left=90.0f*density, top=73.0f*density, bottom=119.0f*density;
    const SDL_FRect opening{left,top,w-2*left,h-top-bottom};
    if(opening.w<=0||opening.h<=0)return {};
    const float scale=std::min(opening.w/W,opening.h/H);
    const SDL_FRect screen{opening.x+(opening.w-W*scale)*.5f,
                           opening.y+(opening.h-H*scale)*.5f,W*scale,H*scale};
    return {opening,screen,21.0f*density};
}
void fillTexture(Runtime& rt,SDL_Texture* texture,std::uint32_t fg,std::uint32_t bg,bool blink,bool editor=true) {
    const auto pixels=TerminalPixels::raster(rt.terminal,fg,bg,blink,editor);
    SDL_UpdateTexture(texture,nullptr,pixels.data(),textureW*static_cast<int>(sizeof(std::uint32_t)));
}
SDL_Texture* makeTexture(SDL_Renderer* renderer,bool overlay) {
    auto* t=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,textureW,textureH);
    if(t) { SDL_SetTextureScaleMode(t,SDL_SCALEMODE_NEAREST); SDL_SetTextureBlendMode(t,overlay?SDL_BLENDMODE_BLEND:SDL_BLENDMODE_NONE); }
    return t;
}
}
std::streamsize TerminalStream::xsputn(const char* s,std::streamsize n) {
    if(n>0) model.append(std::string_view(s,static_cast<std::size_t>(n)),false,colour);
    if(mirror)mirror->sputn(s,n);
    return n;
}
TerminalStream::int_type TerminalStream::overflow(int_type c) { if(!traits_type::eq_int_type(c,traits_type::eof())) { char ch=traits_type::to_char_type(c);xsputn(&ch,1); } return traits_type::not_eof(c); }
int TerminalStream::sync(){return mirror?mirror->pubsync():0;}
void TerminalStream::writeRich(std::string_view text) {
    model.print(text);
    if(mirror) {mirror->sputn(text.data(),static_cast<std::streamsize>(text.size()));mirror->sputc('\n');mirror->pubsync();}
}
void TerminalPrint(Runtime& rt,std::string_view text) {
    if(rt.headless_console) {
        if(auto* stream=dynamic_cast<TerminalStream*>(std::cout.rdbuf())) {stream->writeRich(text);return;}
    }
    rt.terminal.print(text);
}
bool OpenTerminal(Runtime& rt) {
    auto& d=rt.terminalDisplay;
    d.window=SDL_CreateWindow("Commodiesel", 1080, 930, SDL_WINDOW_RESIZABLE);
    if(!d.window)return false;
    SDL_SetWindowMinimumSize(d.window,360,320);
    d.renderer=SDL_CreateRenderer(d.window,nullptr);
    if(!d.renderer)d.renderer=SDL_CreateRenderer(d.window,"software");
    if(!d.renderer){CloseTerminal(rt);return false;}
    SDL_SetRenderVSync(d.renderer,0); d.texture=makeTexture(d.renderer,false);
    if(!d.texture){CloseTerminal(rt);return false;}
    SDL_StartTextInput(d.window); return true;
}
void CloseTerminal(Runtime& rt) {
    auto& d=rt.terminalDisplay;
    if(d.window)SDL_StopTextInput(d.window);
    if(d.texture)SDL_DestroyTexture(d.texture);
    if(d.renderer)SDL_DestroyRenderer(d.renderer);
    if(d.window)SDL_DestroyWindow(d.window);
    d.texture=nullptr;d.renderer=nullptr;d.window=nullptr;
}
void DropTerminalOverlay(Runtime& rt) {
    auto& d=rt.terminalDisplay; if(d.overlay)SDL_DestroyTexture(d.overlay);d.overlay=nullptr;d.overlayRevision=0;
}
void DrawTerminal(Runtime& rt) {
    auto& d=rt.terminalDisplay;if(!d.renderer||!d.texture)return;
    const auto fg=foreground(rt),bg=background(rt,false);const bool blink=(SDL_GetTicks()/500)%2==0;
    bool dirty=d.revision!=rt.terminal.revision||fg!=d.fg||bg!=d.bg||blink!=d.blink;
    if(!dirty&&!d.redraw)return;
    if(dirty){fillTexture(rt,d.texture,fg,bg,blink);d.revision=rt.terminal.revision;d.fg=fg;d.bg=bg;d.blink=blink;}
    int w=0,h=0;if(!SDL_GetRenderOutputSize(d.renderer,&w,&h)||w<=0||h<=0)return;
    int ww=0,wh=0;
    float density=1.0f;
    if(SDL_GetWindowSize(d.window,&ww,&wh)&&ww>0&&wh>0)
        density=std::min(static_cast<float>(w)/ww,static_cast<float>(h)/wh);
    const auto layout=terminalLayout(w,h,density);
    if(layout.screen.w<=0||layout.screen.h<=0)return;
    const auto dst=layout.screen;
    d.screen=dst; // Mouse input must map to the raster, not its letterbox.
    SDL_SetRenderDrawColor(d.renderer,67,71,82,255);SDL_RenderClear(d.renderer);
    const auto& opening=layout.opening;
    const float x=opening.x,y=opening.y,r=x+opening.w,b=y+opening.h;
    auto quad=[&](SDL_FPoint a,SDL_FPoint bb,SDL_FPoint c,SDL_FPoint dd,SDL_FColor colour) {
        SDL_Vertex vertices[4]{{a,colour,{}},{bb,colour,{}},{c,colour,{}},{dd,colour,{}}};
        const int indices[6]{0,1,2,0,2,3};
        SDL_RenderGeometry(d.renderer,nullptr,vertices,4,indices,6);
    };
    // Beveled CRT housing, with angled dark inner rim and heavier lower housing.
    const float bevel=layout.bevel;
    quad({0,0},{static_cast<float>(w),0},{r+bevel,y-bevel},{x-bevel,y-bevel},{.35f,.37f,.41f,1});
    quad({0,0},{x-bevel,y-bevel},{x-bevel,b+bevel},{0,static_cast<float>(h)},{.20f,.23f,.28f,1});
    quad({r+bevel,y-bevel},{static_cast<float>(w),0},{static_cast<float>(w),static_cast<float>(h)},{r+bevel,b+bevel},{.29f,.31f,.35f,1});
    quad({0,static_cast<float>(h)},{x-bevel,b+bevel},{r+bevel,b+bevel},{static_cast<float>(w),static_cast<float>(h)},{.26f,.28f,.32f,1});
    quad({x-bevel,y-bevel},{r+bevel,y-bevel},{r,y},{x,y},{.08f,.09f,.11f,1});
    quad({x-bevel,y-bevel},{x,y},{x,b},{x-bevel,b+bevel},{.17f,.19f,.22f,1});
    quad({r,y},{r+bevel,y-bevel},{r+bevel,b+bevel},{r,b},{.09f,.10f,.12f,1});
    quad({x,b},{r,b},{r+bevel,b+bevel},{x-bevel,b+bevel},{.34f,.36f,.40f,1});
    // Any unused area inside the opening is dark, not additional housing.
    SDL_SetRenderDrawColor(d.renderer,15,15,15,255);
    SDL_RenderFillRect(d.renderer,&opening);
    SDL_RenderTexture(d.renderer,d.texture,nullptr,&dst);SDL_RenderPresent(d.renderer);d.redraw=false;
}
void DrawTerminalOverlay(Runtime& rt,const SDL_FRect& screen) {
    if(!rt.render.text||!rt.renderer)return;
    auto& d=rt.terminalDisplay; if(!d.overlay)d.overlay=makeTexture(rt.renderer,true);if(!d.overlay)return;
    const auto fg=foreground(rt),bg=background(rt,true);const bool blink=(SDL_GetTicks()/500)%2==0;
    if(d.overlayRevision!=rt.terminal.revision||d.overlayFg!=fg||d.overlayBg!=bg||d.overlayBlink!=blink) {
        fillTexture(rt,d.overlay,fg,bg,blink,false);d.overlayRevision=rt.terminal.revision;d.overlayFg=fg;d.overlayBg=bg;d.overlayBlink=blink;
    }
    SDL_RenderTexture(rt.renderer,d.overlay,nullptr,&screen);
}
// Window coordinates -> fixed logical text raster (also works on HiDPI).
static bool terminalPoint(TerminalDisplay& d,float x,float y,float& xx,float& yy){
    int ww=0,wh=0,rw=0,rh=0;
    if(!SDL_GetWindowSize(d.window,&ww,&wh)||!SDL_GetRenderOutputSize(d.renderer,&rw,&rh)||ww<=0||wh<=0||d.screen.w<=0||d.screen.h<=0)return false;
    xx=(x*rw/ww-d.screen.x)*W/d.screen.w; yy=(y*rh/wh-d.screen.y)*H/d.screen.h;return true;
}
bool HandleTerminalEvent(Runtime& rt,const SDL_Event& e) {
    auto& d=rt.terminalDisplay;if(!d.window)return false;const auto id=SDL_GetWindowID(d.window);auto& m=rt.terminal;
    if(e.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED&&e.window.windowID==id){rt.running=false;rt.stop_script_requested=true;return true;}
    if(e.type>=SDL_EVENT_WINDOW_FIRST&&e.type<=SDL_EVENT_WINDOW_LAST&&e.window.windowID==id){if(e.type==SDL_EVENT_WINDOW_FOCUS_LOST){m.outputDragging=false;d.inputDragging=false;SDL_CaptureMouse(false);}d.redraw=true;return true;}
    if(m.editing&&!rt.headless_console){
        auto& ed=m.editor;using A=TerminalEditor::Action;
        if(e.type==SDL_EVENT_TEXT_INPUT&&e.text.windowID==id){if(!ed.confirm&&e.text.text)ed.insert(e.text.text);m.changed();return true;}
        if(e.type==SDL_EVENT_MOUSE_WHEEL&&e.wheel.windowID==id){if(!ed.confirm)ed.scrollBy(-static_cast<int>(e.wheel.y*3));m.changed();return true;}
        if(e.type==SDL_EVENT_MOUSE_MOTION&&e.motion.windowID==id&&(e.motion.state&SDL_BUTTON_LMASK)&&!ed.confirm){
            float xx,yy;if(terminalPoint(d,e.motion.x,e.motion.y,xx,yy)&&xx>=0&&xx<W&&yy>=TerminalEditor::firstY&&yy<H){ed.click(static_cast<int>(xx),static_cast<int>(yy),true);m.changed();}return true;
        }
        if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.windowID==id){
            if(e.button.button!=SDL_BUTTON_LEFT)return true;
            int ww=0,wh=0,rw=0,rh=0;SDL_GetWindowSize(d.window,&ww,&wh);SDL_GetRenderOutputSize(d.renderer,&rw,&rh);
            if(ww>0&&wh>0&&d.screen.w>0&&d.screen.h>0){
                float xx=(e.button.x*rw/ww-d.screen.x)*W/d.screen.w,yy=(e.button.y*rh/wh-d.screen.y)*H/d.screen.h;
                auto hit=[&](int x,int y,int w,int h){return xx>=x&&xx<x+w&&yy>=y&&yy<y+h;};
                if(ed.confirm){if(hit(82,134,60,18))ed.action=A::discard;else if(hit(157,134,60,18))ed.action=A::saveQuit;}
                else if(hit(207,0,45,17))ed.requestExit();else if(hit(255,0,45,17))ed.action=A::save;
                else if(hit(0,TerminalEditor::firstY,W,H-TerminalEditor::firstY))ed.click(static_cast<int>(xx),static_cast<int>(yy),(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);
            }m.changed();return true;
        }
        if((e.type==SDL_EVENT_KEY_DOWN||e.type==SDL_EVENT_KEY_UP)&&e.key.windowID==id){
            if(e.type==SDL_EVENT_KEY_UP)return true;
            bool ctrl=(e.key.mod&SDL_KMOD_CTRL)!=0,shift=(e.key.mod&SDL_KMOD_SHIFT)!=0;
            if(e.key.key==SDLK_ESCAPE&&e.key.repeat)return true;
            if(ed.confirm){if(e.key.key==SDLK_ESCAPE)ed.confirm=false;else if(ctrl&&e.key.key=='s')ed.action=A::saveQuit;m.changed();return true;}
            if(ctrl&&e.key.key=='s')ed.action=A::save;
            else if(ctrl&&e.key.key=='a')ed.selectAll();
            else if(ctrl&&(e.key.key=='c'||e.key.key=='x')){
                auto text=ed.selected();
                if(!text.empty()){SDL_SetClipboardText(text.c_str());if(e.key.key=='x')ed.eraseSelection();}
                else if(e.key.key=='c'&&!shift&&!e.key.repeat&&rt.L&&!rt.stop_script_requested){rt.stop_script_requested=true;rt.stop_script_message="stopped";}
            }
            else if(ctrl&&e.key.key=='v'){if(char* text=SDL_GetClipboardText()){ed.insert(text);SDL_free(text);}}
            else switch(e.key.key){
                case SDLK_ESCAPE:ed.confirm=true;break;
                case SDLK_RETURN:case SDLK_KP_ENTER:ed.insert("\n");break;case SDLK_TAB:ed.insert("\t");break;
                case SDLK_BACKSPACE:ed.backspace();break;case SDLK_DELETE:ed.del();break;
                case SDLK_LEFT:ed.move(ed.prev(ed.cursor),shift);break;case SDLK_RIGHT:ed.move(ed.next(ed.cursor),shift);break;
                case SDLK_UP:ed.vertical(-1,shift);break;case SDLK_DOWN:ed.vertical(1,shift);break;
                case SDLK_HOME:if(ctrl)ed.move(0,shift);else ed.home(shift);break;
                case SDLK_END:if(ctrl)ed.move(ed.text.size(),shift);else ed.end(shift);break;
                case SDLK_PAGEUP:ed.vertical(-TerminalEditor::visibleRows,shift);break;
                case SDLK_PAGEDOWN:ed.vertical(TerminalEditor::visibleRows,shift);break;
                default:break;
            }m.changed();return true;
        }
    }
    if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.windowID==id){
        float x,y;if(!terminalPoint(d,e.button.x,e.button.y,x,y))return true;
        if(e.button.button==SDL_BUTTON_LEFT){
            if(x>=0&&x<W&&y>=0&&y<H){
                if(y>=TerminalFont::promptY/TerminalFont::unit-1){m.moveCursor(m.inputAt(x),(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);d.inputDragging=true;}
                else if(auto pos=m.outputAt(x,y,true)){m.beginOutputSelection(*pos);d.inputDragging=false;}
                else {m.clearOutputSelection();m.inputAnchor.reset();m.changed();}
                if(m.outputDragging||d.inputDragging)SDL_CaptureMouse(true);
            }
        }
        return true;
    }
    if(e.type==SDL_EVENT_MOUSE_MOTION&&e.motion.windowID==id&&(m.outputDragging||d.inputDragging)){
        float x,y;if(terminalPoint(d,e.motion.x,e.motion.y,x,y)){
            if(d.inputDragging)m.moveCursor(m.inputAt(x),true);
            else if(auto pos=m.outputAt(x,y,true))m.extendOutputSelection(*pos);
        }
        return true;
    }
    if(e.type==SDL_EVENT_MOUSE_BUTTON_UP&&e.button.windowID==id&&e.button.button==SDL_BUTTON_LEFT){
        float x,y;if(terminalPoint(d,e.button.x,e.button.y,x,y)){
            if(d.inputDragging)m.moveCursor(m.inputAt(x),true);
            else if(m.outputDragging)if(auto pos=m.outputAt(x,y,true))m.extendOutputSelection(*pos);
        }
        m.outputDragging=false;d.inputDragging=false;SDL_CaptureMouse(false);
        return true;
    }
    if(e.type==SDL_EVENT_TEXT_INPUT&&e.text.windowID==id){if(e.text.text)m.insert(e.text.text);return true;}
    if(e.type==SDL_EVENT_MOUSE_WHEEL&&e.wheel.windowID==id){
        if((SDL_GetModState()&SDL_KMOD_SHIFT)!=0)m.scrollHorizontalBy(static_cast<int>(-e.wheel.y*24));
        else if(e.wheel.x!=0)m.scrollHorizontalBy(static_cast<int>(e.wheel.x*24));
        else m.scrollBy(static_cast<int>(e.wheel.y*3));
        return true;
    }
    if((e.type!=SDL_EVENT_KEY_DOWN&&e.type!=SDL_EVENT_KEY_UP)||e.key.windowID!=id)return false;
    if(e.type==SDL_EVENT_KEY_UP)return true;
    const bool ctrl=(e.key.mod&SDL_KMOD_CTRL)!=0, shift=(e.key.mod&SDL_KMOD_SHIFT)!=0;
    auto copy=[&](bool all=false){const auto text=all?m.plainText():m.selectedText();SDL_SetClipboardText(text.c_str());};
    if(ctrl&&e.key.key=='c') {
        if(m.hasSelection())copy();
        else if(shift)copy(true);
        else if(!e.key.repeat&&rt.L&&!rt.stop_script_requested){rt.stop_script_requested=true;rt.stop_script_message="stopped";}
        return true;
    }
    if(ctrl&&e.key.key=='v'){if(char* text=SDL_GetClipboardText()){m.pasteClipboard(text);SDL_free(text);}return true;}
    if(ctrl&&e.key.key=='a'){m.selectAll();return true;}
    if(ctrl&&e.key.key=='w'){if(!e.key.repeat)m.toggleOutputWrap();return true;}
    if(ctrl&&e.key.key=='x'){auto [a,b]=m.inputSelection();if(a!=b){copy();m.eraseInputSelection();m.changed();}return true;}
    if(e.key.key==SDLK_ESCAPE){
        // A held Escape must not close the shell after stopping a script.
        if(e.key.repeat)return true;
        m.clearOutputSelection();m.inputAnchor.reset();m.changed();
        if(rt.L){if(!rt.stop_script_requested){rt.stop_script_requested=true;rt.stop_script_message="stopped";}}
        else rt.running=false;
        return true;
    }
    switch(e.key.key){
    case SDLK_RETURN:case SDLK_KP_ENTER:m.submit(!rt.input_waiter);break;
    case SDLK_BACKSPACE:m.backspace();break;case SDLK_DELETE:m.eraseNext();break;
    case SDLK_LEFT:m.left(shift);break;case SDLK_RIGHT:m.right(shift);break;
    case SDLK_HOME:m.moveCursor(0,shift);break;case SDLK_END:m.moveCursor(m.input.size(),shift);break;
    case SDLK_UP:if(!m.editing)m.browse(-1);break;case SDLK_DOWN:if(!m.editing)m.browse(1);break;
    case SDLK_PAGEUP:m.scrollBy(TerminalModel::rows-1);break;
    case SDLK_PAGEDOWN:m.scrollBy(1-TerminalModel::rows);break;
    case SDLK_F10:if(rt.L&&!rt.stop_script_requested){rt.stop_script_requested=true;rt.stop_script_message="stopped";}break;
    case SDLK_F11:SDL_SetWindowFullscreen(d.window,(SDL_GetWindowFlags(d.window)&SDL_WINDOW_FULLSCREEN)==0);break;
    default:break;
    }return true;
}
