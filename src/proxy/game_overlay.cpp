

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <objidl.h>
#include <gdiplus.h>
#include "rf/game_overlay.hpp"
#include "rf/borderless_window.hpp"
#include "rf/cheat_reason_log.hpp"
#include "rf/overlay_controls.hpp"
#include <array>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <string>
#include <cmath>
namespace rf::overlay {
namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT Width=1024,Height=2160,FontPixels=18,LineStep=20;
DisplayPreferences presentation{};
bool configured=false;
struct FontRegistration {
    std::wstring path;
    wchar_t family[LF_FACESIZE]=L"Microsoft YaHei UI";
    
} custom_font;
std::atomic<bool> require_aliases{false};
struct Layout {
    bool anonymous=false;
    UINT text_height=0;
    UINT text_width=Width;
    LONG port=0;
    RECT panel{};
    int panel_corner=1;
};
constexpr LONG PanelAtlasY=1500;
Layout published_layout{};
std::atomic<UINT> visible_height{1080};
std::atomic<UINT> visible_width{1920};

constexpr LONG PanelPad=6,PortraitSize=24,PortraitLeft=10;
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
Present original=nullptr;
std::atomic<bool> installed{false};
std::atomic<UINT> error_code{0};
std::atomic<std::uint64_t> last_publish_time{0};
std::atomic<std::uint64_t> present_count{0},draw_count{0},busy_count{0},failure_count{0};
SRWLOCK pixels_gate=SRWLOCK_INIT,render_gate=SRWLOCK_INIT;
std::array<std::uint32_t,Width*Height> pixels{};
std::uint64_t pixels_version=1;

struct Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> immediate,deferred;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> rectangle;
    Layout layout{};
    std::uint64_t uploaded_version=0;
    bool Start(ID3D11Device* next) {
        *this=Renderer{};
        device=next;device->GetImmediateContext(&immediate);
        if(FAILED(device->CreateDeferredContext(0,&deferred)))return false;
        
        const char shader[]=R"(
cbuffer Region:register(b0) {float4 region;};
struct O {float4 p:SV_POSITION;float2 uv:TEXCOORD;};
O VS(uint id:SV_VertexID) {O o;float2 uv=float2((id<<1)&2,id&2);o.uv=uv*region.zw+region.xy;o.p=float4(uv*float2(2,-2)+float2(-1,1),0,1);return o;}
Texture2D image:register(t0);SamplerState sampleImage:register(s0);
float4 PS(O i):SV_TARGET {return image.Sample(sampleImage,i.uv);}
)";
        ComPtr<ID3DBlob> vertex,pixel,diagnostic;
        if(FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"VS","vs_4_0",0,0,&vertex,&diagnostic)) ||
           FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"PS","ps_4_0",0,0,&pixel,&diagnostic)))return false;
        if(FAILED(device->CreateVertexShader(vertex->GetBufferPointer(),vertex->GetBufferSize(),nullptr,&vs)) ||
           FAILED(device->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps)))return false;
        D3D11_TEXTURE2D_DESC td{};td.Width=Width;td.Height=Height;td.MipLevels=1;td.ArraySize=1;
        td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;td.SampleDesc.Count=1;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(device->CreateTexture2D(&td,nullptr,&texture)) || FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&srv)))return false;
        D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.Usage=D3D11_USAGE_DEFAULT;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateBuffer(&cb,nullptr,&rectangle)))return false;
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;sd.MaxAnisotropy=1;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=D3D11_FLOAT32_MAX;
        if(FAILED(device->CreateSamplerState(&sd,&sampler)))return false;
        D3D11_BLEND_DESC bd{};auto& target=bd.RenderTarget[0];target.BlendEnable=TRUE;
        target.SrcBlend=D3D11_BLEND_ONE;target.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;target.BlendOp=D3D11_BLEND_OP_ADD;
        target.SrcBlendAlpha=D3D11_BLEND_ONE;target.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=FALSE;dd.StencilEnable=FALSE;dd.DepthFunc=D3D11_COMPARISON_ALWAYS;
        dd.StencilReadMask=D3D11_DEFAULT_STENCIL_READ_MASK;dd.StencilWriteMask=D3D11_DEFAULT_STENCIL_WRITE_MASK;
        dd.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_COMPARISON_ALWAYS};dd.BackFace=dd.FrontFace;
        D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
        return SUCCEEDED(device->CreateBlendState(&bd,&blend)) && SUCCEEDED(device->CreateDepthStencilState(&dd,&depth)) &&
            SUCCEEDED(device->CreateRasterizerState(&rd,&raster));
    }
    bool Draw(IDXGISwapChain* chain) {
        ComPtr<ID3D11Device> next;
        if(FAILED(chain->GetDevice(IID_PPV_ARGS(&next))))return false;
        if(device.Get()!=next.Get() || !raster)if(!Start(next.Get()))return false;
        if(TryAcquireSRWLockShared(&pixels_gate)) {
            if(uploaded_version!=pixels_version) {
                deferred->UpdateSubresource(texture.Get(),0,nullptr,pixels.data(),Width*4,0);layout=published_layout;uploaded_version=pixels_version;
            }
            ReleaseSRWLockShared(&pixels_gate);
        } else {
            
            
            ++busy_count;if(!uploaded_version)return false;
        }
        if(require_aliases.load(std::memory_order_acquire) && !layout.anonymous)return false;
        
        ComPtr<ID3D11Texture2D> buffer;ComPtr<ID3D11RenderTargetView> view;
        if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer))) || FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,&view)))return false;
        D3D11_TEXTURE2D_DESC dimensions{};buffer->GetDesc(&dimensions);
        visible_height.store((std::min)(Height,dimensions.Height),std::memory_order_relaxed);
        visible_width.store(dimensions.Width,std::memory_order_relaxed);
        
        deferred->RSSetState(raster.Get());
        auto* render_target=view.Get();deferred->OMSetRenderTargets(1,&render_target,nullptr);
        deferred->OMSetBlendState(blend.Get(),nullptr,0xffffffffu);deferred->OMSetDepthStencilState(depth.Get(),0);
        deferred->IASetInputLayout(nullptr);deferred->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        deferred->VSSetShader(vs.Get(),nullptr,0);deferred->PSSetShader(ps.Get(),nullptr,0);
        auto* resource=srv.Get();auto* sample=sampler.Get();
        deferred->PSSetShaderResources(0,1,&resource);deferred->PSSetSamplers(0,1,&sample);
        auto* cb=rectangle.Get();deferred->VSSetConstantBuffers(0,1,&cb);
        auto draw_region=[&](float x,float y,float width,float height,float source_x,float source_y,float source_width,float source_height) {
            if(width<=0 || height<=0)return;
            const float region[4]{source_x/Width,source_y/Height,source_width/Width,source_height/Height};
            deferred->UpdateSubresource(rectangle.Get(),0,nullptr,region,0,0);
            D3D11_VIEWPORT viewport{x,y,width,height,0,1};deferred->RSSetViewports(1,&viewport);deferred->Draw(3,0);
        };
        const float text_width=static_cast<float>((std::min)(layout.text_width,dimensions.Width));
        const float text_height=static_cast<float>((std::min)(layout.text_height,dimensions.Height));
        const float text_x=(layout.port&1)?static_cast<float>(dimensions.Width)-text_width:0;
        const float source_height=static_cast<float>(layout.panel.bottom-layout.panel.top);
        const float scale=(std::min)({1.0f,dimensions.Width/(layout.panel.right+32.0f),dimensions.Height/(source_height+32.0f)});
        const float margin=16*scale;
        const float panel_width=layout.panel.right*scale;
        const float panel_height=source_height*scale;
        const float occupied=source_height>0 && layout.port==layout.panel_corner?panel_height+2*margin:0;
        const float height=(std::min)(text_height,dimensions.Height-occupied);
        const bool panel_below_banner=source_height>0 && layout.port==0 && layout.panel_corner==0 && height>0;
        const float text_y=(layout.port&2)?dimensions.Height-occupied-height:(panel_below_banner?0.0f:occupied);
        const float source_x=(layout.port&1)?static_cast<float>(layout.text_width)-text_width:0;
        const float source_y=(layout.port&2)?static_cast<float>(layout.text_height)-height:0;
        draw_region(text_x,text_y,text_width,height,source_x,source_y,text_width,height);
        if(source_height>0) {
            const float x=(layout.panel_corner&1)?dimensions.Width-margin-panel_width:margin;
            const float y=(layout.panel_corner&2)?dimensions.Height-margin-panel_height:
                (panel_below_banner?height+margin:margin);
            draw_region(x,y,panel_width,panel_height,0,static_cast<float>(layout.panel.top),
                static_cast<float>(layout.panel.right),source_height);
        }
        ComPtr<ID3D11CommandList> commands;
        if(FAILED(deferred->FinishCommandList(FALSE,&commands))){deferred->ClearState();uploaded_version=0;return false;}
        
        immediate->ExecuteCommandList(commands.Get(),TRUE);return true;
    }
} renderer;
std::atomic<HWND> borderless_request{nullptr};
BorderlessWindow borderless_window;
SRWLOCK borderless_gate=SRWLOCK_INIT;
HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* chain,UINT sync,UINT flags) noexcept {
    ++present_count;
    HWND target=borderless_request.load(std::memory_order_relaxed);
    if(target && !(flags&DXGI_PRESENT_TEST)) {
        DXGI_SWAP_CHAIN_DESC description{};
        if(target!=GetForegroundWindow())borderless_request.compare_exchange_strong(target,nullptr);
        else if(SUCCEEDED(chain->GetDesc(&description)) && description.OutputWindow==target &&
                TryAcquireSRWLockExclusive(&borderless_gate)) {
            if(borderless_request.compare_exchange_strong(target,nullptr))
                borderless_window.Toggle(description.OutputWindow,chain);
            ReleaseSRWLockExclusive(&borderless_gate);
        }
    }
    DXGI_SWAP_CHAIN_DESC desc{};DWORD process=0;
    const auto published=last_publish_time.load(std::memory_order_acquire);
    if(published && GetTickCount64()-published<1500 && !(flags&DXGI_PRESENT_TEST) && SUCCEEDED(chain->GetDesc(&desc)) && desc.OutputWindow &&
       GetWindowThreadProcessId(desc.OutputWindow,&process) && process==GetCurrentProcessId() && IsWindowVisible(desc.OutputWindow)) {
        if(TryAcquireSRWLockExclusive(&render_gate)) {
            try {if(renderer.Draw(chain))++draw_count;else ++failure_count;}catch(...){++failure_count;}
            ReleaseSRWLockExclusive(&render_gate);
        } else ++busy_count;
    }
    return original(chain,sync,flags);
}
}
void RequestBorderlessToggle() noexcept {
    const auto w=GetForegroundWindow();
    DWORD pid=0;
    wchar_t cls[64]{};
    if(GetWindowThreadProcessId(w,&pid) && pid==GetCurrentProcessId() &&
       GetClassNameW(w,cls,64) && wcscmp(cls,L"FDPclass")==0)borderless_request.store(w);
}
void ConfigurePresentation(const DisplayPreferences& next) {
    require_aliases.store(next.streamer_mode,std::memory_order_release);
    presentation=next;configured=true;
}
bool ConfigureFont(const std::wstring& path) noexcept {
    if(path.empty()){
        
        if(!custom_font.path.empty())RemoveFontResourceExW(custom_font.path.c_str(),FR_PRIVATE,nullptr);
        custom_font.path.clear();wcscpy_s(custom_font.family,L"Microsoft YaHei UI");return true;
    }
    try {
        Gdiplus::GdiplusStartupInput startup;ULONG_PTR token=0;
        if(Gdiplus::GdiplusStartup(&token,&startup,nullptr)!=Gdiplus::Ok)return false;
        wchar_t family[LF_FACESIZE]{};bool found=false;
        {
            Gdiplus::PrivateFontCollection collection;
            if(collection.AddFontFile(path.c_str())==Gdiplus::Ok) {
                Gdiplus::FontFamily first;INT count=0;
                found=collection.GetFamilies(1,&first,&count)==Gdiplus::Ok && count==1 && first.GetFamilyName(family)==Gdiplus::Ok;
            }
        }
        Gdiplus::GdiplusShutdown(token);
        if(!found)return false;
        std::wstring retained=path;
        if(!AddFontResourceExW(path.c_str(),FR_PRIVATE,nullptr))return false;
        HDC probe_dc=CreateCompatibleDC(nullptr);
        HFONT probe_font=CreateFontW(-18,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,family);
        wchar_t selected_family[LF_FACESIZE]{};bool selected=false;
        if(probe_dc && probe_font) {
            const auto previous=SelectObject(probe_dc,probe_font);
            selected=GetTextFaceW(probe_dc,LF_FACESIZE,selected_family)>0 && _wcsicmp(selected_family,family)==0;
            SelectObject(probe_dc,previous);
        }
        if(probe_font)DeleteObject(probe_font);if(probe_dc)DeleteDC(probe_dc);
        if(!selected){RemoveFontResourceExW(path.c_str(),FR_PRIVATE,nullptr);return false;}
        if(!custom_font.path.empty())RemoveFontResourceExW(custom_font.path.c_str(),FR_PRIVATE,nullptr);
        custom_font.path.swap(retained);wcscpy_s(custom_font.family,family);return true;
    }catch(...){return false;}
}

void Publish(const BsUiSnapshot* snapshot,bool valid,const Details* details) noexcept {
    
    HDC dc=CreateCompatibleDC(nullptr);if(!dc){++failure_count;return;}
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=Width;
    info.bmiHeader.biHeight=-static_cast<LONG>(Height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* data=nullptr;HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    const float requested=presentation.banner_font_size;
    const int font_pixels=configured && std::isfinite(requested) && requested>=8 && requested<=48?
        static_cast<int>(requested):static_cast<int>(FontPixels);
    const int line_step=(std::max)(static_cast<int>(LineStep),font_pixels+2);
    HFONT font=CreateFontW(-font_pixels,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,custom_font.family);
    if(!bitmap || !font || !data){if(bitmap)DeleteObject(bitmap);if(font)DeleteObject(font);DeleteDC(dc);++failure_count;return;}
    auto old_bitmap=SelectObject(dc,bitmap);auto old_font=SelectObject(dc,font);
    std::memset(data,0,Width*Height*4);SetBkMode(dc,TRANSPARENT);
    int y=6;
    const auto flags=details?details->flags:(configured?presentation.flags:15u);
    struct LineStyle {std::uint32_t color=0xffffff;std::uint8_t alpha=255;};
    std::array<LineStyle,PanelAtlasY> styles{};
    Layout next_layout{};next_layout.anonymous=presentation.streamer_mode;next_layout.port=configured && presentation.port>=0 && presentation.port<=3?presentation.port:0;
    next_layout.text_width=(std::min)(Width,visible_width.load(std::memory_order_relaxed));
    const int text_bottom=(std::max)(0,(std::min)(static_cast<int>(PanelAtlasY),static_cast<int>(visible_height.load(std::memory_order_relaxed)))-6);
    RECT panel{};bool has_panel=false;
    int notice_height=line_step;
    auto line=[&](const std::wstring& text,COLORREF color,std::uint8_t alpha=255,bool final_notice=false) {
        if(y+line_step>text_bottom-(final_notice?0:notice_height))return false;
        const auto rgb=(static_cast<std::uint32_t>(GetRValue(color))<<16)|
            (static_cast<std::uint32_t>(GetGValue(color))<<8)|GetBValue(color);
        for(int row=y;row<y+line_step;++row)styles[static_cast<std::size_t>(row)]={rgb,alpha};
        RECT rect{6,y,static_cast<LONG>(next_layout.text_width)-6,y+line_step};SetTextColor(dc,RGB(255,255,255));
        DrawTextW(dc,text.c_str(),static_cast<int>(text.size()),&rect,((next_layout.port&1)?DT_RIGHT:DT_LEFT)|DT_TOP|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);y+=line_step;return true;
    };
    auto reason_height=[&](const std::wstring& text) {
        RECT measure{6,0,static_cast<LONG>(next_layout.text_width)-6,0};
        const int height=DrawTextW(dc,text.c_str(),static_cast<int>(text.size()),&measure,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        return height>0?((height+line_step-1)/line_step)*line_step:line_step;
    };
    const auto language=details?details->language:GameLanguage::English;
    auto reason_line=[&](const std::wstring& text,COLORREF color,std::uint8_t alpha,bool final_notice=false) {
        const int height=reason_height(text);
        if(y+height>text_bottom-(final_notice?0:notice_height))return false;
        const auto rgb=(static_cast<std::uint32_t>(GetRValue(color))<<16)|
            (static_cast<std::uint32_t>(GetGValue(color))<<8)|GetBValue(color);
        for(int row=y;row<y+height;++row)styles[static_cast<std::size_t>(row)]={rgb,alpha};
        RECT rect{6,y,static_cast<LONG>(next_layout.text_width)-6,y+height};SetTextColor(dc,RGB(255,255,255));
        DrawTextW(dc,text.c_str(),static_cast<int>(text.size()),&rect,((next_layout.port&1)?DT_RIGHT:DT_LEFT)|DT_TOP|DT_WORDBREAK|DT_NOPREFIX);
        y+=height;return true;
    };
    try {
        notice_height=reason_height(std::wstring(CheatReasonOverflowLabel(language))+L" [999]");
        SYSTEMTIME local{};GetLocalTime(&local);wchar_t banner[160]{};
        swprintf_s(banner,L"[%02u:%02u:%02u] [垃圾软件 by nono]",local.wHour,local.wMinute,local.wSecond);
        if(!(flags&4u))wcscpy_s(banner,L"[垃圾软件 by nono]");
        if(details && details->nickname_unavailable)line(L"主播模式：游戏原生昵称未隐藏",RGB(255,185,90));
        if(flags&1u)line(banner,configured?
            RGB(presentation.banner.red,presentation.banner.green,presentation.banner.blue):RGB(230,230,230),configured?presentation.banner.alpha:255);
        u32 hidden_reasons=0;bool player_lines_hidden=false;
        if((flags&2u) && valid && snapshot && snapshot->enabled && snapshot->count<=16)for(u32 i=0;i<snapshot->count;++i) {
            const auto& p=snapshot->players[i];
            
            const bool shared_block=(p.flags&0x8004u)==0x8004u;
            constexpr u32 warning_flags=0x80000u|0x100000u|0x80000000u|(7u<<27);
            if(!shared_block && !(p.flags&warning_flags))continue;
            std::wstring text;
            if(presentation.streamer_mode) {
                text=p.reserved?L"玩家"+std::to_wstring(p.reserved):L"玩家";
            } else {
                std::wstring persona;
                if(p.known&4)for(u32 j=0;j<127 && p.steam_name[j];++j) {
                    const auto ch=p.steam_name[j];persona+=ch<32 || ch==127?L' ':static_cast<wchar_t>(ch);
                }
                if(persona.empty())persona=std::to_wstring(p.identity);
                text=persona;
                if(p.reserved)text=L"[玩家 "+std::to_wstring(p.reserved)+L"] "+persona;
            }
            COLORREF color=RGB(170,175,180);
            std::uint8_t alpha=255;
            if(shared_block)text+=L" [家庭共享：出借账号已被你屏蔽]";
            if(p.flags&0x80000){text+=L" [GLITCHING]";color=configured?RGB(presentation.glitch.red,presentation.glitch.green,presentation.glitch.blue):RGB(255,255,106);alpha=configured?presentation.glitch.alpha:255;}
            if(p.flags&0x100000){text+=L" [CHEATING]";color=configured?RGB(presentation.cheating.red,presentation.cheating.green,presentation.cheating.blue):RGB(205,0,26);alpha=configured?presentation.cheating.alpha:255;}
            if(p.flags&0x80000000u){
                const auto motionName=[](unsigned id)->std::wstring {
                    switch(id){
                    case 20:return L"Dagger";
                    case 23:return L"Straight sword";
                    case 25:return L"Greatsword";
                    case 26:return L"Ultra greatsword";
                    case 27:return L"Thrusting sword";
                    case 28:return L"Curved sword";
                    case 29:return L"Katana";
                    case 30:return L"Axe";
                    case 32:return L"Greataxe";
                    case 33:return L"Hammer";
                    case 35:return L"Great hammer";
                    case 36:return L"Spear";
                    case 38:return L"Polearm";
                    case 41:return L"Catalyst";
                    case 42:return L"Fist";
                    case 43:return L"Whip";
                    case 47:return L"Greatshield";
                    case 48:return L"Shield";
                    case 49:return L"Torch";
                    default:return L"moveset "+std::to_wstring(id);
                    }
                };
                text+=L" [GLITCHING: "+motionName((p.known>>16)&255)+L" hit with "+
                    motionName((p.known>>8)&255)+L" 1H R1]";
            }
            for(u32 bit=0;bit<3;++bit)if(p.flags&(1u<<(27+bit))){
                text+=L" [";text+=CheatReasonLabel(BS_CHEAT_SPELL_WEAPON+bit,language);text+=L"]";
            }
            const bool player_visible=line(text,color,alpha);
            player_lines_hidden|=!player_visible;
            if(p.flags&0x100000u) {
                const bool coherent=details && details->reason_epoch==snapshot->epoch && details->reason_revision==snapshot->revision;
                const auto mask=coherent?CheatReasonsForPlayer(p,details->reasons.data(),details->reason_count):0;
                std::array<std::wstring,BS_CHEAT_REASON_COUNT> labels{};u32 count=0;
                for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason)if(mask&(u64{1}<<reason))labels[count++]=CheatReasonLabel(reason,language);
                if(!count)labels[count++]=CheatReasonLabel(BS_CHEAT_UNKNOWN,language);
                std::wstring all=L"    [CHEATING] ";
                for(u32 j=0;j<count;++j){if(j)all+=L"; ";all+=labels[j];}
                if(!player_visible){hidden_reasons+=count;continue;}
                if(!reason_line(all,color,alpha)) {
                    std::wstring retained=L"    [CHEATING] ";u32 shown=0;
                    for(;shown<count;++shown) {
                        auto candidate=retained;if(shown)candidate+=L"; ";candidate+=labels[shown];
                        if(y+reason_height(candidate)>text_bottom-notice_height)break;
                        retained.swap(candidate);
                    }
                    if(shown)reason_line(retained,color,alpha);
                    hidden_reasons+=count-shown;
                }
            }
        }
        if(hidden_reasons || player_lines_hidden) {
            auto notice=std::wstring(CheatReasonOverflowLabel(language));
            if(hidden_reasons)notice+=L" ["+std::to_wstring(hidden_reasons)+L"]";
            reason_line(notice,RGB(255,220,140),255,true);
        }
        if(details && (flags&0x10u))for(const auto& text:details->events)if(!text.empty())line(text,RGB(220,220,220));
        if(details && (flags&0x20u))for(const auto& text:details->statistics)if(!text.empty())line(text,RGB(170,215,235));
        next_layout.text_height=y>6?static_cast<UINT>(y):0;
        const LONG PanelWidth=std::clamp<LONG>(presentation.panel_width,400,900);
        const LONG RowHeight=std::clamp<LONG>(presentation.panel_row_height,28,80);
        const LONG PortraitTop=(RowHeight-PortraitSize)/2;
        if(valid && snapshot && snapshot->enabled && presentation.health_enabled &&
           snapshot->count && snapshot->count<=std::size(snapshot->players)) {
            const LONG count=static_cast<LONG>((std::min)(snapshot->count,6u));
            panel={0,PanelAtlasY,PanelWidth,PanelAtlasY+2*PanelPad+count*RowHeight};
            next_layout.panel=panel;
            next_layout.panel_corner=presentation.panel_corner-1;
            const int saved=SaveDC(dc);
            HFONT compact=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Georgia");
            SelectObject(dc,compact?static_cast<HGDIOBJ>(compact):GetStockObject(DEFAULT_GUI_FONT));
            SetStretchBltMode(dc,HALFTONE);
            SetBrushOrgEx(dc,0,0,nullptr);
            for(LONG i=0;i<count;++i) {
                const auto& p=snapshot->players[i];
                const LONG top=PanelAtlasY+PanelPad+i*RowHeight;
                const auto label=[&](const std::wstring& value,LONG left,LONG right,COLORREF color,UINT align) {
                    RECT rect{left,top,right,top+RowHeight};
                    SetTextColor(dc,color);
                    DrawTextW(dc,value.c_str(),static_cast<int>(value.size()),&rect,
                        DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS|align);
                };
                const auto name=[](const auto& units) {
                    std::wstring result;
                    for(auto c:units){if(!c)break;result+=c<32 || c==127?L' ':static_cast<wchar_t>(c);}
                    return result;
                };
                const auto slot=p.reserved?p.reserved:static_cast<u32>(i+1);
                const bool masked=presentation.streamer_mode;
                LONG left=presentation.panel_avatar?41:10;
                LONG right=PanelWidth-10;
                if(presentation.panel_slot) {
                    if(p.reserved)label(L"玩家"+std::to_wstring(p.reserved),left,left+53,RGB(163,183,108),DT_LEFT);
                    left+=57;
                }
                if(presentation.panel_role) {
                    const auto role=(p.known&BS_UI_ROLE_MASK)>>BS_UI_ROLE_SHIFT;
                    const wchar_t* role_text=L"";
                    switch(role) {
                    case BS_UI_ROLE_HOST: role_text=L"火主";break;
                    case BS_UI_ROLE_WHITE: role_text=L"白灵";break;
                    case BS_UI_ROLE_DARK: role_text=L"暗灵";break;
                    }
                    if(*role_text)label(role_text,left,left+42,RGB(205,190,150),DT_LEFT);
                    left+=46;
                }
                if(presentation.panel_ping) {
                    label(PanelPingText(p,details?details->panel_ping[i]:std::nullopt),right-72,right,RGB(205,205,197),DT_RIGHT);
                    right-=76;
                }
                if(presentation.panel_level) {
                    label((p.known&1u)?L"Level "+std::to_wstring(p.level):L"Level —",right-72,right,RGB(205,205,197),DT_RIGHT);
                    right-=76;
                }
                std::wstring character;
                if(presentation.panel_character) {
                    character=masked?L"玩家"+std::to_wstring(slot):name(p.character_name);
                    if(character.empty() && !presentation.panel_steam)character=L"连接中";
                }
                const auto persona=presentation.panel_steam && !masked && (p.known&4u)?name(p.steam_name):std::wstring{};
                if(!character.empty() && !persona.empty()) {
                    SIZE measured{};
                    GetTextExtentPoint32W(dc,character.c_str(),static_cast<int>(character.size()),&measured);
                    const LONG split=left+(std::min)(measured.cx,2*(right-left)/3);
                    label(character,left,split,RGB(214,211,201),DT_LEFT);
                    label(L"("+persona+L")",split+4,right,RGB(193,182,157),DT_LEFT);
                } else if(!character.empty()) {
                    label(character,left,right,RGB(214,211,201),DT_LEFT);
                } else if(!persona.empty()) {
                    label(persona,left,right,RGB(193,182,157),DT_LEFT);
                }
                if(!presentation.panel_avatar)continue;
                const auto* avatar=details?&details->avatars[i]:nullptr;
                if(!masked && avatar && avatar->ready && avatar->identity==p.identity) {
                    BITMAPINFO image{};image.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                    image.bmiHeader.biWidth=32;image.bmiHeader.biHeight=-32;
                    image.bmiHeader.biPlanes=1;image.bmiHeader.biBitCount=32;
                    StretchDIBits(dc,PortraitLeft,top+PortraitTop,PortraitSize,PortraitSize,0,0,32,32,
                        avatar->bgra.data(),&image,DIB_RGB_COLORS,SRCCOPY);
                } else {
                    RECT box{PortraitLeft,top+PortraitTop,PortraitLeft+PortraitSize,top+PortraitTop+PortraitSize};SetDCBrushColor(dc,RGB(48,49,43));
                    FillRect(dc,&box,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                    label(std::to_wstring(slot),PortraitLeft,PortraitLeft+PortraitSize,RGB(171,169,149),DT_CENTER);
                }
            }
            RestoreDC(dc,saved);if(compact)DeleteObject(compact);
            has_panel=true;
        }
        GdiFlush();
        auto* source=static_cast<std::uint32_t*>(data);
        AcquireSRWLockExclusive(&pixels_gate);
        for(size_t i=0;i<pixels.size();++i) {
            const auto rgb=source[i]&0xffffffu;
            const LONG x=static_cast<LONG>(i%Width),row=static_cast<LONG>(i/Width);
            if(has_panel && x>=panel.left && x<panel.right && row>=panel.top && row<panel.bottom) {
                const LONG local_y=row-panel.top;
                const LONG edge=(std::min)({x,panel.right-1-x,local_y,panel.bottom-1-row});
                const unsigned fade=static_cast<unsigned>(std::clamp(edge,0L,PanelPad));
                const unsigned base_alpha=190u*fade/PanelPad;
                const bool portrait=presentation.panel_avatar && x>=PortraitLeft && x<PortraitLeft+PortraitSize && local_y>=PanelPad &&
                    (local_y-PanelPad)%RowHeight>=PortraitTop && (local_y-PanelPad)%RowHeight<PortraitTop+PortraitSize && row<panel.bottom-PanelPad;
                const bool divider=local_y>PanelPad && local_y<panel.bottom-PanelPad &&
                    (local_y-PanelPad)%RowHeight==0 && x>12 && x<PanelWidth-12;
                const unsigned shade=divider?47u:22u;
                const unsigned ink=portrait?255u:(std::max)({rgb&255u,(rgb>>8)&255u,(rgb>>16)&255u});
                const unsigned background=base_alpha*(255u-ink)/255u;
                const unsigned add=shade*background/255u;
                pixels[i]=((ink+background)<<24)|(rgb+add*0x010101u);
            } else {
                if(row<PanelAtlasY) {
                    const auto style=styles[static_cast<std::size_t>(row)];pixels[i]=PremultipliedTextPixel(rgb,style.color,style.alpha);
                } else pixels[i]=0;
            }
        }
        published_layout=next_layout;
        ++pixels_version;
        last_publish_time.store(GetTickCount64(),std::memory_order_release);
        ReleaseSRWLockExclusive(&pixels_gate);
    }catch(...){++failure_count;}
    SelectObject(dc,old_font);SelectObject(dc,old_bitmap);DeleteObject(font);DeleteObject(bitmap);DeleteDC(dc);
}
bool Initialize() noexcept {
    if(installed.load())return true;
    
    HWND window=CreateWindowExW(0,L"STATIC",L"BS owned DXGI discovery",WS_POPUP,0,0,16,16,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!window){error_code=GetLastError();return false;}
    DXGI_SWAP_CHAIN_DESC desc{};desc.BufferDesc.Width=16;desc.BufferDesc.Height=16;desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=1;desc.OutputWindow=window;desc.Windowed=TRUE;desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<IDXGISwapChain> chain;ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    const auto hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context);
    if(FAILED(hr)){DestroyWindow(window);error_code=static_cast<UINT>(hr);return false;}
    auto** table=*reinterpret_cast<void***>(chain.Get());void* prior=table[8];
    MEMORY_BASIC_INFORMATION region{};const auto dxgi=GetModuleHandleW(L"dxgi.dll");
    
    if(!VirtualQuery(prior,&region,sizeof(region)) || region.AllocationBase!=dxgi){DestroyWindow(window);error_code=ERROR_ALREADY_EXISTS;return false;}
    original=reinterpret_cast<Present>(prior);
    DWORD protection=0;
    if(!VirtualProtect(table+8,sizeof(void*),PAGE_READWRITE,&protection)){DestroyWindow(window);error_code=GetLastError();return false;}
    const auto previous=InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(table+8),reinterpret_cast<void*>(&HookPresent),prior);
    DWORD ignored=0;const bool restored=VirtualProtect(table+8,sizeof(void*),protection,&ignored)!=FALSE;
    const bool success=previous==prior;installed=success;
    if(!success)error_code=ERROR_ALREADY_EXISTS;else if(!restored)error_code=GetLastError();
    
    context.Reset();device.Reset();chain.Reset();DestroyWindow(window);return success;
}
#ifdef BS_OVERLAY_TESTING
bool DrawOwnedFixture(IDXGISwapChain* chain) {return renderer.Draw(chain);}
bool DrawOwnedFixtureWhilePublishing(IDXGISwapChain* chain) {
    AcquireSRWLockExclusive(&pixels_gate);
    const bool drawn=renderer.Draw(chain);
    ReleaseSRWLockExclusive(&pixels_gate);return drawn;
}
#endif
Report ReadReport() noexcept {return {present_count.load(),draw_count.load(),busy_count.load(),failure_count.load(),installed.load()?1u:0u,error_code.load()};}
}



