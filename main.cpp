// main.cpp - TTS阅读器 主程序（纯原生Win32，浅色简洁，绿色便携）
#include "common.h"
#include "book.h"
#include "tts.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <richedit.h>
#include <windowsx.h>

#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")

#define IDC_IMPORT      1001
#define IDC_DELETE      1002
#define IDC_SETTINGS    1003
#define IDC_APP_HELP        1004
#define IDC_MODE_SHELF  1010
#define IDC_MODE_TOC    1011
#define IDC_MODE_SEARCH 1012
#define IDC_SEARCH_EDIT 1013
#define IDC_SEARCH_BTN  1014
#define IDC_LEFT_LIST   1015
#define IDC_READER      1016
#define IDC_PLAY        1020
#define IDC_STOP        1021
#define IDC_PREV        1022
#define IDC_NEXT        1023
#define IDC_SPEAKER     1024
#define IDC_SPEED       1025
#define IDC_SLEEP       1026
#define IDC_PROGRESS    1027
#define IDC_TTSSTATE    1028
#define IDC_STATUS      1029
#define IDC_CHAP_PREV   1030
#define IDC_CHAP_NEXT   1031
#define IDC_FOCUS_SEARCH 1032

#define IDC_S_PROVIDER  2001
#define IDC_S_APIURL    2002
#define IDC_S_APIKEY    2003
#define IDC_S_MODEL     2004
#define IDC_S_SPK_LIST  2010
#define IDC_S_SPK_NAME  2011
#define IDC_S_SPK_ID    2012
#define IDC_S_SPK_ADD   2013
#define IDC_S_SPK_UPD   2014
#define IDC_S_SPK_DEL   2015
#define IDC_S_CUST_URL  2020
#define IDC_S_CUST_HDR  2021
#define IDC_S_CUST_BODY 2022
#define IDC_S_CUST_PATH 2023
#define IDC_S_PREFETCH  2030
#define IDC_S_FONT      2031
#define IDC_S_LOG       2032
#define IDC_S_TEST      2033
#define IDC_S_SAVE      2034

static HINSTANCE g_hInst;
static HWND g_hMain=nullptr,g_hReader=nullptr,g_hLeftList=nullptr,g_hSearchEdit=nullptr,g_hSearchBtn=nullptr;
static HWND g_hPlay,g_hStop,g_hPrev,g_hNext,g_hSpeaker,g_hSpeed,g_hSleep,g_hProgress,g_hTtsState,g_hStatus;
static HWND g_hModeShelf,g_hModeToc,g_hModeSearch,g_hSettings=nullptr;
static HFONT g_hUiFont=nullptr;
static HACCEL g_hAccel=nullptr;
static Book g_book;
static int g_chap=0,g_bookIdx=-1,g_leftMode=0;
static std::wstring g_display,g_lastQuery;
static std::vector<TtsSentence> g_sents;
static std::vector<SearchHit> g_hits;
static TtsPlayer g_player;
static int g_hiStart=-1,g_hiEnd=-1;
static long long g_sleepDeadline=0;
static bool g_listGuard=false;

struct SCtrls{
    HWND provider,apiurl,apikey,model,spkList,spkName,spkId,custUrl,custHdr,custBody,custPath,prefetch,font,log,test,save;
};
static SCtrls g_sc{};
static std::vector<Speaker> g_spk;

static std::wstring GetText(HWND h){
    int n=GetWindowTextLengthW(h);
    std::wstring s(n+1,0);
    if(n>=0)GetWindowTextW(h,&s[0],n+1);
    s.resize(n>0?n:0);
    return s;
}
static HWND Ctl(HWND p,const wchar_t* cls,const wchar_t* txt,DWORD style,int id,int x,int y,int w,int h){
    HWND c=CreateWindowExW(0,cls,txt,WS_CHILD|WS_VISIBLE|style,x,y,w,h,p,(HMENU)(INT_PTR)id,g_hInst,nullptr);
    if(c&&g_hUiFont)SendMessageW(c,WM_SETFONT,(WPARAM)g_hUiFont,TRUE);
    return c;
}

// ---------------- 阅读区 ----------------
static void ApplyReaderFont(){
    CHARFORMAT2W cf{}; cf.cbSize=sizeof(cf);
    cf.dwMask=CFM_FACE|CFM_SIZE|CFM_COLOR;
    cf.crTextColor=RGB(32,32,32);
    cf.yHeight=g_cfg.fontSize*20;
    wcscpy_s(cf.szFaceName,L"Microsoft YaHei UI");
    SendMessageW(g_hReader,EM_SETCHARFORMAT,SCF_ALL,(LPARAM)&cf);
    CHARRANGE all{0,-1};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&all);
    PARAFORMAT2 pf{}; pf.cbSize=sizeof(pf);
    pf.dwMask=PFM_SPACEAFTER; pf.dySpaceAfter=140;
    SendMessageW(g_hReader,EM_SETPARAFORMAT,0,(LPARAM)&pf);
    CHARRANGE zero{0,0};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&zero);
}
static int FirstVisibleChar(){
    int line=(int)SendMessageW(g_hReader,EM_GETFIRSTVISIBLELINE,0,0);
    return (int)SendMessageW(g_hReader,EM_LINEINDEX,line,0);
}
static void ScrollToChar(int pos){
    int line=(int)SendMessageW(g_hReader,EM_EXLINEFROMCHAR,0,pos);
    int first=(int)SendMessageW(g_hReader,EM_GETFIRSTVISIBLELINE,0,0);
    RECT rc; GetClientRect(g_hReader,&rc);
    int lineH=g_cfg.fontSize*2+8;
    int visible=rc.bottom/lineH; if(visible<4)visible=4;
    if(line<first||line>first+visible-3){
        int delta=line-first-visible/3;
        SendMessageW(g_hReader,EM_LINESCROLL,0,delta);
    }
}
static void ClearHighlight(){
    if(g_hiStart<0)return;
    CHARRANGE cr{g_hiStart,g_hiEnd};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&cr);
    CHARFORMAT2W cf{}; cf.cbSize=sizeof(cf);
    cf.dwMask=CFM_BACKCOLOR; cf.crBackColor=RGB(255,255,255);
    SendMessageW(g_hReader,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&cf);
    g_hiStart=g_hiEnd=-1;
}
static void SetHighlight(int s,int e){
    ClearHighlight();
    CHARRANGE cr{s,e};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&cr);
    CHARFORMAT2W cf{}; cf.cbSize=sizeof(cf);
    cf.dwMask=CFM_BACKCOLOR; cf.crBackColor=RGB(255,235,150);
    SendMessageW(g_hReader,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&cf);
    CHARRANGE collapse{e,e};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&collapse);
    g_hiStart=s; g_hiEnd=e;
    ScrollToChar(s);
}
static void UpdateStatus(){
    if(g_bookIdx<0||g_book.chapters.empty()){
        SetWindowTextW(g_hStatus,L"未打开图书 · 点击“导入”或拖入 TXT / MD / EPUB 文件");
        return;
    }
    long long total=(long long)g_book.text.size();
    long long pos=g_book.chapters[g_chap].start+FirstVisibleChar();
    int pct=total>0?(int)(pos*100/total):0;
    wchar_t b[512];
    swprintf(b,512,L"《%s》  第%d/%d章 · 全书%d%% · 约%llu万字",
        g_book.title.c_str(),g_chap+1,(int)g_book.chapters.size(),pct,(unsigned long long)(total/10000));
    SetWindowTextW(g_hStatus,b);
}
static void SaveProgress(){
    if(g_bookIdx<0||g_bookIdx>=(int)g_cfg.books.size())return;
    int off=FirstVisibleChar();
    int cur=g_player.GetCur();
    if(cur>=0&&cur<(int)g_sents.size())off=g_sents[cur].start;
    g_cfg.books[g_bookIdx].chap=g_chap;
    g_cfg.books[g_bookIdx].off=off;
    g_cfg.books[g_bookIdx].last=(long long)time(nullptr);
    SaveConfig();
}
static void LoadChapter(int i,int off=-1){
    if(g_bookIdx<0||i<0||i>=(int)g_book.chapters.size())return;
    g_player.Stop();
    g_chap=i;
    const Chapter& c=g_book.chapters[i];
    g_display=g_book.text.substr(c.start,c.end-c.start);
    ReplaceAll(g_display,L"\n",L"\r");
    SetWindowTextW(g_hReader,g_display.c_str());
    ApplyReaderFont();
    g_sents=SplitSentences(g_display);
    g_hiStart=g_hiEnd=-1;
    if(off>0){
        ScrollToChar(off);
        CHARRANGE cr{off,off};
        SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&cr);
    }
    if(g_leftMode==1){
        g_listGuard=true;
        SendMessageW(g_hLeftList,LB_SETCURSEL,g_chap,0);
        g_listGuard=false;
    }
    UpdateStatus();
    SaveProgress();
}

// ---------------- 左侧列表 ----------------
static void RefreshShelf(){
    SendMessageW(g_hLeftList,LB_RESETCONTENT,0,0);
    std::vector<int> order(g_cfg.books.size());
    for(size_t i=0;i<order.size();i++)order[i]=(int)i;
    std::sort(order.begin(),order.end(),[](int a,int b){ return g_cfg.books[a].last>g_cfg.books[b].last; });
    for(int idx:order){
        const BookEntry& e=g_cfg.books[idx];
        std::wstring ext=e.file.substr(e.file.find_last_of('.')+1);
        wchar_t b[600];
        swprintf(b,600,L"%s  [%s]  第%d章",e.title.c_str(),ext.c_str(),e.chap+1);
        int p=(int)SendMessageW(g_hLeftList,LB_ADDSTRING,0,(LPARAM)b);
        SendMessageW(g_hLeftList,LB_SETITEMDATA,p,idx);
    }
}
static void RefreshToc(){
    SendMessageW(g_hLeftList,LB_RESETCONTENT,0,0);
    for(size_t i=0;i<g_book.chapters.size();i++){
        int p=(int)SendMessageW(g_hLeftList,LB_ADDSTRING,0,(LPARAM)g_book.chapters[i].title.c_str());
        SendMessageW(g_hLeftList,LB_SETITEMDATA,p,(int)i);
    }
    g_listGuard=true;
    SendMessageW(g_hLeftList,LB_SETCURSEL,g_chap,0);
    g_listGuard=false;
}
static void RefreshSearch(){
    SendMessageW(g_hLeftList,LB_RESETCONTENT,0,0);
    for(size_t i=0;i<g_hits.size();i++){
        wchar_t b[600];
        swprintf(b,600,L"[第%d章] %s",g_hits[i].chap+1,g_hits[i].context.c_str());
        int p=(int)SendMessageW(g_hLeftList,LB_ADDSTRING,0,(LPARAM)b);
        SendMessageW(g_hLeftList,LB_SETITEMDATA,p,(int)i);
    }
}
static void Layout(){
    if(!g_hMain)return;
    RECT rc; GetClientRect(g_hMain,&rc);
    int W=rc.right,H=rc.bottom,pad=8;
    int x=pad,y=pad,bh=30;
    MoveWindow(g_hMain?GetDlgItem(g_hMain,IDC_IMPORT):nullptr,x,y,80,bh,TRUE); x+=88;
    MoveWindow(GetDlgItem(g_hMain,IDC_DELETE),x,y,80,bh,TRUE); x+=88;
    MoveWindow(GetDlgItem(g_hMain,IDC_SETTINGS),x,y,80,bh,TRUE); x+=88;
    MoveWindow(GetDlgItem(g_hMain,IDC_APP_HELP),x,y,60,bh,TRUE);
    int leftW=240,top=46,barTop=H-118,bottom=barTop-6;
    int mw=(leftW-4)/3;
    MoveWindow(g_hModeShelf,pad,top,mw,26,TRUE);
    MoveWindow(g_hModeToc,pad+mw+2,top,mw,26,TRUE);
    MoveWindow(g_hModeSearch,pad+2*(mw+2),top,mw,26,TRUE);
    int listTop=top+30;
    if(g_leftMode==2){
        MoveWindow(g_hSearchEdit,pad,listTop,leftW-60,24,TRUE);
        MoveWindow(g_hSearchBtn,pad+leftW-56,listTop,56,24,TRUE);
        listTop+=28;
    }
    MoveWindow(g_hLeftList,pad,listTop,leftW,bottom-listTop,TRUE);
    int rx=pad+leftW+8;
    MoveWindow(g_hReader,rx,top,W-rx-pad,bottom-top,TRUE);
    x=pad;
    MoveWindow(g_hPrev,x,barTop,50,30,TRUE); x+=54;
    MoveWindow(g_hPlay,x,barTop,70,30,TRUE); x+=74;
    MoveWindow(g_hStop,x,barTop,50,30,TRUE); x+=54;
    MoveWindow(g_hNext,x,barTop,50,30,TRUE); x+=58;
    MoveWindow(g_hSpeaker,x,barTop,150,200,TRUE); x+=158;
    MoveWindow(g_hSpeed,x,barTop,70,200,TRUE); x+=78;
    MoveWindow(g_hSleep,x,barTop,90,200,TRUE);
    MoveWindow(g_hTtsState,pad,barTop+38,140,20,TRUE);
    MoveWindow(g_hProgress,pad+148,barTop+38,W-pad-148-pad,20,TRUE);
    MoveWindow(g_hStatus,pad,H-22,W-2*pad,18,TRUE);
}
static void SetLeftMode(int m){
    g_leftMode=m;
    ShowWindow(g_hSearchEdit,m==2?SW_SHOW:SW_HIDE);
    ShowWindow(g_hSearchBtn,m==2?SW_SHOW:SW_HIDE);
    if(m==0)RefreshShelf();
    else if(m==1)RefreshToc();
    else RefreshSearch();
    Layout();
}

// ---------------- 图书管理 ----------------
static void OpenBook(int idx){
    if(idx<0||idx>=(int)g_cfg.books.size())return;
    std::wstring path=BooksDir()+L"\\"+g_cfg.books[idx].file;
    HCURSOR old=SetCursor(LoadCursor(nullptr,IDC_WAIT));
    Book b;
    bool ok=LoadBook(path,b);
    SetCursor(old);
    if(!ok){ MessageBoxW(g_hMain,L"打开失败，详见日志。",L"提示",MB_ICONWARNING); return; }
    g_book=std::move(b);
    g_bookIdx=idx;
    int ch=g_cfg.books[idx].chap;
    if(ch<0||ch>=(int)g_book.chapters.size())ch=0;
    LoadChapter(ch,g_cfg.books[idx].off);
    SetLeftMode(1);
}
static void ImportFiles(const std::vector<std::wstring>& paths){
    int lastIdx=-1;
    static unsigned long long seq=0;
    for(auto& p:paths){
        HCURSOR old=SetCursor(LoadCursor(nullptr,IDC_WAIT));
        Book b;
        bool ok=LoadBook(p,b);
        SetCursor(old);
        if(!ok){ MessageBoxW(g_hMain,(L"无法导入: "+p).c_str(),L"提示",MB_ICONWARNING); continue; }
        size_t k=p.find_last_of(L"\\/");
        std::wstring name=k==std::wstring::npos?p:p.substr(k+1);
        wchar_t uq[64]; swprintf(uq,64,L"%llu_%llu_",(unsigned long long)time(nullptr),(unsigned long long)(++seq));
        std::wstring destName=uq+name;
        std::wstring dest=BooksDir()+L"\\"+destName;
        if(!CopyFileW(p.c_str(),dest.c_str(),FALSE)){ LogError(L"复制失败: "+dest); continue; }
        BookEntry e; e.file=destName; e.title=b.title; e.last=(long long)time(nullptr);
        g_cfg.books.push_back(e);
        lastIdx=(int)g_cfg.books.size()-1;
        g_book=std::move(b);
        g_bookIdx=lastIdx;
        g_chap=0;
        LoadChapter(0);
    }
    SaveConfig();
    RefreshShelf();
    if(lastIdx>=0)SetLeftMode(1);
}
static void DeleteSelectedBook(){
    if(g_leftMode!=0){ MessageBoxW(g_hMain,L"请先切换到“书架”，选中要删除的书。",L"提示",MB_ICONINFORMATION); return; }
    int sel=(int)SendMessageW(g_hLeftList,LB_GETCURSEL,0,0);
    if(sel<0)return;
    int idx=(int)SendMessageW(g_hLeftList,LB_GETITEMDATA,sel,0);
    if(idx<0||idx>=(int)g_cfg.books.size())return;
    std::wstring msg=L"删除《"+g_cfg.books[idx].title+L"》？将同时删除本地副本。";
    if(MessageBoxW(g_hMain,msg.c_str(),L"确认",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
    DeleteFileW((BooksDir()+L"\\"+g_cfg.books[idx].file).c_str());
    if(idx==g_bookIdx){
        g_player.Stop();
        g_book=Book(); g_bookIdx=-1; g_sents.clear(); g_display.clear();
        SetWindowTextW(g_hReader,L"");
    }else if(g_bookIdx>idx)g_bookIdx--;
    g_cfg.books.erase(g_cfg.books.begin()+idx);
    SaveConfig();
    RefreshShelf();
    UpdateStatus();
}

// ---------------- 搜索 ----------------
static void DoSearch(){
    if(g_bookIdx<0){ MessageBoxW(g_hMain,L"请先打开图书。",L"提示",MB_ICONINFORMATION); return; }
    g_lastQuery=Trim(GetText(g_hSearchEdit));
    if(g_lastQuery.empty())return;
    g_hits=FindAll(g_book,g_lastQuery);
    RefreshSearch();
    wchar_t b[128]; swprintf(b,128,L"搜索“%s”：找到 %d 处",g_lastQuery.c_str(),(int)g_hits.size());
    SetWindowTextW(g_hStatus,b);
}
static void JumpToHit(int i){
    if(i<0||i>=(int)g_hits.size())return;
    LoadChapter(g_hits[i].chap,g_hits[i].off);
    int e=g_hits[i].off+(int)g_lastQuery.size();
    CHARRANGE cr{g_hits[i].off,e};
    SendMessageW(g_hReader,EM_EXSETSEL,0,(LPARAM)&cr);
    ScrollToChar(g_hits[i].off);
}

// ---------------- TTS ----------------
static void RefreshSpeakerCombo(){
    SendMessageW(g_hSpeaker,CB_RESETCONTENT,0,0);
    for(auto& s:g_cfg.speakers)SendMessageW(g_hSpeaker,CB_ADDSTRING,0,(LPARAM)s.name.c_str());
    if(g_cfg.activeSpeaker>=0&&g_cfg.activeSpeaker<(int)g_cfg.speakers.size())
        SendMessageW(g_hSpeaker,CB_SETCURSEL,g_cfg.activeSpeaker,0);
}
static void RefreshSpeedCombo(){
    SendMessageW(g_hSpeed,CB_RESETCONTENT,0,0);
    const wchar_t* items[]={L"0.75x",L"1.0x",L"1.25x",L"1.5x",L"2.0x"};
    double vals[]={0.75,1.0,1.25,1.5,2.0};
    for(auto s:items)SendMessageW(g_hSpeed,CB_ADDSTRING,0,(LPARAM)s);
    int best=1; double bd=1e9;
    for(int i=0;i<5;i++){ double d=fabs(vals[i]-g_cfg.speed); if(d<bd){bd=d;best=i;} }
    SendMessageW(g_hSpeed,CB_SETCURSEL,best,0);
}
static void RefreshSleepCombo(){
    SendMessageW(g_hSleep,CB_RESETCONTENT,0,0);
    const wchar_t* items[]={L"定时:关",L"10分钟",L"30分钟",L"60分钟"};
    for(auto s:items)SendMessageW(g_hSleep,CB_ADDSTRING,0,(LPARAM)s);
    int sel=0;
    if(g_cfg.sleepMin==10)sel=1; else if(g_cfg.sleepMin==30)sel=2; else if(g_cfg.sleepMin==60)sel=3;
    SendMessageW(g_hSleep,CB_SETCURSEL,sel,0);
}
static void BuildAndStart(int fromOff){
    if(g_bookIdx<0){ MessageBoxW(g_hMain,L"请先打开图书。",L"提示",MB_ICONINFORMATION); return; }
    g_sents=SplitSentences(g_display);
    if(g_sents.empty())return;
    int idx=0;
    for(size_t i=0;i<g_sents.size();i++)if(g_sents[i].end>fromOff){ idx=(int)i; break; }
    g_player.Start(g_sents,idx,g_chap);
}
static void TogglePlay(){
    int st=g_player.GetState();
    if(st==TtsPlayer::Playing||st==TtsPlayer::Buffering)g_player.Pause();
    else if(st==TtsPlayer::Paused)g_player.Resume();
    else BuildAndStart(FirstVisibleChar());
}

// ---------------- 设置窗口 ----------------
static void RefreshSpkList(){
    SendMessageW(g_sc.spkList,LB_RESETCONTENT,0,0);
    for(size_t i=0;i<g_spk.size();i++){
        std::wstring line=g_spk[i].name+L"    ["+g_spk[i].id+L"]";
        int p=(int)SendMessageW(g_sc.spkList,LB_ADDSTRING,0,(LPARAM)line.c_str());
        SendMessageW(g_sc.spkList,LB_SETITEMDATA,p,(int)i);
    }
}
static void SettingsFill(){
    SendMessageW(g_sc.provider,CB_RESETCONTENT,0,0);
    SendMessageW(g_sc.provider,CB_ADDSTRING,0,(LPARAM)L"Fish Audio");
    SendMessageW(g_sc.provider,CB_ADDSTRING,0,(LPARAM)L"自定义 HTTP");
    SendMessageW(g_sc.provider,CB_SETCURSEL,g_cfg.provider,0);
    SetWindowTextW(g_sc.apiurl,g_cfg.apiUrl.c_str());
    SetWindowTextW(g_sc.apikey,g_cfg.apiKey.c_str());
    SetWindowTextW(g_sc.model,g_cfg.model.c_str());
    SetWindowTextW(g_sc.custUrl,g_cfg.customUrl.c_str());
    std::wstring hdr=g_cfg.customHeaders; ReplaceAll(hdr,L"\n",L"\r\n");
    SetWindowTextW(g_sc.custHdr,hdr.c_str());
    std::wstring body=g_cfg.customBody; ReplaceAll(body,L"\n",L"\r\n");
    SetWindowTextW(g_sc.custBody,body.c_str());
    SetWindowTextW(g_sc.custPath,g_cfg.customRespPath.c_str());
    wchar_t b[16];
    swprintf(b,16,L"%d",g_cfg.prefetch); SetWindowTextW(g_sc.prefetch,b);
    swprintf(b,16,L"%d",g_cfg.fontSize); SetWindowTextW(g_sc.font,b);
    SendMessageW(g_sc.log,BM_SETCHECK,g_cfg.logEnabled?BST_CHECKED:BST_UNCHECKED,0);
    g_spk=g_cfg.speakers;
    RefreshSpkList();
}
static void SettingsApply(bool close){
    AppConfig c=g_cfg;
    c.provider=(int)SendMessageW(g_sc.provider,CB_GETCURSEL,0,0);
    c.apiUrl=Trim(GetText(g_sc.apiurl));
    c.apiKey=Trim(GetText(g_sc.apikey));
    c.model=Trim(GetText(g_sc.model));
    c.customUrl=Trim(GetText(g_sc.custUrl));
    c.customHeaders=GetText(g_sc.custHdr); ReplaceAll(c.customHeaders,L"\r\n",L"\n");
    c.customBody=GetText(g_sc.custBody); ReplaceAll(c.customBody,L"\r\n",L"\n");
    c.customRespPath=Trim(GetText(g_sc.custPath));
    c.prefetch=_wtoi(GetText(g_sc.prefetch).c_str());
    if(c.prefetch<5)c.prefetch=5; if(c.prefetch>15)c.prefetch=15;
    c.fontSize=_wtoi(GetText(g_sc.font).c_str());
    if(c.fontSize<10)c.fontSize=10; if(c.fontSize>28)c.fontSize=28;
    c.logEnabled=SendMessageW(g_sc.log,BM_GETCHECK,0,0)==BST_CHECKED;
    c.speakers=g_spk;
    if(c.speakers.empty())c.speakers.push_back({L"默认发音人",L"a688f2129bea41d1ae6042462892ecf8"});
    if(c.activeSpeaker>=(int)c.speakers.size())c.activeSpeaker=(int)c.speakers.size()-1;
    { std::lock_guard<std::mutex> lk(g_cfgM); g_cfg=c; }
    g_player.SetPrefetch(c.prefetch);
    g_player.Invalidate();
    RefreshSpeakerCombo(); RefreshSpeedCombo();
    if(g_bookIdx>=0)ApplyReaderFont();
    if(close){
        SaveConfig();
        EnableWindow(g_hMain,TRUE);
        SetForegroundWindow(g_hMain);
        DestroyWindow(g_hSettings);
        g_hSettings=nullptr;
    }
}
static void CreateSettings(){
    if(g_hSettings){ SetForegroundWindow(g_hSettings); return; }
    static bool reg=false;
    if(!reg){
        WNDCLASSW wc{};
        wc.lpfnWndProc=[](HWND h,UINT m,WPARAM w,LPARAM l)->LRESULT{
            extern LRESULT CALLBACK SettingsProc(HWND,UINT,WPARAM,LPARAM);
            return SettingsProc(h,m,w,l);
        };
        wc.hInstance=g_hInst;
        wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
        wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
        wc.lpszClassName=L"TTSReaderSettings";
        RegisterClassW(&wc);
        reg=true;
    }
    RECT rc{0,0,624,664};
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU;
    AdjustWindowRect(&rc,style,FALSE);
    RECT mr; GetWindowRect(g_hMain,&mr);
    int cx=mr.left+((mr.right-mr.left)-(rc.right-rc.left))/2;
    int cy=mr.top+((mr.bottom-mr.top)-(rc.bottom-rc.top))/2;
    g_hSettings=CreateWindowExW(WS_EX_DLGMODALFRAME,L"TTSReaderSettings",L"设置",style,
        cx,cy,rc.right-rc.left,rc.bottom-rc.top,g_hMain,nullptr,g_hInst,nullptr);
    EnableWindow(g_hMain,FALSE);
    ShowWindow(g_hSettings,SW_SHOW);
    SetForegroundWindow(g_hSettings);
}
LRESULT CALLBACK SettingsProc(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
    case WM_CREATE:{
        int x=12;
        Ctl(h,L"STATIC",L"TTS引擎:",0,0,x,15,70,20);
        g_sc.provider=Ctl(h,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,IDC_S_PROVIDER,90,12,200,200);
        Ctl(h,L"STATIC",L"API地址:",0,0,x,47,70,20);
        g_sc.apiurl=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_APIURL,90,44,510,24);
        Ctl(h,L"STATIC",L"API Key:",0,0,x,77,70,20);
        g_sc.apikey=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_APIKEY,90,74,510,24);
        Ctl(h,L"STATIC",L"模型:",0,0,x,107,70,20);
        g_sc.model=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_MODEL,90,104,120,24);
        Ctl(h,L"STATIC",L"Fish模型标识(如 s3 / s1)，按你的账户填写",0,0,220,107,380,20);
        Ctl(h,L"STATIC",L"发音人列表（选中后可编辑 / 删除，全部可改）:",0,0,x,138,500,20);
        g_sc.spkList=Ctl(h,L"LISTBOX",L"",WS_BORDER|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,IDC_S_SPK_LIST,x,158,588,96);
        Ctl(h,L"STATIC",L"名称:",0,0,x,261,40,20);
        g_sc.spkName=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_SPK_NAME,56,258,150,24);
        Ctl(h,L"STATIC",L"ID:",0,0,216,261,24,20);
        g_sc.spkId=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_SPK_ID,244,258,356,24);
        Ctl(h,L"BUTTON",L"添加",0,IDC_S_SPK_ADD,x,290,90,28);
        Ctl(h,L"BUTTON",L"修改选中",0,IDC_S_SPK_UPD,110,290,90,28);
        Ctl(h,L"BUTTON",L"删除选中",0,IDC_S_SPK_DEL,208,290,90,28);
        Ctl(h,L"STATIC",L"—— 自定义 HTTP 引擎（引擎选“自定义”时生效）——",0,0,x,330,580,20);
        Ctl(h,L"STATIC",L"URL:",0,0,x,353,40,20);
        g_sc.custUrl=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_CUST_URL,56,350,544,24);
        Ctl(h,L"STATIC",L"Headers（每行 Key: Value）:",0,0,x,380,300,20);
        g_sc.custHdr=Ctl(h,L"EDIT",L"",WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,IDC_S_CUST_HDR,x,400,588,52);
        Ctl(h,L"STATIC",L"Body模板（占位符 {text} {voice} {speed}）:",0,0,x,458,400,20);
        g_sc.custBody=Ctl(h,L"EDIT",L"",WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,IDC_S_CUST_BODY,x,478,588,60);
        Ctl(h,L"STATIC",L"响应JSON路径(空=直接音频):",0,0,x,547,190,20);
        g_sc.custPath=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_S_CUST_PATH,206,544,394,24);
        Ctl(h,L"STATIC",L"预读句数(5-15):",0,0,x,579,100,20);
        g_sc.prefetch=Ctl(h,L"EDIT",L"",WS_BORDER|ES_NUMBER|ES_AUTOHSCROLL,IDC_S_PREFETCH,112,576,50,24);
        Ctl(h,L"STATIC",L"字号(10-28):",0,0,180,579,90,20);
        g_sc.font=Ctl(h,L"EDIT",L"",WS_BORDER|ES_NUMBER|ES_AUTOHSCROLL,IDC_S_FONT,272,576,50,24);
        g_sc.log=Ctl(h,L"BUTTON",L"记录信息日志",BS_AUTOCHECKBOX,IDC_S_LOG,340,578,160,22);
        g_sc.test=Ctl(h,L"BUTTON",L"试听测试",0,IDC_S_TEST,x,616,120,30);
        g_sc.save=Ctl(h,L"BUTTON",L"保存并关闭",0,IDC_S_SAVE,470,616,130,30);
        SettingsFill();
        return 0;
    }
    case WM_COMMAND:{
        int id=LOWORD(w),code=HIWORD(w);
        if(id==IDC_S_SPK_LIST&&code==LBN_SELCHANGE){
            int sel=(int)SendMessageW(g_sc.spkList,LB_GETCURSEL,0,0);
            if(sel>=0&&sel<(int)g_spk.size()){
                SetWindowTextW(g_sc.spkName,g_spk[sel].name.c_str());
                SetWindowTextW(g_sc.spkId,g_spk[sel].id.c_str());
            }
            return 0;
        }
        if(id==IDC_S_SPK_ADD){
            Speaker s; s.name=Trim(GetText(g_sc.spkName)); s.id=Trim(GetText(g_sc.spkId));
            if(s.id.empty()){ MessageBoxW(h,L"请填写发音人ID。",L"提示",MB_ICONWARNING); return 0; }
            if(s.name.empty())s.name=L"发音人"+std::to_wstring(g_spk.size()+1);
            g_spk.push_back(s); RefreshSpkList();
            return 0;
        }
        if(id==IDC_S_SPK_UPD){
            int sel=(int)SendMessageW(g_sc.spkList,LB_GETCURSEL,0,0);
            if(sel<0||sel>=(int)g_spk.size())return 0;
            std::wstring id2=Trim(GetText(g_sc.spkId));
            if(id2.empty()){ MessageBoxW(h,L"ID不能为空。",L"提示",MB_ICONWARNING); return 0; }
            g_spk[sel].name=Trim(GetText(g_sc.spkName));
            g_spk[sel].id=id2;
            RefreshSpkList();
            return 0;
        }
        if(id==IDC_S_SPK_DEL){
            int sel=(int)SendMessageW(g_sc.spkList,LB_GETCURSEL,0,0);
            if(sel<0||sel>=(int)g_spk.size())return 0;
            g_spk.erase(g_spk.begin()+sel);
            RefreshSpkList();
            SetWindowTextW(g_sc.spkName,L""); SetWindowTextW(g_sc.spkId,L"");
            return 0;
        }
        if(id==IDC_S_TEST){
            SettingsApply(false);
            EnableWindow(g_sc.test,FALSE);
            std::thread(TestTtsThread,h).detach();
            return 0;
        }
        if(id==IDC_S_SAVE){ SettingsApply(true); return 0; }
        return 0;
    }
    case WM_TTS_TEST:{
        std::wstring* msg=(std::wstring*)l;
        EnableWindow(g_sc.test,TRUE);
        MessageBoxW(h,msg->c_str(),w?L"测试成功":L"测试失败",w?MB_ICONINFORMATION:MB_ICONERROR);
        delete msg;
        return 0;
    }
    case WM_CLOSE:
        EnableWindow(g_hMain,TRUE);
        SetForegroundWindow(g_hMain);
        g_hSettings=nullptr;
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h,m,w,l);
}

// ---------------- 阅读区子类（双击从该句朗读） ----------------
static LRESULT CALLBACK ReaderSubclass(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(m==WM_LBUTTONDBLCLK){
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        LRESULT r=SendMessageW(h,EM_CHARFROMPOS,0,(LPARAM)&pt);
        int pos=(int)LOWORD(r);
        if(g_sents.empty())g_sents=SplitSentences(g_display);
        int idx=0;
        for(size_t i=0;i<g_sents.size();i++)if(pos<g_sents[i].end){ idx=(int)i; break; }
        if(!g_sents.empty())g_player.Start(g_sents,idx,g_chap);
        return 0;
    }
    return DefSubclassProc(h,m,w,l);
}

// ---------------- 主窗口 ----------------
static void ShowHelp(){
    MessageBoxW(g_hMain,
        L"【基本操作】\n"
        L"· 导入 / 拖入 TXT、MD、EPUB 图书\n"
        L"· 左侧：书架 / 目录 / 搜索 三种视图\n"
        L"· 双击正文任意句子：从该句开始朗读\n\n"
        L"【快捷键】\n"
        L"空格 播放/暂停    ←/→ 上/下一句(停止时翻页章)\n"
        L"↑/↓ 上/下一章    Ctrl+F 搜索\n\n"
        L"【TTS】\n"
        L"· 默认 Fish Audio，先在设置里填 API Key 并试听\n"
        L"· 模型默认 s3(3.0)，可按账户改为 s1 等\n"
        L"· 发音人可增改删；预读句数5-15（5线程并发预读），音频全部在内存\n\n"
        L"【便携】\n"
        L"所有数据在 exe 旁 data 目录；日志 data\\logs\\app.log",
        L"使用帮助",MB_ICONINFORMATION);
}
static LRESULT CALLBACK MainProc(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
    case WM_CREATE:{
        g_hUiFont=CreateFontW(-13,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        Ctl(h,L"BUTTON",L"导入",0,IDC_IMPORT,0,0,80,30);
        Ctl(h,L"BUTTON",L"删除",0,IDC_DELETE,0,0,80,30);
        Ctl(h,L"BUTTON",L"设置",0,IDC_SETTINGS,0,0,80,30);
        Ctl(h,L"BUTTON",L"帮助",0,IDC_APP_HELP,0,0,60,30);
        g_hModeShelf=Ctl(h,L"BUTTON",L"书架",0,IDC_MODE_SHELF,0,0,78,26);
        g_hModeToc=Ctl(h,L"BUTTON",L"目录",0,IDC_MODE_TOC,0,0,78,26);
        g_hModeSearch=Ctl(h,L"BUTTON",L"搜索",0,IDC_MODE_SEARCH,0,0,78,26);
        g_hSearchEdit=Ctl(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,IDC_SEARCH_EDIT,0,0,180,24);
        g_hSearchBtn=Ctl(h,L"BUTTON",L"查找",0,IDC_SEARCH_BTN,0,0,56,24);
        g_hLeftList=Ctl(h,L"LISTBOX",L"",WS_BORDER|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,IDC_LEFT_LIST,0,0,240,300);
        g_hReader=Ctl(h,MSFTEDIT_CLASS,L"",WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|ES_NOHIDESEL,IDC_READER,0,0,600,400);
        SendMessageW(g_hReader,EM_SETBKGNDCOLOR,0,RGB(255,255,255));
        SetWindowSubclass(g_hReader,ReaderSubclass,1,0);
        g_hPrev=Ctl(h,L"BUTTON",L"上句",0,IDC_PREV,0,0,50,30);
        g_hPlay=Ctl(h,L"BUTTON",L"朗读",0,IDC_PLAY,0,0,70,30);
        g_hStop=Ctl(h,L"BUTTON",L"停止",0,IDC_STOP,0,0,50,30);
        g_hNext=Ctl(h,L"BUTTON",L"下句",0,IDC_NEXT,0,0,50,30);
        g_hSpeaker=Ctl(h,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,IDC_SPEAKER,0,0,150,200);
        g_hSpeed=Ctl(h,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,IDC_SPEED,0,0,70,200);
        g_hSleep=Ctl(h,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,IDC_SLEEP,0,0,90,200);
        g_hTtsState=Ctl(h,L"STATIC",L"已停止",0,IDC_TTSSTATE,0,0,140,20);
        g_hProgress=Ctl(h,PROGRESS_CLASSW,L"",0,IDC_PROGRESS,0,0,300,20);
        SendMessageW(g_hProgress,PBM_SETRANGE32,0,100);
        g_hStatus=Ctl(h,L"STATIC",L"",0,IDC_STATUS,0,0,600,18);
        ShowWindow(g_hSearchEdit,SW_HIDE);
        ShowWindow(g_hSearchBtn,SW_HIDE);
        RefreshSpeakerCombo(); RefreshSpeedCombo(); RefreshSleepCombo();
        SetTimer(h,1,1000,nullptr);
        SetTimer(h,2,5000,nullptr);
        DragAcceptFiles(h,TRUE);
        return 0;
    }
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO:{
        MINMAXINFO* mm=(MINMAXINFO*)l;
        mm->ptMinTrackSize.x=980; mm->ptMinTrackSize.y=640;
        return 0;
    }
    case WM_DROPFILES:{
        HDROP dr=(HDROP)w;
        UINT n=DragQueryFileW(dr,0xFFFFFFFF,nullptr,0);
        std::vector<std::wstring> paths;
        for(UINT i=0;i<n;i++){
            wchar_t buf[MAX_PATH];
            DragQueryFileW(dr,i,buf,MAX_PATH);
            paths.push_back(buf);
        }
        DragFinish(dr);
        ImportFiles(paths);
        return 0;
    }
    case WM_COMMAND:{
        int id=LOWORD(w),code=HIWORD(w);
        switch(id){
        case IDC_IMPORT:{
            wchar_t buf[65536]={0};
            OPENFILENAMEW ofn{}; ofn.lStructSize=sizeof(ofn);
            ofn.hwndOwner=h;
            ofn.lpstrFilter=L"图书文件\0*.txt;*.md;*.markdown;*.epub\0所有文件\0*.*\0";
            ofn.lpstrFile=buf; ofn.nMaxFile=65536;
            ofn.Flags=OFN_ALLOWMULTISELECT|OFN_FILEMUSTEXIST|OFN_EXPLORER;
            if(GetOpenFileNameW(&ofn)){
                std::vector<std::wstring> paths;
                wchar_t* p=buf;
                std::wstring dir=p; p+=dir.size()+1;
                if(*p){ while(*p){ paths.push_back(dir+L"\\"+p); p+=wcslen(p)+1; } }
                else paths.push_back(dir);
                ImportFiles(paths);
            }
            return 0;
        }
        case IDC_DELETE: DeleteSelectedBook(); return 0;
        case IDC_SETTINGS: CreateSettings(); return 0;
        case IDC_APP_HELP: ShowHelp(); return 0;
        case IDC_MODE_SHELF: SetLeftMode(0); return 0;
        case IDC_MODE_TOC: SetLeftMode(1); return 0;
        case IDC_MODE_SEARCH: SetLeftMode(2); SetFocus(g_hSearchEdit); return 0;
        case IDC_SEARCH_BTN: DoSearch(); return 0;
        case IDC_FOCUS_SEARCH: SetLeftMode(2); SetFocus(g_hSearchEdit); return 0;
        case IDC_PLAY: TogglePlay(); return 0;
        case IDC_STOP: g_player.Stop(); return 0;
        case IDC_PREV:
            if(g_player.GetState()==TtsPlayer::Stopped){ if(g_chap>0)LoadChapter(g_chap-1); }
            else g_player.Prev();
            return 0;
        case IDC_NEXT:
            if(g_player.GetState()==TtsPlayer::Stopped){ if(g_chap+1<(int)g_book.chapters.size())LoadChapter(g_chap+1); }
            else g_player.Next();
            return 0;
        case IDC_CHAP_PREV: if(g_chap>0)LoadChapter(g_chap-1); return 0;
        case IDC_CHAP_NEXT: if(g_chap+1<(int)g_book.chapters.size())LoadChapter(g_chap+1); return 0;
        case IDC_LEFT_LIST:
            if(g_listGuard)return 0;
            if(code==LBN_DBLCLK&&g_leftMode==0){
                int sel=(int)SendMessageW(g_hLeftList,LB_GETCURSEL,0,0);
                if(sel>=0)OpenBook((int)SendMessageW(g_hLeftList,LB_GETITEMDATA,sel,0));
            }else if(code==LBN_SELCHANGE){
                int sel=(int)SendMessageW(g_hLeftList,LB_GETCURSEL,0,0);
                if(sel<0)return 0;
                int data=(int)SendMessageW(g_hLeftList,LB_GETITEMDATA,sel,0);
                if(g_leftMode==1)LoadChapter(data);
                else if(g_leftMode==2)JumpToHit(data);
            }
            return 0;
        case IDC_SPEAKER:
            if(code==CBN_SELCHANGE){
                g_cfg.activeSpeaker=(int)SendMessageW(g_hSpeaker,CB_GETCURSEL,0,0);
                SaveConfig(); g_player.Invalidate();
            }
            return 0;
        case IDC_SPEED:{
            if(code==CBN_SELCHANGE){
                double vals[]={0.75,1.0,1.25,1.5,2.0};
                int sel=(int)SendMessageW(g_hSpeed,CB_GETCURSEL,0,0);
                if(sel>=0&&sel<5){ g_cfg.speed=vals[sel]; SaveConfig(); g_player.Invalidate(); }
            }
            return 0;
        }
        case IDC_SLEEP:{
            if(code==CBN_SELCHANGE){
                int vals[]={0,10,30,60};
                int sel=(int)SendMessageW(g_hSleep,CB_GETCURSEL,0,0);
                g_cfg.sleepMin=(sel>=0&&sel<4)?vals[sel]:0;
                g_sleepDeadline=g_cfg.sleepMin>0?(long long)time(nullptr)+g_cfg.sleepMin*60:0;
                SaveConfig();
            }
            return 0;
        }
        }
        return 0;
    }
    case WM_TTS_SENT:{
        int idx=(int)w,chap=(int)l;
        if(chap==g_chap&&idx>=0&&idx<(int)g_sents.size()){
            SetHighlight(g_sents[idx].start,g_sents[idx].end);
            wchar_t b[64]; swprintf(b,64,L"朗读中 句%d/%d",idx+1,(int)g_sents.size());
            SetWindowTextW(g_hTtsState,b);
            UpdateStatus();
        }
        return 0;
    }
    case WM_TTS_PROG:
        SendMessageW(g_hProgress,PBM_SETPOS,w,0);
        return 0;
    case WM_TTS_STATE:{
        int st=(int)w;
        const wchar_t* txt=L"已停止";
        const wchar_t* btn=L"朗读";
        if(st==TtsPlayer::Playing){ txt=L"朗读中"; btn=L"暂停"; }
        else if(st==TtsPlayer::Paused){ txt=L"已暂停"; btn=L"继续"; }
        else if(st==TtsPlayer::Buffering){ txt=L"缓冲中"; btn=L"暂停"; }
        else SendMessageW(g_hProgress,PBM_SETPOS,0,0);
        SetWindowTextW(g_hTtsState,txt);
        SetWindowTextW(g_hPlay,btn);
        return 0;
    }
    case WM_TTS_ERR:{
        std::wstring* e=(std::wstring*)l;
        SetWindowTextW(g_hTtsState,L"出错(详见日志)");
        delete e;
        return 0;
    }
    case WM_TTS_CHDONE:{
        if((int)w==g_chap){
            if(g_chap+1<(int)g_book.chapters.size()){
                LoadChapter(g_chap+1);
                BuildAndStart(0);
            }else{
                SetWindowTextW(g_hTtsState,L"全书读完");
            }
        }
        return 0;
    }
    case WM_TIMER:
        if(w==1){
            if(g_sleepDeadline>0&&(long long)time(nullptr)>=g_sleepDeadline){
                g_sleepDeadline=0; g_cfg.sleepMin=0;
                g_player.Stop();
                SendMessageW(g_hSleep,CB_SETCURSEL,0,0);
                SaveConfig();
                SetWindowTextW(g_hTtsState,L"定时已到,停止");
            }
        }else if(w==2){
            SaveProgress();
            UpdateStatus();
        }
        return 0;
    case WM_CLOSE:
        SaveProgress();
        g_player.Quit();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h,1); KillTimer(h,2);
        if(g_hUiFont){ DeleteObject(g_hUiFont); g_hUiFont=nullptr; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h,m,w,l);
}

int WINAPI wWinMain(HINSTANCE hInst,HINSTANCE,LPWSTR,int nCmdShow){
    HANDLE mtx=CreateMutexW(nullptr,TRUE,L"TTSReader_SingleInstance");
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        HWND prev=FindWindowW(L"TTSReaderMain",nullptr);
        if(prev){ ShowWindow(prev,SW_RESTORE); SetForegroundWindow(prev); }
        return 0;
    }
    SetProcessDPIAware();
    g_hInst=hInst;
    EnsureDirs();
    LoadConfig();
    SetUnhandledExceptionFilter(CrashFilter);
    LogInfo(L"===== TTS阅读器启动 =====");
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{}; icc.dwSize=sizeof(icc); icc.dwICC=ICC_BAR_CLASSES|ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    if(!LoadLibraryW(L"Msftedit.dll")){
        MessageBoxW(nullptr,L"RichEdit 组件加载失败。",L"错误",MB_ICONERROR);
        return 1;
    }
    WNDCLASSW wc{};
    wc.style=CS_DBLCLKS;
    wc.lpfnWndProc=MainProc;
    wc.hInstance=hInst;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    wc.lpszClassName=L"TTSReaderMain";
    wc.hIcon=LoadIcon(nullptr,IDI_APPLICATION);
    RegisterClassW(&wc);
    g_hMain=CreateWindowExW(0,L"TTSReaderMain",L"TTS 阅读器",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,1100,760,nullptr,nullptr,hInst,nullptr);
    if(!g_hMain)return 1;
    g_player.Init(g_hMain);
    ACCEL acc[]={
        {FVIRTKEY,VK_SPACE,IDC_PLAY},
        {FVIRTKEY,VK_LEFT,IDC_PREV},
        {FVIRTKEY,VK_RIGHT,IDC_NEXT},
        {FVIRTKEY,VK_UP,IDC_CHAP_PREV},
        {FVIRTKEY,VK_DOWN,IDC_CHAP_NEXT},
        {FVIRTKEY|FCONTROL,'F',IDC_FOCUS_SEARCH},
    };
    g_hAccel=CreateAcceleratorTableW(acc,6);
    RefreshShelf();
    SetLeftMode(0);
    UpdateStatus();
    ShowWindow(g_hMain,nCmdShow);
    UpdateWindow(g_hMain);
    MSG msg;
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(g_hSettings&&IsDialogMessageW(g_hSettings,&msg))continue;
        HWND f=GetFocus();
        if(f==g_hSearchEdit){
            if(msg.message==WM_KEYDOWN&&msg.wParam==VK_RETURN){ DoSearch(); continue; }
        }else if(!(g_hSettings&&IsChild(g_hSettings,f))){
            if(TranslateAcceleratorW(g_hMain,g_hAccel,&msg))continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if(g_hAccel)DestroyAcceleratorTable(g_hAccel);
    SaveConfig();
    CoUninitialize();
    ReleaseMutex(mtx);
    CloseHandle(mtx);
    return 0;
}
