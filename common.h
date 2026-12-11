#pragma once
// common.h - 基础工具 / JSON / 配置 / 日志（TTS阅读器，纯原生零依赖）
#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <mutex>
#include <atomic>
#include <thread>
#include <condition_variable>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <cmath>
#include <stdexcept>

#pragma comment(lib,"shlwapi.lib")

static std::string W2U(const std::wstring& w){
    if(w.empty()) return std::string();
    int n=WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),nullptr,0,nullptr,nullptr);
    std::string s(n,0); WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),&s[0],n,nullptr,nullptr); return s;
}
static std::wstring U2W(const std::string& s){
    if(s.empty()) return L"";
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n,0); MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),&w[0],n); return w;
}
static std::wstring Trim(const std::wstring& s){
    size_t a=0,b=s.size();
    while(a<b&&iswspace(s[a]))a++; while(b>a&&iswspace(s[b-1]))b--;
    return s.substr(a,b-a);
}
static std::wstring LowerW(std::wstring s){ for(auto&c:s)c=(wchar_t)towlower(c); return s; }
static bool StartsWith(const std::wstring& s,const std::wstring& p){ return s.size()>=p.size()&&s.compare(0,p.size(),p)==0; }
static void ReplaceAll(std::wstring& s,const std::wstring& from,const std::wstring& to){
    if(from.empty())return; size_t p=0;
    while((p=s.find(from,p))!=std::wstring::npos){ s.replace(p,from.size(),to); p+=to.size(); }
}
static bool ReadFileBytes(const std::wstring& path,std::vector<uint8_t>& out){
    FILE* f=_wfopen(path.c_str(),L"rb"); if(!f)return false;
    fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
    if(n<0){fclose(f);return false;} out.resize((size_t)n);
    if(n>0&&fread(out.data(),1,(size_t)n,f)!=(size_t)n){fclose(f);return false;}
    fclose(f); return true;
}
static bool WriteFileBytes(const std::wstring& path,const void* data,size_t n){
    FILE* f=_wfopen(path.c_str(),L"wb"); if(!f)return false;
    bool ok=(n==0)||fwrite(data,1,n,f)==n; fclose(f); return ok;
}
static std::wstring ExeDir(){
    wchar_t buf[MAX_PATH]; GetModuleFileNameW(nullptr,buf,MAX_PATH);
    std::wstring p=buf; size_t k=p.find_last_of(L"\\/"); return p.substr(0,k);
}
static std::wstring DataDir(){ return ExeDir()+L"\\data"; }
static std::wstring BooksDir(){ return DataDir()+L"\\books"; }
static std::wstring LogsDir(){ return DataDir()+L"\\logs"; }
static void EnsureDirs(){
    CreateDirectoryW(DataDir().c_str(),nullptr);
    CreateDirectoryW(BooksDir().c_str(),nullptr);
    CreateDirectoryW(LogsDir().c_str(),nullptr);
}

// ---------------- 极简 JSON ----------------
struct JValue{
    enum Type{NUL,BOOL,NUM,STR,ARR,OBJ} type=NUL;
    bool b=false; double num=0; std::wstring str;
    std::vector<JValue> arr; std::map<std::wstring,JValue> obj;
    JValue(){} JValue(bool v):type(BOOL),b(v){} JValue(double v):type(NUM),num(v){}
    JValue(const std::wstring& v):type(STR),str(v){} JValue(const wchar_t* v):type(STR),str(v){}
    static JValue Arr(){JValue v;v.type=ARR;return v;} static JValue Obj(){JValue v;v.type=OBJ;return v;}
    const JValue* Find(const wchar_t* k)const{ auto it=obj.find(k); return it==obj.end()?nullptr:&it->second; }
    std::wstring S(const wchar_t* k,const wchar_t* d=L"")const{ auto p=Find(k); return (p&&p->type==STR)?p->str:d; }
    double N(const wchar_t* k,double d)const{ auto p=Find(k); return (p&&p->type==NUM)?p->num:d; }
    bool B(const wchar_t* k,bool d)const{ auto p=Find(k); return (p&&p->type==BOOL)?p->b:d; }
};
struct JParser{
    const std::wstring& s; size_t i=0;
    JParser(const std::wstring& str):s(str){}
    void ws(){ while(i<s.size()&&iswspace(s[i]))i++; }
    wchar_t peek(){ ws(); if(i>=s.size())throw std::runtime_error("json eof"); return s[i]; }
    void expect(const wchar_t* w){ ws(); size_t n=wcslen(w); if(s.compare(i,n,w)!=0)throw std::runtime_error("json bad"); i+=n; }
    std::wstring str(){
        ws(); if(i>=s.size()||s[i]!='"')throw std::runtime_error("json str"); i++;
        std::wstring out;
        while(i<s.size()){
            wchar_t c=s[i++];
            if(c=='"')return out;
            if(c=='\\'){
                if(i>=s.size())throw std::runtime_error("json esc");
                wchar_t e=s[i++];
                switch(e){
                case '"':out+='"';break; case '\\':out+='\\';break; case '/':out+='/';break;
                case 'b':out+='\b';break; case 'f':out+='\f';break; case 'n':out+='\n';break;
                case 'r':out+='\r';break; case 't':out+='\t';break;
                case 'u':{
                    if(i+4>s.size())throw std::runtime_error("json u");
                    unsigned cp=(unsigned)wcstoul(s.substr(i,4).c_str(),nullptr,16); i+=4;
                    if(cp>=0xD800&&cp<=0xDBFF&&i+6<=s.size()&&s[i]=='\\'&&s[i+1]=='u'){
                        unsigned lo=(unsigned)wcstoul(s.substr(i+2,4).c_str(),nullptr,16); i+=6;
                        cp=0x10000+((cp-0xD800)<<10)+(lo-0xDC00);
                    }
                    if(cp>0xFFFF){ cp-=0x10000; out+=(wchar_t)(0xD800+(cp>>10)); out+=(wchar_t)(0xDC00+(cp&0x3FF)); }
                    else out+=(wchar_t)cp;
                    break;
                }
                default: throw std::runtime_error("json esc2");
                }
            }else out+=c;
        }
        throw std::runtime_error("json str end");
    }
    JValue num(){
        ws(); size_t st=i;
        if(i<s.size()&&(s[i]=='-'||s[i]=='+'))i++;
        while(i<s.size()&&(iswdigit(s[i])||s[i]=='.'||s[i]=='e'||s[i]=='E'||s[i]=='-'||s[i]=='+'))i++;
        if(st==i)throw std::runtime_error("json num");
        return JValue((double)wcstod(s.substr(st,i-st).c_str(),nullptr));
    }
    JValue arr(){
        JValue v=JValue::Arr(); i++; ws();
        if(peek()==']'){i++;return v;}
        for(;;){ v.arr.push_back(parse()); ws(); if(i>=s.size())throw std::runtime_error("json arr");
            wchar_t c=s[i++]; if(c==']')return v; if(c!=',')throw std::runtime_error("json arr2"); }
    }
    JValue obj(){
        JValue v=JValue::Obj(); i++; ws();
        if(peek()=='}'){i++;return v;}
        for(;;){ std::wstring k=str(); ws(); if(i>=s.size()||s[i++]!=':')throw std::runtime_error("json obj");
            v.obj[k]=parse(); ws(); if(i>=s.size())throw std::runtime_error("json obj2");
            wchar_t c=s[i++]; if(c=='}')return v; if(c!=',')throw std::runtime_error("json obj3"); }
    }
    JValue parse(){
        wchar_t c=peek();
        if(c=='{')return obj(); if(c=='[')return arr();
        if(c=='"'){JValue v;v.type=JValue::STR;v.str=str();return v;}
        if(c=='t'){expect(L"true");return JValue(true);}
        if(c=='f'){expect(L"false");return JValue(false);}
        if(c=='n'){expect(L"null");return JValue();}
        return num();
    }
};
static void JEscape(const std::wstring& in,std::wstring& out){
    out+='"';
    for(wchar_t c:in){
        switch(c){
        case '"':out+=L"\\\"";break; case '\\':out+=L"\\\\";break;
        case '\n':out+=L"\\n";break; case '\r':out+=L"\\r";break; case '\t':out+=L"\\t";break;
        default:
            if(c<0x20){ wchar_t b[8]; swprintf(b,8,L"\\u%04x",c); out+=b; }
            else out+=c;
        }
    }
    out+='"';
}
static void JDump(const JValue& v,std::wstring& out){
    switch(v.type){
    case JValue::NUL: out+=L"null"; break;
    case JValue::BOOL: out+=v.b?L"true":L"false"; break;
    case JValue::NUM:{ wchar_t b[40]; swprintf(b,40,L"%.10g",v.num); out+=b; break; }
    case JValue::STR: JEscape(v.str,out); break;
    case JValue::ARR:{ out+='['; for(size_t i=0;i<v.arr.size();i++){ if(i)out+=','; JDump(v.arr[i],out);} out+=']'; break; }
    case JValue::OBJ:{ out+='{'; bool f=true; for(auto&kv:v.obj){ if(!f)out+=','; f=false; JEscape(kv.first,out); out+=':'; JDump(kv.second,out);} out+='}'; break; }
    }
}
static std::wstring JsonEscapeStr(const std::wstring& s){ std::wstring o; JEscape(s,o); return o.substr(1,o.size()-2); }

// ---------------- 配置 ----------------
struct Speaker{ std::wstring name,id; };
struct BookEntry{ std::wstring file,title; int chap=0; int off=0; long long last=0; };
struct AppConfig{
    int provider=0;                       // 0=FishAudio 1=自定义HTTP
    std::wstring apiKey;
    std::wstring apiUrl=L"https://api.fish.audio/v1/tts";
    std::wstring model=L"s3";             // Fish模型头，3.0默认s3，可按账户修改
    std::wstring customUrl;
    std::wstring customHeaders=L"Content-Type: application/json\nAuthorization: Bearer YOUR_KEY";
    std::wstring customBody=L"{\"text\":\"{text}\",\"model\":\"tts-1\",\"voice\":\"{voice}\",\"speed\":{speed},\"response_format\":\"wav\"}";
    std::wstring customRespPath;          // 空=直接音频；否则JSON路径取base64
    std::vector<Speaker> speakers;
    int activeSpeaker=0;
    double speed=1.0;
    int prefetch=5;                       // 预读句数 5~15（5线程并发预读）
    int fontSize=14;
    bool logEnabled=true;
    int sleepMin=0;
    std::vector<BookEntry> books;
};
static AppConfig g_cfg;
static std::mutex g_cfgM;                 // 工作线程快照配置用

static void DefaultSpeakers(AppConfig& c){
    if(c.speakers.empty()) c.speakers.push_back({L"默认发音人",L"a688f2129bea41d1ae6042462892ecf8"});
}
static void LoadConfig(){
    std::lock_guard<std::mutex> lk(g_cfgM);
    g_cfg=AppConfig(); DefaultSpeakers(g_cfg);
    std::vector<uint8_t> bytes;
    if(!ReadFileBytes(DataDir()+L"\\config.json",bytes)||bytes.empty())return;
    try{
        std::string s((char*)bytes.data(),bytes.size());
        JValue v=JParser(U2W(s)).parse();
        g_cfg.provider=(int)v.N(L"provider",0);
        g_cfg.apiKey=v.S(L"apiKey"); g_cfg.apiUrl=v.S(L"apiUrl",g_cfg.apiUrl.c_str());
        g_cfg.model=v.S(L"model",L"s3");
        g_cfg.customUrl=v.S(L"customUrl"); g_cfg.customHeaders=v.S(L"customHeaders",g_cfg.customHeaders.c_str());
        g_cfg.customBody=v.S(L"customBody",g_cfg.customBody.c_str()); g_cfg.customRespPath=v.S(L"customRespPath");
        g_cfg.speed=v.N(L"speed",1.0); g_cfg.prefetch=(int)v.N(L"prefetch",5);
        g_cfg.fontSize=(int)v.N(L"fontSize",14); g_cfg.logEnabled=v.B(L"logEnabled",true);
        g_cfg.sleepMin=(int)v.N(L"sleepMin",0);
        g_cfg.activeSpeaker=(int)v.N(L"activeSpeaker",0);
        auto sp=v.Find(L"speakers");
        if(sp&&sp->type==JValue::ARR){
            g_cfg.speakers.clear();
            for(auto& e:sp->arr){ Speaker s; s.name=e.S(L"name"); s.id=e.S(L"id"); if(!s.id.empty())g_cfg.speakers.push_back(s); }
        }
        auto bk=v.Find(L"books");
        if(bk&&bk->type==JValue::ARR){
            for(auto& e:bk->arr){
                BookEntry b; b.file=e.S(L"file"); b.title=e.S(L"title");
                b.chap=(int)e.N(L"chap",0); b.off=(int)e.N(L"off",0); b.last=(long long)e.N(L"last",0);
                if(!b.file.empty())g_cfg.books.push_back(b);
            }
        }
    }catch(...){ }
    DefaultSpeakers(g_cfg);
    if(g_cfg.prefetch<5)g_cfg.prefetch=5; if(g_cfg.prefetch>15)g_cfg.prefetch=15;
    if(g_cfg.fontSize<10)g_cfg.fontSize=10; if(g_cfg.fontSize>28)g_cfg.fontSize=28;
    if(g_cfg.activeSpeaker<0||g_cfg.activeSpeaker>=(int)g_cfg.speakers.size())g_cfg.activeSpeaker=0;
}
static void SaveConfig(){
    std::lock_guard<std::mutex> lk(g_cfgM);
    JValue v=JValue::Obj();
    v.obj[L"provider"]=JValue((double)g_cfg.provider);
    v.obj[L"apiKey"]=JValue(g_cfg.apiKey); v.obj[L"apiUrl"]=JValue(g_cfg.apiUrl); v.obj[L"model"]=JValue(g_cfg.model);
    v.obj[L"customUrl"]=JValue(g_cfg.customUrl); v.obj[L"customHeaders"]=JValue(g_cfg.customHeaders);
    v.obj[L"customBody"]=JValue(g_cfg.customBody); v.obj[L"customRespPath"]=JValue(g_cfg.customRespPath);
    v.obj[L"speed"]=JValue(g_cfg.speed); v.obj[L"prefetch"]=JValue((double)g_cfg.prefetch);
    v.obj[L"fontSize"]=JValue((double)g_cfg.fontSize); v.obj[L"logEnabled"]=JValue(g_cfg.logEnabled);
    v.obj[L"sleepMin"]=JValue((double)g_cfg.sleepMin); v.obj[L"activeSpeaker"]=JValue((double)g_cfg.activeSpeaker);
    JValue sp=JValue::Arr();
    for(auto& s:g_cfg.speakers){ JValue e=JValue::Obj(); e.obj[L"name"]=JValue(s.name); e.obj[L"id"]=JValue(s.id); sp.arr.push_back(e); }
    v.obj[L"speakers"]=sp;
    JValue bk=JValue::Arr();
    for(auto& b:g_cfg.books){
        JValue e=JValue::Obj(); e.obj[L"file"]=JValue(b.file); e.obj[L"title"]=JValue(b.title);
        e.obj[L"chap"]=JValue((double)b.chap); e.obj[L"off"]=JValue((double)b.off); e.obj[L"last"]=JValue((double)b.last);
        bk.arr.push_back(e);
    }
    v.obj[L"books"]=bk;
    std::wstring out; JDump(v,out); std::string u=W2U(out);
    WriteFileBytes(DataDir()+L"\\config.json",u.data(),u.size());
}

// ---------------- 日志（错误始终记录，信息级受开关控制） ----------------
static std::mutex g_logM;
static void LogW(const wchar_t* level,const std::wstring& msg){
    bool isInfo=(wcscmp(level,L"INFO")==0);
    { std::lock_guard<std::mutex> lk(g_cfgM); if(isInfo&&!g_cfg.logEnabled)return; }
    std::lock_guard<std::mutex> lk(g_logM);
    std::wstring path=LogsDir()+L"\\app.log";
    FILE* f=_wfopen(path.c_str(),L"ab"); if(!f)return;
    fseek(f,0,SEEK_END);
    if(ftell(f)>5*1024*1024){
        fclose(f);
        std::wstring old=LogsDir()+L"\\app.old.log";
        _wremove(old.c_str()); _wrename(path.c_str(),old.c_str());
        f=_wfopen(path.c_str(),L"ab"); if(!f)return;
    }
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t head[96];
    swprintf(head,96,L"%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] ",
        st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond,st.wMilliseconds,level);
    std::wstring line=head+msg+L"\r\n"; std::string u=W2U(line);
    fwrite(u.data(),1,u.size(),f); fclose(f);
}
static void LogInfo(const std::wstring& m){ LogW(L"INFO",m); }
static void LogError(const std::wstring& m){ LogW(L"ERROR",m); }
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep){
    wchar_t buf[256];
    swprintf(buf,256,L"崩溃 code=0x%08X addr=%p",ep->ExceptionRecord->ExceptionCode,ep->ExceptionRecord->ExceptionAddress);
    LogW(L"CRASH",buf);
    MessageBoxW(nullptr,L"程序发生异常，详情已写入 data\\logs\\app.log",L"TTS阅读器",MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

// ---------------- Base64 ----------------
static std::vector<uint8_t> Base64Decode(const std::wstring& in){
    auto val=[](wchar_t c)->int{
        if(c>='A'&&c<='Z')return c-'A'; if(c>='a'&&c<='z')return c-'a'+26;
        if(c>='0'&&c<='9')return c-'0'+52; if(c=='+')return 62; if(c=='/')return 63; return -1;
    };
    std::vector<uint8_t> out; int buf=0,bits=0;
    for(wchar_t c:in){
        if(c=='=')break; int v=val(c); if(v<0)continue;
        buf=(buf<<6)|v; bits+=6;
        if(bits>=8){ bits-=8; out.push_back((uint8_t)((buf>>bits)&0xFF)); }
    }
    return out;
}
