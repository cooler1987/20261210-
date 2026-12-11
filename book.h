#pragma once
// book.h - TXT/MD/EPUB 解析、编码检测、分章、搜索、分句（含迷你ZIP+inflate）
#include "common.h"
#include <regex>

struct Chapter{ std::wstring title; int start=0,end=0; };
struct Book{ std::wstring title; std::wstring text; std::vector<Chapter> chapters; };
struct TtsSentence{ int start=0,end=0; std::wstring text; };

// ---------------- 迷你 inflate（raw DEFLATE） ----------------
namespace zi{
struct BitR{
    const uint8_t* p; size_t n,pos=0; uint32_t buf=0; int cnt=0;
    BitR(const uint8_t* d,size_t sz):p(d),n(sz){}
    int Get(int k){
        while(cnt<k){ if(pos>=n)throw std::runtime_error("inflate eof"); buf|=(uint32_t)p[pos++]<<cnt; cnt+=8; }
        int v=buf&((1u<<k)-1); buf>>=k; cnt-=k; return v;
    }
    void Align(){ int drop=cnt%8; buf>>=drop; cnt-=drop; }
};
struct Huff{
    int counts[16]={0}; std::vector<int> syms;
    void Build(const std::vector<int>& lens){
        for(int i=0;i<16;i++)counts[i]=0;
        for(int l:lens)counts[l]++;
        counts[0]=0;
        int offs[16]={0};
        for(int i=1;i<16;i++)offs[i]=offs[i-1]+counts[i-1];
        syms.assign(lens.size(),0);
        for(size_t s=0;s<lens.size();s++)if(lens[s])syms[offs[lens[s]]++]=(int)s;
    }
    int Decode(BitR& br)const{
        int code=0,first=0,index=0;
        for(int len=1;len<16;len++){
            code|=br.Get(1);
            int count=counts[len];
            if(code-first<count)return syms[index+(code-first)];
            index+=count; first=(first+count)<<1; code<<=1;
        }
        throw std::runtime_error("inflate huff");
    }
};
static void Inflate(const uint8_t* src,size_t n,std::vector<uint8_t>& out){
    static const int lb[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const int le[29]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const int db[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const int de[30]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    BitR br(src,n);
    for(;;){
        int final=br.Get(1),type=br.Get(2);
        if(type==0){
            br.Align(); int len=br.Get(16); br.Get(16);
            for(int i=0;i<len;i++)out.push_back((uint8_t)br.Get(8));
        }else if(type==1||type==2){
            Huff lit,dist;
            if(type==1){
                std::vector<int> ll(288),dl(30,5);
                for(int i=0;i<288;i++)ll[i]=i<144?8:(i<256?9:(i<280?7:8));
                lit.Build(ll); dist.Build(dl);
            }else{
                int hlit=br.Get(5)+257,hdist=br.Get(5)+1,hclen=br.Get(4)+4;
                static const int ord[19]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                std::vector<int> cl(19,0);
                for(int i=0;i<hclen;i++)cl[ord[i]]=br.Get(3);
                Huff clh; clh.Build(cl);
                std::vector<int> lens;
                while((int)lens.size()<hlit+hdist){
                    int s=clh.Decode(br);
                    if(s<16)lens.push_back(s);
                    else if(s==16){ if(lens.empty())throw std::runtime_error("inflate 16"); int prev=lens.back(); int r=3+br.Get(2); while(r--)lens.push_back(prev); }
                    else if(s==17){ int r=3+br.Get(3); while(r--)lens.push_back(0); }
                    else { int r=11+br.Get(7); while(r--)lens.push_back(0); }
                }
                if((int)lens.size()>hlit+hdist)lens.resize(hlit+hdist);
                lit.Build(std::vector<int>(lens.begin(),lens.begin()+hlit));
                dist.Build(std::vector<int>(lens.begin()+hlit,lens.end()));
            }
            for(;;){
                int s=lit.Decode(br);
                if(s<256)out.push_back((uint8_t)s);
                else if(s==256)break;
                else{
                    s-=257; if(s>=29)throw std::runtime_error("inflate len");
                    int len=lb[s]+br.Get(le[s]);
                    int ds=dist.Decode(br); if(ds>=30)throw std::runtime_error("inflate dist");
                    int d=db[ds]+br.Get(de[ds]);
                    if((int)out.size()<d)throw std::runtime_error("inflate back");
                    for(int i=0;i<len;i++)out.push_back(out[out.size()-d]);
                }
            }
        }else throw std::runtime_error("inflate type");
        if(final)break;
    }
}
static uint16_t R16(const uint8_t* p){ return (uint16_t)(p[0]|(p[1]<<8)); }
static uint32_t R32(const uint8_t* p){ return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static bool ZipRead(const std::vector<uint8_t>& d,std::map<std::wstring,std::vector<uint8_t>>& files){
    if(d.size()<22)return false;
    size_t eocd=std::wstring::npos;
    size_t lo=d.size()>22+65536?d.size()-22-65536:0;
    for(size_t i=d.size()-22;;i--){
        if(R32(&d[i])==0x06054b50){eocd=i;break;}
        if(i==lo)break;
    }
    if(eocd==std::wstring::npos)return false;
    int count=R16(&d[eocd+10]);
    size_t off=R32(&d[eocd+16]);
    for(int k=0;k<count;k++){
        if(off+46>d.size()||R32(&d[off])!=0x02014b50)break;
        int method=R16(&d[off+10]);
        uint32_t csz=R32(&d[off+20]),usz=R32(&d[off+24]);
        int nl=R16(&d[off+28]),el=R16(&d[off+30]),cl=R16(&d[off+32]);
        uint32_t lo2=R32(&d[off+42]);
        std::string name((char*)&d[off+46],nl);
        if(lo2+30<=d.size()&&R32(&d[lo2])==0x04034b50){
            int lnl=R16(&d[lo2+26]),lel=R16(&d[lo2+28]);
            size_t ds=lo2+30+lnl+lel;
            if(ds+csz<=d.size()){
                std::vector<uint8_t> out;
                try{
                    if(method==0){ out.assign(d.begin()+ds,d.begin()+ds+csz); }
                    else if(method==8){ out.reserve(usz); zi::Inflate(&d[ds],csz,out); }
                    files[U2W(name)]=std::move(out);
                }catch(...){ }
            }
        }
        off+=46+nl+el+cl;
    }
    return !files.empty();
}
} // namespace zi

// ---------------- 编码检测 ----------------
static std::wstring DecodeText(const std::vector<uint8_t>& b){
    if(b.size()>=3&&b[0]==0xEF&&b[1]==0xBB&&b[2]==0xBF)
        return U2W(std::string((char*)b.data()+3,b.size()-3));
    if(b.size()>=2&&b[0]==0xFF&&b[1]==0xFE){
        std::wstring w((b.size()-2)/2,0);
        memcpy(&w[0],b.data()+2,b.size()-2); return w;
    }
    if(b.size()>=2&&b[0]==0xFE&&b[1]==0xFF){
        std::wstring w((b.size()-2)/2,0);
        for(size_t i=0;i+1<b.size()-2;i+=2){ w[i/2]=(wchar_t)((b[i+2]<<8)|b[i+3]); }
        return w;
    }
    std::string s((char*)b.data(),b.size());
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),(int)s.size(),nullptr,0);
    if(n>0){ std::wstring w(n,0); MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),(int)s.size(),&w[0],n); return w; }
    n=MultiByteToWideChar(936,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n>0?n:0,0);
    if(n>0)MultiByteToWideChar(936,0,s.c_str(),(int)s.size(),&w[0],n);
    return w;
}
static void NormalizeNewlines(std::wstring& t){
    ReplaceAll(t,L"\r\n",L"\n"); ReplaceAll(t,L"\r",L"\n");
    if(!t.empty()&&t[0]==0xFEFF)t.erase(0,1);
}

// ---------------- HTML → 纯文本 ----------------
static std::wstring HtmlToText(const std::wstring& h){
    std::wstring out; out.reserve(h.size()/2);
    size_t i=0,n=h.size();
    auto isBlock=[](const std::wstring& tag){
        std::wstring t=LowerW(tag);
        return t==L"p"||t==L"/p"||t==L"div"||t==L"/div"||t==L"br"||t==L"br/"||
               t==L"li"||t==L"/li"||t==L"tr"||t==L"/tr"||t==L"h1"||t==L"h2"||t==L"h3"||
               t==L"h4"||t==L"h5"||t==L"h6"||t==L"/h1"||t==L"/h2"||t==L"/h3";
    };
    while(i<n){
        wchar_t c=h[i];
        if(c=='<'){
            size_t j=h.find('>',i);
            if(j==std::wstring::npos)break;
            std::wstring tag=h.substr(i+1,j-i-1);
            size_t sp=tag.find_first_of(L" \t\r\n/");
            std::wstring name=tag.substr(0,sp==std::wstring::npos?tag.size():sp);
            if(!tag.empty()&&tag[0]=='/')name=L"/"+name;
            if(isBlock(name))out+='\n';
            i=j+1;
        }else if(c=='&'){
            size_t j=h.find(';',i);
            if(j!=std::wstring::npos&&j-i<=10){
                std::wstring e=h.substr(i+1,j-i-1);
                if(e==L"amp")out+='&'; else if(e==L"lt")out+='<'; else if(e==L"gt")out+='>';
                else if(e==L"quot")out+='"'; else if(e==L"apos")out+='\''; else if(e==L"nbsp")out+=' ';
                else if(!e.empty()&&e[0]=='#'){
                    long cp=(e.size()>1&&(e[1]=='x'||e[1]=='X'))?wcstol(e.c_str()+2,nullptr,16):wcstol(e.c_str()+1,nullptr,10);
                    if(cp>0&&cp<=0xFFFF)out+=(wchar_t)cp;
                }
                i=j+1;
            }else out+=c,i++;
        }else{ out+=c; i++; }
    }
    ReplaceAll(out,L"\r",L"");
    std::wstring clean; clean.reserve(out.size());
    int nl=0;
    for(wchar_t ch:out){
        if(ch=='\n'){ nl++; if(nl<=2)clean+='\n'; }
        else{ nl=0; clean+=ch; }
    }
    return Trim(clean);
}

// ---------------- EPUB ----------------
static std::wstring GetAttr(const std::wstring& tag,const std::wstring& name){
    for(wchar_t q:{'"','\''}){
        std::wstring pat=name+L"="+q;
        size_t p=tag.find(pat);
        if(p!=std::wstring::npos){
            size_t s=p+pat.size(),e=tag.find(q,s);
            if(e!=std::wstring::npos)return tag.substr(s,e-s);
        }
    }
    return L"";
}
static std::wstring UrlDecodeW(const std::wstring& s){
    std::string u=W2U(s); std::string out;
    for(size_t i=0;i<u.size();i++){
        if(u[i]=='%'&&i+2<u.size()){ out+=(char)strtol(u.substr(i+1,2).c_str(),nullptr,16); i+=2; }
        else out+=u[i];
    }
    return U2W(out);
}
static std::wstring PathNorm(const std::wstring& base,const std::wstring& rel){
    std::wstring full=base.empty()?rel:base+L"/"+rel;
    std::vector<std::wstring> parts; size_t p=0;
    while(p<full.size()){
        size_t k=full.find('/',p); if(k==std::wstring::npos)k=full.size();
        std::wstring seg=full.substr(p,k-p);
        if(seg==L".."){ if(!parts.empty())parts.pop_back(); }
        else if(!seg.empty()&&seg!=L".")parts.push_back(seg);
        p=k+1;
    }
    std::wstring out;
    for(size_t i=0;i<parts.size();i++){ if(i)out+=L"/"; out+=parts[i]; }
    return out;
}
static bool LoadEpub(const std::vector<uint8_t>& bytes,Book& book){
    std::map<std::wstring,std::vector<uint8_t>> files;
    if(!zi::ZipRead(bytes,files)){ LogError(L"EPUB: ZIP解析失败"); return false; }
    auto it=files.find(L"META-INF/container.xml");
    if(it==files.end()){ LogError(L"EPUB: 缺少container.xml"); return false; }
    std::wstring container=U2W(std::string((char*)it->second.data(),it->second.size()));
    std::wstring opfPath;
    { std::wregex re(L"full-path\\s*=\\s*\"([^\"]+)\""); std::wsmatch m;
      if(std::regex_search(container,m,re))opfPath=m[1]; }
    if(opfPath.empty()){ LogError(L"EPUB: 找不到OPF"); return false; }
    auto oit=files.find(opfPath);
    if(oit==files.end()){ LogError(L"EPUB: OPF文件缺失 "+opfPath); return false; }
    std::wstring opf=U2W(std::string((char*)oit->second.data(),oit->second.size()));
    std::wstring opfDir;
    { size_t k=opfPath.find_last_of('/'); if(k!=std::wstring::npos)opfDir=opfPath.substr(0,k); }
    { std::wregex re(L"<dc:title[^>]*>([^<]*)</dc:title>",std::regex::icase); std::wsmatch m;
      if(std::regex_search(opf,m,re))book.title=Trim(m[1]); }
    std::map<std::wstring,std::wstring> manifest;
    { std::wregex re(L"<item\\b[^>]*>",std::regex::icase);
      for(auto i=std::wsregex_iterator(opf.begin(),opf.end(),re);i!=std::wsregex_iterator();i++){
          std::wstring tag=i->str();
          std::wstring id=GetAttr(tag,L"id"),href=GetAttr(tag,L"href");
          if(!id.empty()&&!href.empty())manifest[id]=UrlDecodeW(href);
      } }
    std::vector<std::wstring> spine;
    { std::wregex re(L"<itemref\\b[^>]*>",std::regex::icase);
      for(auto i=std::wsregex_iterator(opf.begin(),opf.end(),re);i!=std::wsregex_iterator();i++){
          std::wstring idref=GetAttr(i->str(),L"idref");
          if(!idref.empty())spine.push_back(idref);
      } }
    std::wstring full;
    for(auto& idref:spine){
        auto mit=manifest.find(idref); if(mit==manifest.end())continue;
        std::wstring path=PathNorm(opfDir,mit->second);
        auto fit=files.find(path); if(fit==files.end())continue;
        std::wstring html=U2W(std::string((char*)fit->second.data(),fit->second.size()));
        std::wstring text=HtmlToText(html);
        if(text.empty())continue;
        std::wstring title;
        size_t k=text.find('\n');
        title=Trim(k==std::wstring::npos?text:text.substr(0,k));
        if(title.size()>40)title=title.substr(0,40)+L"…";
        if(title.empty())title=L"第"+std::to_wstring(book.chapters.size()+1)+L"节";
        Chapter c; c.title=title; c.start=(int)full.size();
        full+=text; full+=L"\n\n";
        c.end=(int)full.size();
        book.chapters.push_back(c);
    }
    book.text=std::move(full);
    return !book.chapters.empty();
}

// ---------------- TXT / MD 分章 ----------------
static void SplitChaptersRegex(Book& book,bool markdown){
    const std::wstring& t=book.text;
    std::vector<std::pair<int,std::wstring>> starts;
    std::wregex reTxt(LR"(^\s{0,8}(第[0-9零一二三四五六七八九十百千万两]+[章节回卷部篇集]|序章|序言|前言|楔子|引子|尾声|终章|后记|番外.{0,20}|Chapter\s+[0-9]+.{0,40})\s*$)",std::regex::icase);
    size_t pos=0;
    while(pos<t.size()){
        size_t nl=t.find('\n',pos);
        size_t len=(nl==std::wstring::npos?t.size():nl)-pos;
        if(len>0&&len<80){
            std::wstring line=Trim(t.substr(pos,len));
            bool hit=false;
            if(markdown){
                if(line.size()>2&&line[0]=='#'){
                    int h=0; while(h<(int)line.size()&&line[h]=='#')h++;
                    if(h<=6&&h<(int)line.size()&&line[h]==' ')hit=true;
                }
            }else hit=std::regex_match(line,reTxt);
            if(hit){
                std::wstring title=line;
                if(markdown){ size_t k=title.find_first_not_of('#'); title=Trim(title.substr(k)); }
                if(title.size()>50)title=title.substr(0,50)+L"…";
                starts.push_back({(int)pos,title});
            }
        }
        if(nl==std::wstring::npos)break;
        pos=nl+1;
    }
    if(starts.size()<2){
        int idx=1; size_t p=0;
        while(p<t.size()){
            size_t end=p+3000; if(end>=t.size())end=t.size();
            else{ size_t nl=t.find('\n',end); if(nl!=std::wstring::npos&&nl-end<500)end=nl; else end=t.size()<end+500?t.size():end; }
            Chapter c; c.title=L"第"+std::to_wstring(idx++)+L"段"; c.start=(int)p; c.end=(int)end;
            book.chapters.push_back(c);
            p=end; while(p<t.size()&&t[p]=='\n')p++;
        }
        return;
    }
    if(starts[0].first>0){
        Chapter c; c.title=L"开始"; c.start=0; c.end=starts[0].first; book.chapters.push_back(c);
    }
    for(size_t i=0;i<starts.size();i++){
        Chapter c; c.title=starts[i].second; c.start=starts[i].first;
        c.end=(i+1<starts.size())?starts[i+1].first:(int)t.size();
        book.chapters.push_back(c);
    }
}
static std::wstring FileStem(const std::wstring& path){
    size_t k=path.find_last_of(L"\\/"); std::wstring name=k==std::wstring::npos?path:path.substr(k+1);
    size_t d=name.find_last_of('.'); if(d!=std::wstring::npos)name=name.substr(0,d);
    return name;
}
static bool LoadBook(const std::wstring& path,Book& book){
    book=Book();
    std::vector<uint8_t> bytes;
    if(!ReadFileBytes(path,bytes)){ LogError(L"读取失败: "+path); return false; }
    std::wstring ext=LowerW(path.substr(path.find_last_of('.')+1));
    bool ok=false;
    if(ext==L"epub"){ ok=LoadEpub(bytes,book); if(book.title.empty())book.title=FileStem(path); }
    else{
        book.title=FileStem(path);
        book.text=DecodeText(bytes);
        NormalizeNewlines(book.text);
        if(Trim(book.text).empty()){ LogError(L"空文件: "+path); return false; }
        SplitChaptersRegex(book,ext==L"md"||ext==L"markdown");
        ok=true;
    }
    if(ok){
        wchar_t b[128]; swprintf(b,128,L"打开《%s》 %zu章 %zu字",book.title.c_str(),book.chapters.size(),book.text.size());
        LogInfo(b);
    }
    return ok;
}

// ---------------- 搜索 ----------------
struct SearchHit{ int chap,off; std::wstring context; };
static std::vector<SearchHit> FindAll(Book& book,const std::wstring& query,int cap=500){
    std::vector<SearchHit> hits;
    if(query.empty())return hits;
    std::wstring lt=LowerW(book.text),lq=LowerW(query);
    size_t p=0;
    while((p=lt.find(lq,p))!=std::wstring::npos&&(int)hits.size()<cap){
        SearchHit h; h.off=(int)p; h.chap=0;
        for(size_t i=0;i<book.chapters.size();i++)
            if(p>=(size_t)book.chapters[i].start&&p<(size_t)book.chapters[i].end){ h.chap=(int)i; break; }
        size_t a=p>20?p-20:0,b=p+lq.size()+20; if(b>book.text.size())b=book.text.size();
        std::wstring ctx=book.text.substr(a,b-a);
        ReplaceAll(ctx,L"\n",L" ");
        h.context=ctx;
        hits.push_back(h);
        p+=lq.size();
    }
    return hits;
}

// ---------------- TTS 分句（偏移基于显示文本，\n已转\r） ----------------
static std::vector<TtsSentence> SplitSentences(const std::wstring& t){
    std::vector<TtsSentence> pieces;
    size_t i=0,n=t.size();
    while(i<n){
        while(i<n&&iswspace(t[i]))i++;
        if(i>=n)break;
        size_t start=i;
        while(i<n){
            wchar_t c=t[i];
            bool term=(c==L'。'||c==L'！'||c==L'？'||c==L'!'||c==L'?'||c==L'；'||c==L';'||c==L'…'||c=='\r'||c=='\n');
            if(!term&&c=='.'&&i+1<n&&(t[i+1]==' '||t[i+1]=='\r'||t[i+1]=='\n'))term=true;
            i++;
            if(term||i-start>400)break;
        }
        TtsSentence s; s.start=(int)start; s.end=(int)i; s.text=t.substr(start,i-start);
        pieces.push_back(s);
    }
    std::vector<TtsSentence> out;
    for(auto& p:pieces){
        if(!out.empty()&&p.end-out.back().start<=220){ out.back().end=p.end; out.back().text+=p.text; }
        else out.push_back(p);
    }
    return out;
}
static std::wstring CleanForTts(std::wstring s){
    static const std::wregex reImg(L"!\\[[^\\]]*\\]\\([^)]*\\)");
    static const std::wregex reLink(L"\\[([^\\]]*)\\]\\([^)]*\\)");
    static const std::wregex reUrl(L"https?://\\S+");
    static const std::wregex reMark(L"[#*`>~]+");
    s=std::regex_replace(s,reImg,L"");
    s=std::regex_replace(s,reLink,L"$1");
    s=std::regex_replace(s,reUrl,L"");
    s=std::regex_replace(s,reMark,L"");
    return Trim(s);
}
