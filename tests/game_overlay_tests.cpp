#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <objidl.h>
#include <gdiplus.h>
#include "rf/game_overlay.hpp"
#include "rf/borderless_window.hpp"
#include "rf/borderless_chord.hpp"
#include "rf/display_slots.hpp"
#include "rf/ui_snapshot_cache.hpp"
#include "rf/overlay_controls.hpp"
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
namespace rf::overlay {bool DrawOwnedFixture(IDXGISwapChain*);bool DrawOwnedFixtureWhilePublishing(IDXGISwapChain*);}
using Microsoft::WRL::ComPtr;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    {
        BsUiSnapshot display{};display.count=2;display.players[1].identity=999;
        display.players[0].identity=42;display.players[0].slot=20;display.players[0].flags=123;
        rf::overlay::MergeDisplaySlots(display,{77,999,55,42,0,0},{42,0,77,888,0,0},999);
        CHECK(display.count==3 && display.players[0].reserved==1 && display.players[0].slot==20);
        CHECK(display.players[0].flags==123 && display.players[1].identity==77);
        CHECK(display.players[1].reserved==3 && display.players[1].flags==0);
        CHECK(display.players[2].identity==55 && display.players[2].reserved==0);
    }
    {
        rf::UiSnapshotCache cache;BsUiSnapshot value{};value.count=1;value.enabled=1;
        CHECK(!cache.Select(nullptr,false,1));CHECK(cache.Select(&value,false,10)->count==1);
        CHECK(cache.Select(nullptr,false,510)->count==1);CHECK(!cache.Select(nullptr,false,511));
        CHECK(cache.Select(&value,false,600));CHECK(!cache.Select(nullptr,true,601));
        CHECK(!cache.Select(nullptr,false,602));
        CHECK(cache.Select(&value,false,700));value.count=0;value.enabled=0;
        CHECK(cache.Select(&value,false,701)->count==0); 
    }
    
    HWND window=CreateWindowExW(0,L"STATIC",L"Owned offline GPU fixture",WS_POPUP,0,0,1024,384,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(window);
    DXGI_SWAP_CHAIN_DESC desc{};desc.BufferDesc.Width=1024;desc.BufferDesc.Height=384;desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=1;desc.OutputWindow=window;desc.Windowed=TRUE;
    ComPtr<IDXGISwapChain> chain;ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    CHECK(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context)));
    CHECK(rf::overlay::Initialize());
    {
        CHECK(rf::ParseBorderlessChord(L" Ctrl + 5 ")==rf::DefaultBorderlessChord);
        CHECK(rf::ParseBorderlessChord(L"Shift+Alt+F12")==0x67b);
        CHECK(!rf::ParseBorderlessChord(L"Off") && !rf::ParseBorderlessChord(L"Ctrl++5"));
        HWND w=CreateWindowExW(WS_EX_CLIENTEDGE,L"STATIC",L"Borderless fixture",WS_OVERLAPPEDWINDOW,
            70,80,500,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        CHECK(w);RECT before{},after{};CHECK(GetWindowRect(w,&before));
        auto style=GetWindowLongPtrW(w,GWL_STYLE),ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
        MONITORINFO mon{};mon.cbSize=sizeof(mon);
        CHECK(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mon));
        rf::overlay::BorderlessWindow state;
        CHECK(state.Toggle(w,chain.Get()));
        CHECK(GetWindowRect(w,&after) && EqualRect(&mon.rcMonitor,&after));
        CHECK(!(GetWindowLongPtrW(w,GWL_STYLE)&WS_CAPTION));
        CHECK(state.Toggle(w,chain.Get()));
        CHECK(GetWindowRect(w,&after) && EqualRect(&before,&after));
        CHECK(GetWindowLongPtrW(w,GWL_STYLE)==style && GetWindowLongPtrW(w,GWL_EXSTYLE)==ex);
        DestroyWindow(w);
    }
    chain->Present(0,DXGI_PRESENT_TEST);CHECK(rf::overlay::ReadReport().presents>=1);
    ComPtr<ID3D11Texture2D> back;ComPtr<ID3D11RenderTargetView> view;
    CHECK(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))));CHECK(SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&view)));
    auto* target=view.Get();context->OMSetRenderTargets(1,&target,nullptr);
    const float black[4]{0,0,0,1};context->ClearRenderTargetView(view.Get(),black);
    D3D11_VIEWPORT expected{13,17,400,200,0.2f,0.8f};context->RSSetViewports(1,&expected);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    BsUiSnapshot sample{};sample.size=sizeof(sample);sample.version=1;sample.enabled=1;sample.count=2;
    auto& p=sample.players[0];p.identity=76561190000000001ull;p.slot=1;p.generation=1;p.flags=0x80000;p.known=3;p.ping_ms=244;p.level=135;p.weapon=10;
    const wchar_t name[]=L"Owned fixture";for(unsigned i=0;i<std::size(name);++i)p.character_name[i]=static_cast<u16>(name[i]);
    sample.players[1].identity=76561190000000002ull;sample.players[1].slot=2;sample.players[1].generation=2;
    rf::overlay::Publish(&sample,true);CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
    D3D11_VIEWPORT actual{};UINT n=1;context->RSGetViewports(&n,&actual);CHECK(n==1 && std::memcmp(&actual,&expected,sizeof(expected))==0);
    D3D11_PRIMITIVE_TOPOLOGY topology{};context->IAGetPrimitiveTopology(&topology);CHECK(topology==D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    ComPtr<ID3D11RenderTargetView> restored;context->OMGetRenderTargets(1,&restored,nullptr);CHECK(restored.Get()==view.Get());restored.Reset();
    
    const auto busy_before=rf::overlay::ReadReport().busy;
    for(unsigned frame=0;frame<8;++frame) {
        context->ClearRenderTargetView(view.Get(),black);
        CHECK(rf::overlay::DrawOwnedFixtureWhilePublishing(chain.Get()));
    }
    CHECK(rf::overlay::ReadReport().busy==busy_before+8);
    D3D11_TEXTURE2D_DESC td{};back->GetDesc(&td);td.BindFlags=0;td.MiscFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;CHECK(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&staging)));context->CopyResource(staging.Get(),back.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    unsigned lit=0,yellow=0;
    for(unsigned y=0;y<80;++y)for(unsigned x=0;x<1024;++x) {
        const auto pixel=reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x];
        if(pixel&0xffffffu)++lit;
        if(y>=26 && y<46 && ((pixel>>16)&255u)>150 && ((pixel>>8)&255u)>150 && (pixel&255u)<130)++yellow;
    }
    CHECK(lit>500 && yellow>100);
    Gdiplus::GdiplusStartupInput startup;ULONG_PTR token=0;CHECK(Gdiplus::GdiplusStartup(&token,&startup,nullptr)==Gdiplus::Ok);
    {
        Gdiplus::Bitmap image(1024,384,static_cast<INT>(mapped.RowPitch),PixelFormat32bppRGB,static_cast<BYTE*>(mapped.pData));
        const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
        CHECK(image.Save(L"owned_gpu_ui.png",&png,nullptr)==Gdiplus::Ok);
    }
    Gdiplus::GdiplusShutdown(token);context->Unmap(staging.Get(),0);
    
    auto read_frame=[&](bool anonymous,unsigned flags=2) {
        rf::DisplayPreferences prefs{};prefs.streamer_mode=anonymous;
        rf::overlay::ConfigurePresentation(prefs);
        rf::overlay::Details details{};details.flags=flags;
        details.avatars[0].ready=true;details.avatars[0].identity=p.identity;
        details.avatars[0].bgra.fill(p.character_name[0]=='Z'?0x0000ffu:0xff0000u);
        rf::overlay::Publish(&sample,true,&details);
        context->ClearRenderTargetView(view.Get(),black);
        if(!rf::overlay::DrawOwnedFixture(chain.Get()))return std::uint64_t{};
        context->CopyResource(staging.Get(),back.Get());
        if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)))return std::uint64_t{};
        std::uint64_t hash=14695981039346656037ull;
        for(unsigned y=0;y<td.Height;++y) {
            const auto* row=static_cast<const BYTE*>(mapped.pData)+y*mapped.RowPitch;
            for(unsigned x=0;x<td.Width*4;++x)hash=(hash^row[x])*1099511628211ull;
        }
        context->Unmap(staging.Get(),0);
        return hash;
    };
    p.reserved=1;p.known|=4;p.steam_name[0]='A';
    const auto unmasked=read_frame(false);
    rf::DisplayPreferences private_mode{};private_mode.streamer_mode=true;
    rf::overlay::ConfigurePresentation(private_mode);
    CHECK(!rf::overlay::DrawOwnedFixtureWhilePublishing(chain.Get()));
    const auto masked=read_frame(true);
    p.character_name[0]='Z';p.steam_name[0]='B';++sample.players[1].identity;
    CHECK(masked && unmasked && masked!=unmasked);
    CHECK(read_frame(true)==masked && read_frame(false)!=unmasked);

    
    const auto saved_sample=sample;
    sample.count=1;
    p={};
    const auto unknown_panel=read_frame(false,0);
    CHECK(unknown_panel);
    p.character_name[0]=L'灰';p.character_name[1]=L'烬';
    const auto chinese_name=read_frame(false,0);
    p.character_name[0]=L'骑';p.character_name[1]=L'士';
    const auto other_chinese_name=read_frame(false,0);
    CHECK(chinese_name && other_chinese_name && chinese_name!=other_chinese_name && chinese_name!=unknown_panel);
    p.known=BS_UI_ROLE_HOST<<BS_UI_ROLE_SHIFT;
    const auto host_role=read_frame(false,0);
    p.known=BS_UI_ROLE_DARK<<BS_UI_ROLE_SHIFT;
    const auto dark_role=read_frame(false,0);
    CHECK(host_role && dark_role && host_role!=dark_role && host_role!=other_chinese_name);
    sample=saved_sample;

    
    context->ClearRenderTargetView(view.Get(),black);rf::overlay::Publish(nullptr,false);CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
    context->CopyResource(staging.Get(),back.Get());CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    unsigned lower=0;for(unsigned y=26;y<80;++y)for(unsigned x=0;x<1024;++x)
        if(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu)++lower;
    CHECK(lower==0);context->Unmap(staging.Get(),0);
    
    rf::DisplayPreferences style;style.banner_font_size=18;style.flags=1;
    rf::overlay::Details details;details.flags=1;
    for(int corner=0;corner<4;++corner) {
        style.port=corner;rf::overlay::ConfigurePresentation(style);
        context->ClearRenderTargetView(view.Get(),black);rf::overlay::Publish(nullptr,false,&details);
        CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));context->CopyResource(staging.Get(),back.Get());
        CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
        unsigned min_x=1024,max_x=0,min_y=384,max_y=0,populated=0;
        for(unsigned y=0;y<384;++y)for(unsigned x=0;x<1024;++x) {
            const auto rgb=reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu;
            if(rgb){++populated;min_x=(std::min)(min_x,x);max_x=(std::max)(max_x,x);min_y=(std::min)(min_y,y);max_y=(std::max)(max_y,y);}
        }
        context->Unmap(staging.Get(),0);CHECK(populated>100);
        CHECK((corner&1)?max_x>1000:min_x<20);CHECK((corner&2)?min_y>300:max_y<80);
    }
    style.port=0;style.banner.alpha=0;rf::overlay::ConfigurePresentation(style);
    context->ClearRenderTargetView(view.Get(),black);rf::overlay::Publish(nullptr,false,&details);
    CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));context->CopyResource(staging.Get(),back.Get());
    CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    unsigned transparent_lit=0;for(unsigned y=0;y<80;++y)for(unsigned x=0;x<1024;++x)
        transparent_lit+=(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu)?1u:0u;
    CHECK(transparent_lit==0);context->Unmap(staging.Get(),0);
    style.banner={0,0,0,255};rf::overlay::ConfigurePresentation(style);
    const float white[4]{1,1,1,1};context->ClearRenderTargetView(view.Get(),white);
    rf::overlay::Publish(nullptr,false,&details);CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
    context->CopyResource(staging.Get(),back.Get());CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    unsigned dark=0;for(unsigned y=0;y<80;++y)for(unsigned x=0;x<1024;++x)
        dark+=((reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu)<0x808080u)?1u:0u;
    CHECK(dark>100);context->Unmap(staging.Get(),0);style.banner={255,255,255,255};
    CHECK(rf::PremultipliedTextPixel(0xffffffu,0u,255)==0xff000000u);
    CHECK(rf::PremultipliedTextPixel(0xffffffu,0xffffffu,128)==0x80808080u);
    CHECK(!rf::overlay::ConfigureFont(L"Z:\\missing-font-fixture.ttf"));
    wchar_t windows[MAX_PATH]{};CHECK(GetWindowsDirectoryW(windows,MAX_PATH)>0);
    const auto font=std::wstring(windows)+L"\\Fonts\\arial.ttf";
    if(GetFileAttributesW(font.c_str())!=INVALID_FILE_ATTRIBUTES)CHECK(rf::overlay::ConfigureFont(font));
    details.flags=0x30;details.events.back()=L"离线事件面板";details.statistics[0]=L"检查 4294967297";
    context->ClearRenderTargetView(view.Get(),black);rf::overlay::Publish(nullptr,false,&details);
    CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));context->CopyResource(staging.Get(),back.Get());
    CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    unsigned extra_lit=0;for(unsigned y=0;y<80;++y)for(unsigned x=0;x<1024;++x)
        extra_lit+=(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu)?1u:0u;
    CHECK(extra_lit>100);context->Unmap(staging.Get(),0);
    BsUiPlayerValue ping_player{};
    CHECK(rf::overlay::PanelPingText(ping_player,std::nullopt)==L"—");
    CHECK(rf::overlay::PanelPingText(ping_player,48)==L"48ms");
    ping_player.known=2;ping_player.ping_ms=0;
    CHECK(rf::overlay::PanelPingText(ping_player,48)==L"0ms");
    
    details.flags=0;style.health_enabled=true;
    style.panel_width=416;style.panel_row_height=32;
    for(int corner=1;corner<=4;++corner)for(const auto count:{0u,1u,5u}) {
        style.panel_corner=corner;rf::overlay::ConfigurePresentation(style);
        sample.count=count;
        for(unsigned i=0;i<count;++i)sample.players[i].reserved=i+1;
        rf::overlay::Publish(&sample,true,&details);context->ClearRenderTargetView(view.Get(),black);
        CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));context->CopyResource(staging.Get(),back.Get());
        CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
        unsigned colored[4]{};
        for(unsigned y=0;y<384;++y)for(unsigned x=0;x<1024;++x) {
            const auto* row=reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch);
            if(row[x]&0xffffffu)++colored[(y>=192?2:0)+(x>=512?1:0)];
        }
        context->Unmap(staging.Get(),0);
        for(int j=0;j<4;++j)CHECK((colored[j]>0)==(count && j==corner-1));
    }
    
    style.port=0;style.panel_corner=1;details.flags=1;
    rf::overlay::ConfigurePresentation(style);
    sample.count=1;
    rf::overlay::Publish(&sample,true,&details);
    context->ClearRenderTargetView(view.Get(),black);
    CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
    context->CopyResource(staging.Get(),back.Get());
    CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    const auto pixel_at=[&](unsigned x,unsigned row) {
        return reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+row*mapped.RowPitch)[x]&0xffffffu;
    };
    unsigned banner_pixels=0;
    for(unsigned y=0;y<18;++y)for(unsigned x=0;x<250;++x)banner_pixels+=pixel_at(x,y)?1u:0u;
    CHECK(banner_pixels>30 && !pixel_at(400,22) && pixel_at(400,52));
    context->Unmap(staging.Get(),0);
    style.panel_corner=4;details.flags=0;sample.count=5;
    rf::overlay::ConfigurePresentation(style);rf::overlay::Publish(&sample,true,&details);
    
    context->OMSetRenderTargets(0,nullptr,nullptr);view.Reset();back.Reset();staging.Reset();
    CHECK(SUCCEEDED(chain->ResizeBuffers(1,800,300,DXGI_FORMAT_B8G8R8A8_UNORM,0)));
    CHECK(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))));back->GetDesc(&td);
    CHECK(SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&view)));
    context->ClearRenderTargetView(view.Get(),black);CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
    td.BindFlags=0;td.MiscFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&staging)));context->CopyResource(staging.Get(),back.Get());
    CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    CHECK(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+250*mapped.RowPitch)[680]&0xffffffu);
    CHECK(!(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+200*mapped.RowPitch)[10]&0xffffffu));
    unsigned resized_right=0;
    for(unsigned y=260;y<300;++y)for(unsigned x=650;x<800;++x)
        resized_right+=(reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch)[x]&0xffffffu)?1u:0u;
    CHECK(resized_right>30);context->Unmap(staging.Get(),0);view.Reset();back.Reset();staging.Reset();
    
    
    sample.count=4;style.panel_corner=2;details.flags=0;
    unsigned long long first_hash=0;
    for(const unsigned width:{1920u,3440u}) {
        const unsigned height=width==1920?1080u:1440u;
        CHECK(SUCCEEDED(chain->ResizeBuffers(1,width,height,DXGI_FORMAT_B8G8R8A8_UNORM,0)));
        CHECK(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))));
        CHECK(SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&view)));
        style.banner_font_size=width==1920?12.0f:36.0f;
        rf::overlay::ConfigurePresentation(style);rf::overlay::Publish(&sample,true,&details);
        context->ClearRenderTargetView(view.Get(),black);CHECK(rf::overlay::DrawOwnedFixture(chain.Get()));
        td.Width=width;td.Height=height;
        CHECK(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&staging)));
        context->CopyResource(staging.Get(),back.Get());
        CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
        unsigned min_x=width,max_x=0,min_y=height,max_y=0;
        unsigned long long hash=1469598103934665603ull;
        for(unsigned y=0;y<height;++y) {
            const auto* row=reinterpret_cast<const unsigned*>(static_cast<const char*>(mapped.pData)+y*mapped.RowPitch);
            for(unsigned x=0;x<width;++x) {
                const auto rgb=row[x]&0xffffffu;
                if(rgb){min_x=(std::min)(min_x,x);max_x=(std::max)(max_x,x);min_y=(std::min)(min_y,y);max_y=(std::max)(max_y,y);}
                if(x>=width-432 && y<156)hash=(hash^rgb)*1099511628211ull;
            }
        }
        context->Unmap(staging.Get(),0);
        CHECK(max_x-min_x+1>=410 && max_x-min_x+1<=416 && max_y-min_y+1>=134 && max_y-min_y+1<=140);
        if(first_hash)CHECK(hash==first_hash);
        first_hash=hash;
        view.Reset();back.Reset();staging.Reset();
    }
    context->ClearState();context.Reset();device.Reset();chain.Reset();DestroyWindow(window);
    std::puts("PASS owned GPU UI: pixels, publication contention continuity, yellow flag, state restore, stale removal, resize; live_game=false");return 0;
}
