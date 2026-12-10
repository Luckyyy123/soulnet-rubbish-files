#pragma once
#include <windows.h>
#include <dxgi.h>
namespace rf::overlay {
class BorderlessWindow {
    HWND saved_window_{};
    LONG_PTR style_{},extended_{};
    WINDOWPLACEMENT placement_{};
    bool exclusive_{};
    static bool Style(HWND window,int index,LONG_PTR value) noexcept {
        SetLastError(0);
        return SetWindowLongPtrW(window,index,value)!=0 || GetLastError()==0;
    }
    bool Restore(IDXGISwapChain* chain) noexcept {
        const auto w=saved_window_;
        if(!Style(w,GWL_STYLE,style_) || !Style(w,GWL_EXSTYLE,extended_) ||
           !SetWindowPlacement(w,&placement_) ||
           !SetWindowPos(w,nullptr,0,0,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER|
                                            SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED))return false;
        if(exclusive_ && FAILED(chain->SetFullscreenState(TRUE,nullptr)))return false;
        saved_window_=nullptr;
        return true;
    }
public:
    bool Toggle(HWND w,IDXGISwapChain* chain) noexcept {
        if(!IsWindow(w) || IsIconic(w))return false;
        if(saved_window_==w)return Restore(chain);
        if(saved_window_ && IsWindow(saved_window_))return false;
        MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
        BOOL exclusive=FALSE;
        placement_={};placement_.length=sizeof(placement_);
        if(!GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&monitor) ||
           !GetWindowPlacement(w,&placement_) || FAILED(chain->GetFullscreenState(&exclusive,nullptr)))return false;
        style_=GetWindowLongPtrW(w,GWL_STYLE);
        if(!(style_&WS_VISIBLE))placement_.showCmd=SW_HIDE;
        extended_=GetWindowLongPtrW(w,GWL_EXSTYLE);
        exclusive_=exclusive!=FALSE;
        if(exclusive_ && FAILED(chain->SetFullscreenState(FALSE,nullptr)))return false;
        saved_window_=w;
        if(IsZoomed(w))ShowWindow(w,SW_RESTORE);
        const RECT& r=monitor.rcMonitor;
        if(Style(w,GWL_STYLE,(style_&~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW))|WS_POPUP) &&
           Style(w,GWL_EXSTYLE,extended_&~static_cast<LONG_PTR>(WS_EX_WINDOWEDGE|WS_EX_CLIENTEDGE|WS_EX_DLGMODALFRAME|WS_EX_STATICEDGE)) &&
           SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
                        SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED))return true;
        Restore(chain);
        return false;
    }
};
}
