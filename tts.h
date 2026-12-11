#pragma once
// tts.h - FishAudio/自定义HTTP引擎、RAM预读队列、MP3/WAV解码、waveOut播放
#include "common.h"
#include "book.h"
#include <winhttp.h>
#include <mmsystem.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#pragma comment(lib,"winhttp.lib")
#pragma comment(lib,"winmm.lib")
#pragma comment(lib,"mfplat.lib")
#pragma comment(lib,"mfreadwrite.lib")
#pragma comment(lib,"mfuuid.lib")

#define WM_TTS_SENT   (WM_APP+101)   // wParam=句序 lParam=章ID
#define WM_TTS_PROG   (WM_APP+102)   // wParam=句内百分比
#define WM_TTS_STATE  (WM_APP+103)   // wParam=状态
#define WM_TTS_ERR    (WM_APP+104)   // lParam=new wstring
#define WM_TTS_CHDONE (WM_APP+105)   // wParam=章ID（本章读完）
#define WM_TTS_TEST   (WM_APP+106)   // wParam=成功 lParam=new wstring

struct PCM{ WAVEFORMATEX wfx{}; std::vector<uint8_t> data; };
struct HttpResult{ long status=0; std::vector<uint8_t> body; std::wstring err; };

// ---------------- WinHTTP POST ----------------
static HttpResult HttpPost(const std::wstring& url,const std::vector<std::pair<std::wstring,std::wstring>>& headers,const std::string& body){
    HttpResult r;
    HINTERNET hS=nullptr,hC=nullptr,hR=nullptr;
    wchar_t host[256]={0},path[4096]={0};
    URL_COMPONENTS uc{}; uc.dwStructSize=sizeof(uc);
    uc.lpszHostName=host; uc.dwHostNameLength=256;
    uc.lpszUrlPath=path; uc.dwUrlPathLength=4096;
    if(!WinHttpCrackUrl(url.c_str(),0,0,&uc)){ r.err=L"URL解析失败: "+url; return r; }
    std::wstring full=path;
    if(uc.lpszExtraInfo&&uc.dwExtraInfoLength>0)full+=uc.lpszExtraInfo;
    hS=WinHttpOpen(L"TTSReader/1.0",WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
    if(!hS){ r.err=L"WinHttpOpen失败"; return r; }
    hC=WinHttpConnect(hS,host,uc.nPort,0);
    if(!hC){ r.err=L"连接失败: "+std::wstring(host); WinHttpCloseHandle(hS); return r; }
    hR=WinHttpOpenRequest(hC,L"POST",full.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,
        uc.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0);
    if(!hR){ r.err=L"创建请求失败"; WinHttpCloseHandle(hC); WinHttpCloseHandle(hS); return r; }
    WinHttpSetTimeouts(hR,5000,5000,30000,60000);
    std::wstring hh;
    for(auto& kv:headers)hh+=kv.first+L": "+kv.second+L"\r\n";
    if(!hh.empty())WinHttpAddRequestHeaders(hR,hh.c_str(),(DWORD)-1,WINHTTP_ADDREQ_FLAG_ADD|WINHTTP_ADDREQ_FLAG_REPLACE);
    BOOL ok=WinHttpSendRequest(hR,WINHTTP_NO_ADDITIONAL_HEADERS,0,(LPVOID)body.data(),(DWORD)body.size(),(DWORD)body.size(),0);
    if(ok)ok=WinHttpReceiveResponse(hR,nullptr);
    if(!ok){
        wchar_t b[128]; swprintf(b,128,L"网络请求失败 err=%lu",GetLastError());
        r.err=b;
    }else{
        DWORD status=0,sz=sizeof(status),idx=0;
        WinHttpQueryHeaders(hR,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&sz,&idx);
        r.status=status;
        for(;;){
            DWORD avail=0;
            if(!WinHttpQueryDataAvailable(hR,&avail))break;
            if(avail==0)break;
            std::vector<uint8_t> buf(avail); DWORD rd=0;
            if(!WinHttpReadData(hR,buf.data(),avail,&rd))break;
            if(rd==0)break;
            r.body.insert(r.body.end(),buf.begin(),buf.begin()+rd);
        }
        if(r.status!=200){
            std::string snip((char*)r.body.data(),r.body.size()>300?300:r.body.size());
            wchar_t b[64]; swprintf(b,64,L"HTTP %ld ",r.status);
            r.err=b+U2W(snip);
        }
    }
    WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
    return r;
}

// ---------------- 取一句语音（压缩字节，全RAM） ----------------
static void FetchSpeech(const std::wstring& text,std::vector<uint8_t>& out,std::wstring& err){
    int provider; std::wstring apiKey,apiUrl,model,voice,customUrl,customHeaders,customBody,respPath; double speed;
    {
        std::lock_guard<std::mutex> lk(g_cfgM);
        provider=g_cfg.provider; apiKey=g_cfg.apiKey; apiUrl=g_cfg.apiUrl; model=g_cfg.model;
        speed=g_cfg.speed; customUrl=g_cfg.customUrl; customHeaders=g_cfg.customHeaders;
        customBody=g_cfg.customBody; respPath=g_cfg.customRespPath;
        if(g_cfg.activeSpeaker>=0&&g_cfg.activeSpeaker<(int)g_cfg.speakers.size())
            voice=g_cfg.speakers[g_cfg.activeSpeaker].id;
    }
    if(voice.empty()){ err=L"未配置发音人，请在设置中添加"; return; }
    HttpResult r;
    if(provider==0){
        if(apiKey.empty()){ err=L"未填写 Fish Audio API Key"; return; }
        JValue v=JValue::Obj();
        v.obj[L"text"]=JValue(text);
        v.obj[L"reference_id"]=JValue(voice);
        v.obj[L"format"]=JValue(L"mp3");
        v.obj[L"mp3_bitrate"]=JValue(128.0);
        v.obj[L"latency"]=JValue(L"normal");
        v.obj[L"chunk_length"]=JValue(200.0);
        v.obj[L"normalize"]=JValue(true);
        JValue pros=JValue::Obj(); pros.obj[L"speed"]=JValue(speed); pros.obj[L"volume"]=JValue(0.0);
        v.obj[L"prosody"]=pros;
        std::wstring js; JDump(v,js);
        std::vector<std::pair<std::wstring,std::wstring>> hd={
            {L"Authorization",L"Bearer "+apiKey},
            {L"Content-Type",L"application/json"},
            {L"model",model}
        };
        r=HttpPost(apiUrl,hd,W2U(js));
    }else{
        if(customUrl.empty()){ err=L"未填写自定义引擎URL"; return; }
        std::vector<std::pair<std::wstring,std::wstring>> hd;
        std::wstringstream ss(customHeaders); std::wstring line;
        while(std::getline(ss,line)){
            size_t k=line.find(':');
            if(k!=std::wstring::npos){
                std::wstring k2=Trim(line.substr(0,k)),v2=Trim(line.substr(k+1));
                if(!k2.empty())hd.push_back({k2,v2});
            }
        }
        wchar_t sp[16]; swprintf(sp,16,L"%.2f",speed);
        std::wstring body=customBody;
        ReplaceAll(body,L"{text}",JsonEscapeStr(text));
        ReplaceAll(body,L"{voice}",voice);
        ReplaceAll(body,L"{speed}",sp);
        r=HttpPost(customUrl,hd,W2U(body));
    }
    if(!r.err.empty()){ err=r.err; return; }
    if(respPath.empty()||provider==0){ out=std::move(r.body); }
    else{
        try{
            std::wstring js=U2W(std::string((char*)r.body.data(),r.body.size()));
            JValue v=JParser(js).parse();
            const JValue* cur=&v;
            std::wstringstream ps(respPath); std::wstring seg;
            while(std::getline(ps,seg,L'.')){
                cur=cur->Find(seg.c_str());
                if(!cur)throw std::runtime_error("path");
            }
            if(cur->type!=JValue::STR)throw std::runtime_error("not str");
            out=Base64Decode(cur->str);
        }catch(...){ err=L"响应JSON解析/base64提取失败: "+respPath; return; }
    }
    if(out.size()<64){ err=L"返回音频数据为空"; out.clear(); }
}

// ---------------- 解码：WAV直接解析 / MP3用MediaFoundation ----------------
static bool ParseWav(const std::vector<uint8_t>& in,PCM& out,std::wstring& err){
    size_t pos=12; bool gotFmt=false,gotData=false;
    while(pos+8<=in.size()){
        uint32_t sz=zi::R32(&in[pos+4]);
        if(!memcmp(&in[pos],"fmt ",4)&&sz>=16){
            uint16_t tag=zi::R16(&in[pos+8]);
            if(tag==0xFFFE&&sz>=40){ tag=(uint16_t)zi::R32(&in[pos+8+24]); }
            if(tag!=1){ err=L"WAV非PCM格式"; return false; }
            out.wfx.wFormatTag=WAVE_FORMAT_PCM;
            out.wfx.nChannels=zi::R16(&in[pos+10]);
            out.wfx.nSamplesPerSec=zi::R32(&in[pos+12]);
            out.wfx.wBitsPerSample=zi::R16(&in[pos+22]);
            out.wfx.nBlockAlign=zi::R16(&in[pos+20]);
            out.wfx.nAvgBytesPerSec=zi::R32(&in[pos+16]);
            out.wfx.cbSize=0;
            if(out.wfx.wBitsPerSample!=16){ err=L"WAV仅支持16位PCM"; return false; }
            gotFmt=true;
        }else if(!memcmp(&in[pos],"data",4)){
            size_t n=sz; if(pos+8+n>in.size())n=in.size()-pos-8;
            out.data.assign(in.begin()+pos+8,in.begin()+pos+8+n);
            gotData=true;
        }
        pos+=8+sz+(sz&1);
    }
    if(!gotFmt||!gotData||out.data.empty()){ err=L"WAV解析失败"; return false; }
    return true;
}
static std::once_flag g_mfOnce;
static bool DecodeMp3MF(const std::vector<uint8_t>& in,PCM& out,std::wstring& err){
    std::call_once(g_mfOnce,[]{ MFStartup(MF_VERSION); });
    IStream* st=SHCreateMemStream(in.data(),(UINT)in.size());
    if(!st){ err=L"创建内存流失败"; return false; }
    IMFByteStream* bs=nullptr;
    HRESULT hr=MFCreateMFByteStreamOnStream(st,&bs); st->Release();
    if(FAILED(hr)){ err=L"MF字节流失败"; return false; }
    IMFSourceReader* rd=nullptr;
    hr=MFCreateSourceReaderFromByteStream(bs,nullptr,&rd); bs->Release();
    if(FAILED(hr)){ err=L"MP3解码器不可用(系统缺Media Foundation)"; return false; }
    rd->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE);
    rd->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM,TRUE);
    IMFMediaType* mt=nullptr; MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);
    mt->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);
    hr=rd->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,nullptr,mt); mt->Release();
    if(FAILED(hr)){ rd->Release(); err=L"MP3输出格式设置失败"; return false; }
    IMFMediaType* cur=nullptr;
    rd->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,&cur);
    UINT32 ch=2,rate=44100,bits=16;
    if(cur){
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS,&ch);
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,&rate);
        cur->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,&bits);
        cur->Release();
    }
    out.wfx={}; out.wfx.wFormatTag=WAVE_FORMAT_PCM;
    out.wfx.nChannels=(WORD)ch; out.wfx.nSamplesPerSec=rate; out.wfx.wBitsPerSample=(WORD)bits;
    out.wfx.nBlockAlign=(WORD)(ch*bits/8); out.wfx.nAvgBytesPerSec=rate*out.wfx.nBlockAlign;
    for(;;){
        DWORD flags=0; IMFSample* smp=nullptr;
        hr=rd->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,nullptr,&flags,nullptr,&smp);
        if(FAILED(hr)){ if(smp)smp->Release(); break; }
        if(flags&MF_SOURCE_READERF_ENDOFSTREAM){ if(smp)smp->Release(); break; }
        if(!smp)continue;
        IMFMediaBuffer* buf=nullptr;
        if(SUCCEEDED(smp->ConvertToContiguousBuffer(&buf))&&buf){
            BYTE* p=nullptr; DWORD len=0;
            if(SUCCEEDED(buf->Lock(&p,nullptr,&len))){
                out.data.insert(out.data.end(),p,p+len);
                buf->Unlock();
            }
            buf->Release();
        }
        smp->Release();
    }
    rd->Release();
    if(out.data.empty()){ err=L"MP3解码无数据"; return false; }
    return true;
}
static bool DecodeAudio(const std::vector<uint8_t>& in,PCM& out,std::wstring& err){
    out=PCM();
    if(in.size()>12&&!memcmp(in.data(),"RIFF",4)&&!memcmp(in.data()+8,"WAVE",4))return ParseWav(in,out,err);
    if(in.size()>3&&(!memcmp(in.data(),"ID3",3)||(in[0]==0xFF&&(in[1]&0xE0)==0xE0)))return DecodeMp3MF(in,out,err);
    err=L"无法识别的音频格式(非WAV/MP3)";
    return false;
}

// ---------------- waveOut 播放（支持暂停/停止/进度） ----------------
static void PlayBuffer(PCM& pcm,HWND hwnd,int idx,std::atomic<bool>* stop,std::atomic<bool>* pause,std::atomic<bool>* quit){
    HWAVEOUT h=nullptr;
    if(waveOutOpen(&h,WAVE_MAPPER,&pcm.wfx,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR){
        if(hwnd)PostMessageW(hwnd,WM_TTS_ERR,0,(LPARAM)new std::wstring(L"打开音频设备失败"));
        return;
    }
    WAVEHDR hdr{};
    hdr.lpData=(LPSTR)pcm.data.data(); hdr.dwBufferLength=(DWORD)pcm.data.size();
    waveOutPrepareHeader(h,&hdr,sizeof(hdr));
    waveOutWrite(h,&hdr,sizeof(hdr));
    bool paused=false; int lastPct=-1;
    while(!quit||!*quit){
        if(stop&&*stop)break;
        if(pause){
            if(*pause&&!paused){ waveOutPause(h); paused=true; }
            else if(!*pause&&paused){ waveOutRestart(h); paused=false; }
        }
        if(hdr.dwFlags&WHDR_DONE)break;
        MMTIME t{}; t.wType=TIME_BYTES;
        waveOutGetPosition(h,&t,sizeof(t));
        int pct=pcm.data.empty()?100:(int)(t.u.cb*100.0/pcm.data.size());
        if(pct>100)pct=100;
        if(hwnd&&pct!=lastPct){ lastPct=pct; PostMessageW(hwnd,WM_TTS_PROG,(WPARAM)pct,0); }
        Sleep(25);
    }
    waveOutReset(h);
    waveOutUnprepareHeader(h,&hdr,sizeof(hdr));
    waveOutClose(h);
    if(hwnd)PostMessageW(hwnd,WM_TTS_PROG,100,0);
}

// ---------------- 播放器：RAM预读队列 + 5工作线程并发预读 ----------------
class TtsPlayer{
public:
    enum State{Stopped=0,Playing=1,Paused=2,Buffering=3};
    static constexpr int kWorkers=5;      // 并发预读工作线程数
    HWND hwnd=nullptr;
    void Init(HWND h){
        hwnd=h;
        play=std::thread(&TtsPlayer::PlayLoop,this);
        for(int i=0;i<kWorkers;i++)workers[i]=std::thread(&TtsPlayer::WorkLoop,this);
    }
    void Start(std::vector<TtsSentence> s,int idx,int chap){
        { std::lock_guard<std::mutex> lk(m);
          sents=std::move(s); cur=idx; chapId=chap; gen++;
          cache.clear(); errs.clear(); inflight.clear();
          stopFlag=false; pauseFlag=false; state=Playing; consecErr=0; }
        cv.notify_all(); PostState();
    }
    void Pause(){ std::lock_guard<std::mutex> lk(m); if(state==Playing||state==Buffering){ pauseFlag=true; state=Paused; } PostState(); }
    void Resume(){ { std::lock_guard<std::mutex> lk(m); if(state==Paused){ pauseFlag=false; state=Playing; } } cv.notify_all(); PostState(); }
    void Stop(){
        { std::lock_guard<std::mutex> lk(m);
          gen++; sents.clear(); cache.clear(); errs.clear(); inflight.clear();
          stopFlag=true; pauseFlag=false; state=Stopped; cur=-1; }
        cv.notify_all(); PostState();
    }
    void Next(){ std::lock_guard<std::mutex> lk(m);
        if(!sents.empty()&&cur+1<(int)sents.size()){ cur++; stopFlag=true; pauseFlag=false; state=Playing; cv.notify_all(); } }
    void Prev(){ std::lock_guard<std::mutex> lk(m);
        if(!sents.empty()&&cur-1>=0){ cur--; stopFlag=true; pauseFlag=false; state=Playing; cv.notify_all(); } }
    void Invalidate(){ std::lock_guard<std::mutex> lk(m); gen++; cache.clear(); errs.clear(); cv.notify_all(); }
    void SetPrefetch(int n){ std::lock_guard<std::mutex> lk(m); prefetch=n<5?5:(n>15?15:n); cv.notify_all(); }
    int GetState(){ std::lock_guard<std::mutex> lk(m); return state; }
    int GetCur(){ std::lock_guard<std::mutex> lk(m); return cur; }
    void Quit(){
        { std::lock_guard<std::mutex> lk(m); quit=true; stopFlag=true; }
        cv.notify_all();
        if(play.joinable())play.join();
        for(auto& t:workers)if(t.joinable())t.join();
    }
private:
    std::mutex m; std::condition_variable cv;
    std::vector<TtsSentence> sents;
    int cur=-1,chapId=0,gen=0,prefetch=5,consecErr=0;
    std::map<int,std::vector<uint8_t>> cache;   // 压缩音频，全RAM
    std::map<int,std::wstring> errs;
    std::set<int> inflight;
    int state=Stopped;
    std::atomic<bool> stopFlag{false},pauseFlag{false},quit{false};
    std::thread play,workers[kWorkers];
    void PostState(){ if(hwnd)PostMessageW(hwnd,WM_TTS_STATE,(WPARAM)state,0); }
    void PostErr(const std::wstring& e){ LogError(L"TTS: "+e); if(hwnd)PostMessageW(hwnd,WM_TTS_ERR,0,(LPARAM)new std::wstring(e)); }
    void WorkLoop(){
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        while(!quit){
            int idx=-1,myGen=0; std::wstring text;
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk,[&]{ return quit||(state!=Stopped&&!sents.empty()); });
                if(quit)break;
                for(int i=cur;i<=cur+prefetch&&i<(int)sents.size();i++){
                    if(i<0)continue;
                    if(!cache.count(i)&&!errs.count(i)&&!inflight.count(i)){ idx=i; inflight.insert(i); break; }
                }
                myGen=gen;
                if(idx>=0)text=CleanForTts(sents[idx].text);
                if(idx<0){ cv.wait(lk); continue; }
            }
            if(text.empty()){
                std::lock_guard<std::mutex> lk(m); inflight.erase(idx);
                errs[idx]=L"空句"; cv.notify_all(); continue;
            }
            std::vector<uint8_t> audio; std::wstring err;
            FetchSpeech(text,audio,err);
            {
                std::lock_guard<std::mutex> lk(m);
                inflight.erase(idx);
                if(gen==myGen&&!quit){
                    if(err.empty())cache[idx]=std::move(audio);
                    else errs[idx]=err;
                }
            }
            cv.notify_all();
        }
        CoUninitialize();
    }
    void PlayLoop(){
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        while(!quit){
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk,[&]{ return quit||((state==Playing||state==Buffering)&&!sents.empty()); });
                if(quit)break;
            }
            int idx=-1; std::vector<uint8_t> data; std::wstring err; bool have=false;
            {
                std::lock_guard<std::mutex> lk(m);
                if(state==Stopped||sents.empty()||cur<0)continue;
                idx=cur;
                if(cache.count(idx)){ data=std::move(cache[idx]); cache.erase(idx); have=true; state=Playing; }
                else if(errs.count(idx)){ err=errs[idx]; errs.erase(idx); }
                else{ state=Buffering; PostState(); }
            }
            if(!have&&err.empty()){
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk,[&]{ return quit||stopFlag||state==Stopped||cache.count(idx)||errs.count(idx); });
                continue;
            }
            if(!err.empty()){
                PostErr(err);
                std::lock_guard<std::mutex> lk(m);
                if(++consecErr>=3){ state=Stopped; sents.clear(); PostErr(L"连续3句失败，已停止朗读"); PostState(); }
                else{ cur++; cv.notify_all(); }
                continue;
            }
            PCM pcm; std::wstring derr;
            if(!DecodeAudio(data,pcm,derr)){
                PostErr(derr);
                std::lock_guard<std::mutex> lk(m); cur++; cv.notify_all(); continue;
            }
            consecErr=0;
            if(hwnd)PostMessageW(hwnd,WM_TTS_SENT,(WPARAM)idx,(LPARAM)chapId);
            PlayBuffer(pcm,hwnd,idx,&stopFlag,&pauseFlag,&quit);
            {
                std::lock_guard<std::mutex> lk(m);
                if(quit)break;
                if(stopFlag){ stopFlag=false; cv.notify_all(); continue; }
                if(state==Stopped)continue;
                cur++;
                if(cur>=(int)sents.size()){
                    int c=chapId; state=Stopped; PostState();
                    if(hwnd)PostMessageW(hwnd,WM_TTS_CHDONE,(WPARAM)c,0);
                }
                cv.notify_all();
            }
        }
        CoUninitialize();
    }
};

// ---------------- 设置页试听 ----------------
static void TestTtsThread(HWND h){
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    std::vector<uint8_t> data; std::wstring err;
    FetchSpeech(L"你好，这是一段语音测试。",data,err);
    if(err.empty()){
        PCM pcm;
        if(!DecodeAudio(data,pcm,err)){}
        else PlayBuffer(pcm,nullptr,-1,nullptr,nullptr,nullptr);
    }
    std::wstring msg=err.empty()?L"测试成功，已播放测试语音。":err;
    PostMessageW(h,WM_TTS_TEST,err.empty()?1:0,(LPARAM)new std::wstring(msg));
    CoUninitialize();
}
