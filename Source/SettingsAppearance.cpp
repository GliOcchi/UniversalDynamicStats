#include "SettingsAppearance.hpp"
#include "SettingsDialogIds.h"
#include <commctrl.h>
#include <windowsx.h>

namespace uds {
namespace {
#ifdef SDK_TARGET_LE2
constexpr COLORREF panel=RGB(25,26,30);
constexpr COLORREF band=RGB(33,34,39);
constexpr COLORREF border=RGB(83,78,72);
constexpr COLORREF row=RGB(37,38,43);
constexpr COLORREF hover=RGB(49,48,52);
constexpr COLORREF accent=RGB(246,168,92);
constexpr COLORREF highlight=RGB(255,190,124);
constexpr COLORREF ink=RGB(241,237,229);
constexpr COLORREF muted=RGB(189,184,178);
constexpr COLORREF error=RGB(255,125,116);
constexpr int footerTop=181;
#else
constexpr COLORREF panel=RGB(9,20,43);
constexpr COLORREF band=RGB(14,35,67);
constexpr COLORREF border=RGB(52,113,153);
constexpr COLORREF row=RGB(18,48,82);
constexpr COLORREF hover=RGB(25,65,105);
constexpr COLORREF accent=RGB(92,207,241);
constexpr COLORREF highlight=RGB(157,232,255);
constexpr COLORREF ink=RGB(232,248,255);
constexpr COLORREF muted=RGB(158,201,227);
constexpr COLORREF error=RGB(255,139,130);
constexpr int footerTop=126;
#endif

HBRUSH brush(HDC dc,COLORREF color) {
    SetDCBrushColor(dc,color);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}
void fill(HDC dc,const RECT& bounds,COLORREF color) {
    FillRect(dc,&bounds,brush(dc,color));
}
void frame(HDC dc,const RECT& bounds,COLORREF color) {
    FrameRect(dc,&bounds,brush(dc,color));
}
RECT units(HWND dialog,int right,int bottom) {
    RECT rect{0,0,right,bottom};
    MapDialogRect(dialog,&rect);
    return rect;
}
void paintButton(HWND control,HDC dc) {
    RECT bounds{};
    GetClientRect(control,&bounds);
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(control,&cursor);
    const auto state=SendMessageW(control,BM_GETSTATE,0,0);
    const bool focused=GetFocus()==control;
    const bool hovered=PtInRect(&bounds,cursor)!=0;
    const bool action=GetDlgCtrlID(control)==IDOK;
    const bool checked=(state & BST_CHECKED)!=0;
    const bool pressed=(state & BST_PUSHED)!=0;
    fill(dc,bounds,action ? (hovered || focused ? highlight : accent) :
        (hovered || pressed ? hover : row));
    if (focused) frame(dc,bounds,action ? panel : accent);

    wchar_t label[96]{};
    GetWindowTextW(control,label,static_cast<int>(sizeof(label)/sizeof(*label)));
    const auto font=reinterpret_cast<HFONT>(SendMessageW(control,WM_GETFONT,0,0));
    const auto oldFont=font ? SelectObject(dc,font) : nullptr;
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,action ? panel : ink);
    RECT text=bounds;
    if (!action) {
        const auto icon=units(GetParent(control),8,8);
        const auto inset=units(GetParent(control),6,0).right;
        const LONG top=(bounds.bottom-icon.bottom)/2;
        const RECT box{inset,top,inset+icon.right,top+icon.bottom};
        fill(dc,box,checked ? accent : panel);
        frame(dc,box,checked ? accent : muted);
        if (checked) {
            SetDCPenColor(dc,panel);
            const auto oldPen=SelectObject(dc,GetStockObject(DC_PEN));
            MoveToEx(dc,box.left+icon.right/5,top+icon.bottom/2,nullptr);
            LineTo(dc,box.left+icon.right*2/5,top+icon.bottom*3/4);
            LineTo(dc,box.left+icon.right*4/5,top+icon.bottom/4);
            SelectObject(dc,oldPen);
        }
        text.left=box.right+inset;
    }
    DrawTextW(dc,label,-1,&text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|(action ? DT_CENTER : DT_LEFT));
    if (oldFont) SelectObject(dc,oldFont);
}
LRESULT CALLBACK buttonAppearance(HWND control,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        paintButton(control,BeginPaint(control,&paint));
        EndPaint(control,&paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        paintButton(control,reinterpret_cast<HDC>(wp));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,control,0};
        TrackMouseEvent(&tracking);
        break;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(control,buttonAppearance,id);
        break;
    }
    const auto result=DefSubclassProc(control,message,wp,lp);
    switch (message) {
    case WM_MOUSEMOVE: case WM_MOUSELEAVE: case WM_SETFOCUS: case WM_KILLFOCUS:
    case BM_SETCHECK: case BM_SETSTATE: case WM_LBUTTONUP: case WM_KEYUP:
        InvalidateRect(control,nullptr,FALSE);
        break;
    }
    return result;
}
#ifndef SDK_TARGET_LE2
void drawShortcut(HWND control,HDC dc,RECT bounds,LRESULT item) {
    wchar_t label[4]{}; // The combo contains only F1 through F12.
    const auto length=SendMessageW(control,CB_GETLBTEXTLEN,item,0);
    if (length>0 && length<static_cast<LRESULT>(sizeof(label)/sizeof(*label)))
        SendMessageW(control,CB_GETLBTEXT,item,reinterpret_cast<LPARAM>(label));
    const auto font=reinterpret_cast<HFONT>(SendMessageW(control,WM_GETFONT,0,0));
    const auto oldFont=font ? SelectObject(dc,font) : nullptr;
    bounds.left+=units(GetParent(control),6,0).right;
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,ink);
    DrawTextW(dc,label,-1,&bounds,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
    if (oldFont) SelectObject(dc,oldFont);
}
void paintShortcut(HWND control,HDC dc) {
    RECT bounds{};
    GetClientRect(control,&bounds);
    const bool open=SendMessageW(control,CB_GETDROPPEDSTATE,0,0)!=0;
    fill(dc,bounds,open ? hover : row);
    frame(dc,bounds,open || GetFocus()==control ? accent : border);
    drawShortcut(control,dc,bounds,SendMessageW(control,CB_GETCURSEL,0,0));
    const auto arrow=units(GetParent(control),3,2);
    const auto x=bounds.right-units(GetParent(control),9,0).right;
    const auto y=(bounds.bottom-arrow.bottom)/2;
    const POINT points[]={{x-arrow.right,y},{x+arrow.right,y},{x,y+arrow.bottom}};
    const auto oldBrush=SelectObject(dc,brush(dc,accent));
    const auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
    Polygon(dc,points,3);
    SelectObject(dc,oldPen);
    SelectObject(dc,oldBrush);
}
LRESULT CALLBACK shortcutAppearance(HWND control,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        paintShortcut(control,BeginPaint(control,&paint));
        EndPaint(control,&paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        paintShortcut(control,reinterpret_cast<HDC>(wp));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCDESTROY:
        RemoveWindowSubclass(control,shortcutAppearance,id);
        break;
    }
    const auto result=DefSubclassProc(control,message,wp,lp);
    switch (message) {
    case WM_SETFOCUS: case WM_KILLFOCUS: case CB_SETCURSEL: case CB_SHOWDROPDOWN:
        InvalidateRect(control,nullptr,FALSE);
        break;
    }
    return result;
}
#endif
}

SettingsAppearance::~SettingsAppearance() {
    if (heading) DeleteObject(heading);
}
void SettingsAppearance::attach(HWND dialog) {
    constexpr int buttons[]={IDC_ROUND_RPM,IDC_ROUND_DAMAGE,IDC_RELOAD_RPM,IDC_MAGAZINE_RPM,IDOK};
    for (int id : buttons)
        if (const auto control=GetDlgItem(dialog,id)) SetWindowSubclass(control,buttonAppearance,1,0);
#ifndef SDK_TARGET_LE2
    const auto combo=GetDlgItem(dialog,IDC_SETTINGS_HOTKEY);
    const auto height=units(dialog,0,13).bottom;
    SendMessageW(combo,CB_SETITEMHEIGHT,-1,height);
    SendMessageW(combo,CB_SETITEMHEIGHT,0,height);
    SetWindowSubclass(combo,shortcutAppearance,1,0);
#endif
    LOGFONTW font{};
    const auto normal=reinterpret_cast<HFONT>(SendMessageW(dialog,WM_GETFONT,0,0));
    if (!heading && normal && GetObjectW(normal,sizeof(font),&font)) {
        font.lfWeight=FW_SEMIBOLD;
        font.lfHeight=MulDiv(font.lfHeight,3,2);
        heading=CreateFontIndirectW(&font);
    }
    if (heading) SendDlgItemMessageW(dialog,IDC_DISPLAY_TITLE,WM_SETFONT,reinterpret_cast<WPARAM>(heading),FALSE);
}
std::optional<INT_PTR> SettingsAppearance::message(HWND dialog,UINT msg,WPARAM wp,LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc=BeginPaint(dialog,&paint);
        RECT bounds{};
        GetClientRect(dialog,&bounds);
        fill(dc,bounds,panel);
        fill(dc,{1,1,bounds.right-1,units(dialog,0,39).bottom},band);
        fill(dc,{1,units(dialog,0,footerTop).bottom,bounds.right-1,bounds.bottom-1},band);
        fill(dc,{1,1,bounds.right-1,units(dialog,0,2).bottom},accent);
        frame(dc,bounds,border);
        EndPaint(dialog,&paint);
        return TRUE;
    }
#ifndef SDK_TARGET_LE2
    case WM_DRAWITEM:
        if (wp==IDC_SETTINGS_HOTKEY) {
            const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            fill(item.hDC,item.rcItem,item.itemState & ODS_SELECTED ? hover : row);
            drawShortcut(item.hwndItem,item.hDC,item.rcItem,
                item.itemID==static_cast<UINT>(-1) ? CB_ERR : static_cast<LRESULT>(item.itemID));
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wp)==IDC_SETTINGS_HOTKEY) InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);
        break;
#endif
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC: {
        const auto dc=reinterpret_cast<HDC>(wp);
        const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        const bool inBand=id==IDC_DISPLAY_TITLE || id==IDC_DISPLAY_SUBTITLE
            || id==IDC_CLOSE_SHORTCUT || id==IDC_DISPLAY_ERROR;
        const auto background=inBand ? band : panel;
        SetTextColor(dc,id==IDC_DISPLAY_ERROR ? error : id==IDC_DISPLAY_TITLE || msg==WM_CTLCOLORLISTBOX ? ink :
            inBand ? muted : accent);
        SetBkColor(dc,background);
        return reinterpret_cast<INT_PTR>(brush(dc,background));
    }
    case WM_NCHITTEST: {
        POINT cursor{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(dialog,&cursor);
        RECT header{};
        GetClientRect(dialog,&header);
        header.bottom=units(dialog,0,39).bottom;
        if (PtInRect(&header,cursor)) {
            SetWindowLongPtrW(dialog,DWLP_MSGRESULT,HTCAPTION);
            return TRUE;
        }
        break;
    }
    }
    return {};
}
}
