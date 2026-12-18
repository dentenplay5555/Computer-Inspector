// full-resolution h.264 on windows
//  capture: desktop duplication (dxgi), which also says when nothing changed; gdi where that
//           is not available (some virtual machines, rotated screens)
//  encode:  the h.264 encoder that comes with windows (media foundation, on the cpu)
#include "video.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <codecapi.h>
#include <mmsystem.h>
#include <wrl/client.h>
#if defined(_M_X64)||defined(__SSE2__)
#include <emmintrin.h>
#define CI_SSE2 1
#endif
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
// CLSID_CMSH264EncoderMFT, spelled out because not every sdk's import library has it
const GUID H264_ENCODER={0x6ca50344,0x051a,0x4ded,{0x97,0x79,0xa4,0x33,0x05,0x16,0x5e,0x35}};

std::string hex(const char* what,HRESULT hr) {
  char b[96];
  std::snprintf(b,sizeof b,"%s failed (0x%08lx)",what,(unsigned long)hr);
  return b;
}

// a few threads that share out the lines of a picture. they sleep in between
class crew {
public:
  crew() {
    int n=std::clamp((int)std::thread::hardware_concurrency()/2,1,4);
    for (int i=1;i<n;i++) th_.emplace_back([this]{work();});
  }
  ~crew() {
    {std::lock_guard<std::mutex> l(mu_); end_=true;}
    go_.notify_all();
    for (auto& t:th_) t.join();
  }
  // f(from,to) for parts of from..to-1, each starting an even number of lines in; returns when all are done
  void lines(int from,int to,const std::function<void(int,int)>& f) {
    int n=(int)th_.size()+1;
    if (n==1||to-from<64) {f(from,to); return;}
    int step=((to-from)/(n*2)+2)&~1;         // more parts than threads: a slow one holds up less
    {
      std::lock_guard<std::mutex> l(mu_);
      f_=&f; at_=from; to_=to; step_=step; busy_=0; turn_++;
    }
    go_.notify_all();
    std::unique_lock<std::mutex> l(mu_);
    part(l);
    done_.wait(l,[&]{return busy_==0;});
    f_=nullptr;
  }
private:
  void part(std::unique_lock<std::mutex>& l) {
    while (f_&&at_<to_) {
      int a=at_,b=std::min(to_,at_+step_);
      at_=b; busy_++;
      const auto* f=f_;
      l.unlock(); (*f)(a,b); l.lock();
      if (--busy_==0&&at_>=to_) done_.notify_all();
    }
  }
  void work() {
    std::unique_lock<std::mutex> l(mu_);
    uint64_t seen=0;
    while (!end_) {
      go_.wait(l,[&]{return end_||turn_!=seen;});
      seen=turn_;
      part(l);
    }
  }
  std::vector<std::thread> th_;
  std::mutex mu_;
  std::condition_variable go_,done_;
  const std::function<void(int,int)>* f_=nullptr;
  int at_=0,to_=0,step_=0,busy_=0;
  uint64_t turn_=0;
  bool end_=false;
};

class win_source: public video_source {
public:
  ~win_source() override {
    close_encoder();
    dupl_.Reset(); staging_.Reset(); ctx_.Reset(); dev_.Reset();
    if (dc_) {SelectObject(dc_,old_); DeleteDC(dc_);}
    if (bmp_) DeleteObject(bmp_);
    if (mf_) {timeEndPeriod(1); MFShutdown();}
    if (com_) CoUninitialize();
  }

  bool open(int fps,int kbps,std::string& why) override {
    fps_=fps; kbps_=kbps;
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    com_=SUCCEEDED(hr);
    if (FAILED(hr=MFStartup(MF_VERSION,MFSTARTUP_LITE))) {why=hex("MFStartup",hr); return false;}
    mf_=true;
    timeBeginPeriod(1);                      // windows otherwise sleeps in steps of 15 ms
    SetProcessDPIAware();                    // else windows hands out a scaled-down screen
    if (!make_canvas()) {why="no screen"; return false;}
    open_dupl();
    return open_encoder(why);
  }

  got next(bool always,std::string& out,bool& key) override {
    const int64_t t0=us();
    last=cost{};
    if (GetSystemMetrics(SM_CXSCREEN)!=W_||GetSystemMetrics(SM_CYSCREEN)!=H_) {
      // resolution changed: start over in the new size, with a key frame
      std::string why;
      dupl_.Reset(); staging_.Reset();
      close_encoder();
      if (!make_canvas()||!open_encoder(why)) return got::unavailable;
      open_dupl();
      force_key();
    }
    if (!enc_) {std::string why; if (!open_encoder(why)) return got::unavailable; force_key();}
    if (!capture()) return got::unavailable;
    if (!have_) return got::none;
    cursor_moved();
    const int64_t t1=us();
    last.cap=t1-t0;
    if (y0_>=y1_&&!always&&!want_key_) return got::none;
    if (y0_<y1_) {
      compose();
      crew_.lines(y0_&~1,std::min(h_,y1_),[this](int a,int b){to_nv12(a,b);});
      y0_=H_; y1_=0;
    }
    const int64_t t2=us();
    last.conv=t2-t1;
    got r=encode(out,key);
    last.enc=us()-t2;
    return r;
  }

  void force_key() override {want_key_=true;}
  void set_kbps(int kbps) override {
    kbps_=kbps;
    if (api_) {VARIANT v; v.vt=VT_UI4; v.ulVal=(ULONG)kbps*1000; api_->SetValue(&CODECAPI_AVEncCommonMeanBitRate,&v);}
  }
  int width() const override {return w_;}
  int height() const override {return h_;}
  std::string name() const override {return std::string(dupl_?"desktop duplication":"gdi")+" + windows h.264 encoder (cpu)";}

private:
  static int64_t us() {
    LARGE_INTEGER f,c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart*1e6/(double)f.QuadPart);
  }
  void touch(int a,int b) {y0_=std::min(y0_,a); y1_=std::max(y1_,b);}   // lines a..b-1 changed

  // ---- picture memory: clean_ is the desktop, the dib is the desktop with the pointer on it
  bool make_canvas() {
    W_=GetSystemMetrics(SM_CXSCREEN); H_=GetSystemMetrics(SM_CYSCREEN);
    w_=W_&~1; h_=H_&~1;                      // h.264 4:2:0 needs even sizes; an odd last line is left out
    if (w_<16||h_<16) return false;
    if (dc_) {SelectObject(dc_,old_); DeleteDC(dc_); dc_=nullptr;}
    if (bmp_) {DeleteObject(bmp_); bmp_=nullptr;}
    BITMAPINFO bi{};
    bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth=W_; bi.bmiHeader.biHeight=-H_;
    bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32; bi.bmiHeader.biCompression=BI_RGB;
    void* p=nullptr;
    dc_=CreateCompatibleDC(nullptr);
    bmp_=dc_?CreateDIBSection(dc_,&bi,DIB_RGB_COLORS,&p,nullptr,0):nullptr;
    if (!bmp_) {if (dc_) {DeleteDC(dc_); dc_=nullptr;} return false;}
    old_=SelectObject(dc_,bmp_);
    px_=(uint8_t*)p;
    clean_.assign((size_t)W_*H_*4,0);
    nv12_.resize((size_t)w_*h_*3/2);
    y0_=0; y1_=H_;
    cur_top_=cur_bot_=0;
    have_=false;
    return true;
  }

  // ---- capture
  void open_dupl() {
    dupl_.Reset(); staging_.Reset(); ctx_.Reset(); dev_.Reset();
    ComPtr<IDXGIFactory1> fac;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) return;
    ComPtr<IDXGIAdapter1> ad;
    for (UINT a=0;fac->EnumAdapters1(a,&ad)==S_OK;a++,ad.Reset()) {
      ComPtr<IDXGIOutput> o;
      for (UINT i=0;ad->EnumOutputs(i,&o)==S_OK;i++,o.Reset()) {
        DXGI_OUTPUT_DESC d;
        if (FAILED(o->GetDesc(&d))||!d.AttachedToDesktop) continue;
        if (d.DesktopCoordinates.left!=0||d.DesktopCoordinates.top!=0) continue;   // the primary one
        if (d.Rotation!=DXGI_MODE_ROTATION_IDENTITY&&d.Rotation!=DXGI_MODE_ROTATION_UNSPECIFIED) return;
        ComPtr<IDXGIOutput1> o1;
        if (FAILED(o.As(&o1))) return;
        if (FAILED(D3D11CreateDevice(ad.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev_,nullptr,&ctx_))) return;
        dupl_hr_=o1->DuplicateOutput(dev_.Get(),&dupl_);
        return;
      }
    }
  }
  // false: the screen cannot be read right now
  bool capture() {
    if (!dupl_&&(dupl_hr_==E_ACCESSDENIED||dupl_hr_==DXGI_ERROR_ACCESS_LOST)) {
      open_dupl();                           // after the lock screen or an admin prompt
      if (!dupl_&&dupl_hr_==E_ACCESSDENIED) {have_=false; return false;}
    }
    if (!dupl_) return capture_gdi();
    DXGI_OUTDUPL_FRAME_INFO fi{};
    ComPtr<IDXGIResource> res;
    HRESULT hr=dupl_->AcquireNextFrame(0,&fi,&res);
    if (hr==DXGI_ERROR_WAIT_TIMEOUT) return true;
    if (FAILED(hr)) {
      dupl_.Reset(); dupl_hr_=DXGI_ERROR_ACCESS_LOST;
      return true;                           // opened again on the next call
    }
    // windows says whether the pointer is already part of the picture
    if (fi.LastMouseUpdateTime.QuadPart) ptr_vis_=fi.PointerPosition.Visible!=0;
    if (fi.LastPresentTime.QuadPart||!have_) {
      ComPtr<ID3D11Texture2D> tex;
      if (SUCCEEDED(res.As(&tex))&&copy_tex(tex.Get())) have_=true;
    }
    dupl_->ReleaseFrame();
    return true;
  }
  bool copy_tex(ID3D11Texture2D* tex) {
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    if (d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||(int)d.Width!=W_||(int)d.Height!=H_) return false;
    if (!staging_) {
      d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; d.MiscFlags=0;
      d.MipLevels=1; d.ArraySize=1;
      if (FAILED(dev_->CreateTexture2D(&d,nullptr,&staging_))) return false;
    }
    ctx_->CopyResource(staging_.Get(),tex);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx_->Map(staging_.Get(),0,D3D11_MAP_READ,0,&m))) return false;
    // find the lines that changed while copying: only those are converted again, and some
    // drivers report an update when nothing changed
    take((const uint8_t*)m.pData,m.RowPitch);
    ctx_->Unmap(staging_.Get(),0);
    return true;
  }
  // copies a new picture to clean_ and notes which lines changed
  void take(const uint8_t* pic,size_t pitch) {
    std::mutex mu;
    crew_.lines(0,H_,[&](int a,int b) {
      int lo=H_,hi=0;
      for (int y=a;y<b;y++) {
        uint8_t* to=&clean_[(size_t)y*W_*4];
        const uint8_t* from=pic+(size_t)y*pitch;
        if (have_&&std::memcmp(to,from,(size_t)W_*4)==0) continue;
        std::memcpy(to,from,(size_t)W_*4);
        lo=std::min(lo,y); hi=y+1;
      }
      if (lo<hi) {std::lock_guard<std::mutex> l(mu); touch(lo,hi);}
    });
  }
  bool capture_gdi() {
    ptr_vis_=true;
    HDC s=GetDC(nullptr);
    if (!s) return false;
    bool ok=BitBlt(dc_,0,0,W_,H_,s,0,0,SRCCOPY)!=0;
    ReleaseDC(nullptr,s);
    GdiFlush();
    if (!ok) {have_=false; return false;}
    take(px_,(size_t)W_*4);
    have_=true;
    return true;
  }
  void cursor_moved() {
    CURSORINFO c{}; c.cbSize=sizeof c;
    if (!GetCursorInfo(&c)) return;
    bool vis=ptr_vis_&&(c.flags&CURSOR_SHOWING);
    bool mv=vis!=cur_vis_||(vis&&(c.ptScreenPos.x!=cur_.x||c.ptScreenPos.y!=cur_.y||c.hCursor!=cur_h_));
    cur_vis_=vis; cur_=c.ptScreenPos; cur_h_=c.hCursor;
    if (mv) touch(cur_.y,cur_.y+1);          // compose() adds the lines it really covers
  }
  // puts the changed lines, with the pointer on them, into the dib
  void compose() {
    touch(cur_top_,cur_bot_);                // where the pointer was drawn last time
    ICONINFO ii{};
    const bool draw=cur_vis_&&cur_h_&&GetIconInfo(cur_h_,&ii);
    cur_top_=cur_bot_=0;
    if (draw) {
      BITMAP b{};
      GetObjectW(ii.hbmMask,sizeof b,&b);
      cur_top_=std::clamp((int)cur_.y-(int)ii.yHotspot,0,H_);
      cur_bot_=std::clamp((int)cur_.y-(int)ii.yHotspot+(int)b.bmHeight,0,H_);
      touch(cur_top_,cur_bot_);
    }
    y0_=std::clamp(y0_,0,H_); y1_=std::clamp(y1_,0,H_);
    if (y0_<y1_) std::memcpy(px_+(size_t)y0_*W_*4,&clean_[(size_t)y0_*W_*4],(size_t)(y1_-y0_)*W_*4);
    if (!draw) return;
    DrawIconEx(dc_,cur_.x-(int)ii.xHotspot,cur_.y-(int)ii.yHotspot,cur_h_,0,0,0,nullptr,DI_NORMAL);
    GdiFlush();
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
  }

  // bgra -> nv12, bt.709 limited range (what browsers assume for hd video). lines from..to-1,
  // from is even
  void to_nv12(int from,int to) {
    const int stride=W_*4;
    uint8_t* yp=nv12_.data();
    uint8_t* uv=yp+(size_t)w_*h_;
    to=std::min(h_,(to+1)&~1);
    for (int y=from;y<to;y++) {
      const uint8_t* p=px_+(size_t)y*stride;
      uint8_t* o=yp+(size_t)y*w_;
      int x=0;
#ifdef CI_SSE2
      const __m128i z=_mm_setzero_si128(),ky=_mm_set_epi16(0,47,157,16,0,47,157,16),rd=_mm_set1_epi32(128+(16<<8));
      auto four=[&](const uint8_t* q) {         // 4 pixels -> 4 sums, 32 bit
        __m128i v=_mm_loadu_si128((const __m128i*)q);
        __m128i a=_mm_madd_epi16(_mm_unpacklo_epi8(v,z),ky),b=_mm_madd_epi16(_mm_unpackhi_epi8(v,z),ky);
        __m128i e=_mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(a),_mm_castsi128_ps(b),0x88));
        __m128i f=_mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(a),_mm_castsi128_ps(b),0xDD));
        return _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(e,f),rd),8);
      };
      for (;x+16<=w_;x+=16) {
        const uint8_t* q=p+4*x;
        _mm_storeu_si128((__m128i*)(o+x),_mm_packus_epi16(_mm_packs_epi32(four(q),four(q+16)),_mm_packs_epi32(four(q+32),four(q+48))));
      }
#endif
      for (;x<w_;x++) o[x]=(uint8_t)(((16*p[4*x]+157*p[4*x+1]+47*p[4*x+2]+128)>>8)+16);
    }
    for (int y=from;y<to;y+=2) {
      const uint8_t* a=px_+(size_t)y*stride;
      const uint8_t* c=a+stride;
      uint8_t* o=uv+(size_t)(y/2)*w_;
      int x=0;
#ifdef CI_SSE2
      const __m128i z=_mm_setzero_si128();
      const __m128i ku=_mm_set_epi16(0,-26,-86,112,0,-26,-86,112),kv=_mm_set_epi16(0,112,-102,-10,0,112,-102,-10);
      const __m128i rd=_mm_set1_epi32(512+(128<<10));
      auto two=[&](int i) {                     // 4x2 pixels -> u v u v, 32 bit
        __m128i s=_mm_loadu_si128((const __m128i*)(a+i)),t=_mm_loadu_si128((const __m128i*)(c+i));
        __m128i l=_mm_add_epi16(_mm_unpacklo_epi8(s,z),_mm_unpacklo_epi8(t,z));
        __m128i h=_mm_add_epi16(_mm_unpackhi_epi8(s,z),_mm_unpackhi_epi8(t,z));
        __m128i m=_mm_add_epi16(_mm_unpacklo_epi64(l,h),_mm_unpackhi_epi64(l,h));
        __m128i u=_mm_madd_epi16(m,ku),v=_mm_madd_epi16(m,kv);      // bg ra bg ra
        __m128i e=_mm_unpacklo_epi32(u,v),f=_mm_unpackhi_epi32(u,v);   // bg bg' ra ra' per pair
        __m128i r=_mm_add_epi32(_mm_unpacklo_epi64(e,f),_mm_unpackhi_epi64(e,f));
        return _mm_srai_epi32(_mm_add_epi32(r,rd),10);
      };
      for (;x+8<=w_/2;x+=8)
        _mm_storeu_si128((__m128i*)(o+2*x),_mm_packus_epi16(_mm_packs_epi32(two(8*x),two(8*x+16)),_mm_packs_epi32(two(8*x+32),two(8*x+48))));
#endif
      for (;x<w_/2;x++) {
        int b=a[8*x]+a[8*x+4]+c[8*x]+c[8*x+4];
        int g=a[8*x+1]+a[8*x+5]+c[8*x+1]+c[8*x+5];
        int r=a[8*x+2]+a[8*x+6]+c[8*x+2]+c[8*x+6];
        o[2*x]=(uint8_t)(((112*b-86*g-26*r+512)>>10)+128);
        o[2*x+1]=(uint8_t)(((112*r-102*g-10*b+512)>>10)+128);
      }
    }
  }

  // ---- encoder
  void close_encoder() {api_.Reset(); enc_.Reset(); seq_hdr_.clear();}
  void set_u32(const GUID& k,ULONG x) {VARIANT v; v.vt=VT_UI4; v.ulVal=x; api_->SetValue(&k,&v);}
  bool open_encoder(std::string& why) {
    close_encoder();
    ComPtr<IMFTransform> e;
    HRESULT hr=CoCreateInstance(H264_ENCODER,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&e));
    if (FAILED(hr)) {why="no H.264 encoder in this Windows: "+hex("CoCreateInstance",hr); return false;}
    if (SUCCEEDED(e.As(&api_))) {
      // settings an older windows does not know are simply refused
      set_u32(CODECAPI_AVEncCommonRateControlMode,eAVEncCommonRateControlMode_CBR);
      set_u32(CODECAPI_AVEncCommonMeanBitRate,(ULONG)kbps_*1000);
      set_u32(CODECAPI_AVEncCommonBufferSize,(ULONG)kbps_*1000/8/8);   // no single huge frames
      set_u32(CODECAPI_AVEncCommonQualityVsSpeed,30);
      set_u32(CODECAPI_AVEncMPVGOPSize,(ULONG)fps_*60);   // key frames come on request
      set_u32(CODECAPI_AVEncMPVDefaultBPictureCount,0);
      VARIANT v; v.vt=VT_BOOL; v.boolVal=VARIANT_TRUE;
      api_->SetValue(&CODECAPI_AVLowLatencyMode,&v);      // one frame in, one frame out
    }
    auto common=[&](IMFMediaType* t) {
      t->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video);
      MFSetAttributeSize(t,MF_MT_FRAME_SIZE,(UINT32)w_,(UINT32)h_);
      MFSetAttributeRatio(t,MF_MT_FRAME_RATE,(UINT32)fps_,1);
      MFSetAttributeRatio(t,MF_MT_PIXEL_ASPECT_RATIO,1,1);
      t->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
      t->SetUINT32(MF_MT_VIDEO_PRIMARIES,MFVideoPrimaries_BT709);
      t->SetUINT32(MF_MT_TRANSFER_FUNCTION,MFVideoTransFunc_709);
      t->SetUINT32(MF_MT_YUV_MATRIX,MFVideoTransferMatrix_BT709);
      t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235);
    };
    ComPtr<IMFMediaType> ot,it;
    if (FAILED(hr=MFCreateMediaType(&ot))||FAILED(hr=MFCreateMediaType(&it))) {why=hex("MFCreateMediaType",hr); return false;}
    common(ot.Get());
    ot->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264);
    ot->SetUINT32(MF_MT_AVG_BITRATE,(UINT32)kbps_*1000);
    ot->SetUINT32(MF_MT_MPEG2_PROFILE,eAVEncH264VProfile_Main);
    if (FAILED(hr=e->SetOutputType(0,ot.Get(),0))) {
      why="the encoder refused "+std::to_string(w_)+"x"+std::to_string(h_)+": "+hex("SetOutputType",hr);
      return false;
    }
    common(it.Get());
    it->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12);
    if (FAILED(hr=e->SetInputType(0,it.Get(),0))) {why=hex("SetInputType",hr); return false;}
    // sps and pps, in case a key frame comes without them
    ComPtr<IMFMediaType> cur;
    if (SUCCEEDED(e->GetOutputCurrentType(0,&cur))) {
      UINT32 n=0;
      if (SUCCEEDED(cur->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER,&n))&&n>0) {
        seq_hdr_.resize(n);
        cur->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER,(UINT8*)&seq_hdr_[0],n,nullptr);
      }
    }
    e->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0);
    e->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0);
    enc_=e;
    return true;
  }
  static bool has_sps(const std::string& s) {
    for (size_t i=0;i+3<s.size()&&i<256;i++)
      if (s[i]==0&&s[i+1]==0&&s[i+2]==1&&(s[i+3]&0x1F)==7) return true;
    return false;
  }
  got encode(std::string& out,bool& key) {
    out.clear(); key=false;
    if (want_key_&&api_) set_u32(CODECAPI_AVEncVideoForceKeyFrame,1);
    ComPtr<IMFSample> in;
    ComPtr<IMFMediaBuffer> buf;
    BYTE* p=nullptr;
    if (FAILED(MFCreateSample(&in))||FAILED(MFCreateMemoryBuffer((DWORD)nv12_.size(),&buf))||FAILED(buf->Lock(&p,nullptr,nullptr))) return broken();
    std::memcpy(p,nv12_.data(),nv12_.size());
    buf->Unlock();
    buf->SetCurrentLength((DWORD)nv12_.size());
    in->AddBuffer(buf.Get());
    in->SetSampleTime(us()*10);
    in->SetSampleDuration(10000000LL/fps_);
    if (FAILED(enc_->ProcessInput(0,in.Get(),0))) return broken();
    for (;;) {
      MFT_OUTPUT_STREAM_INFO si{};
      enc_->GetOutputStreamInfo(0,&si);
      MFT_OUTPUT_DATA_BUFFER ob{};
      ComPtr<IMFSample> os;
      if (!(si.dwFlags&(MFT_OUTPUT_STREAM_PROVIDES_SAMPLES|MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
        ComPtr<IMFMediaBuffer> b;
        DWORD n=std::max<DWORD>(si.cbSize,(DWORD)nv12_.size());
        if (FAILED(MFCreateSample(&os))||FAILED(MFCreateMemoryBuffer(n,&b))) return broken();
        os->AddBuffer(b.Get());
        ob.pSample=os.Get();
      }
      DWORD st=0;
      HRESULT hr=enc_->ProcessOutput(0,1,&ob,&st);
      if (ob.pEvents) ob.pEvents->Release();
      if (hr==MF_E_TRANSFORM_NEED_MORE_INPUT) break;
      if (hr==MF_E_TRANSFORM_STREAM_CHANGE) continue;
      if (FAILED(hr)) return broken();
      if (!os) os.Attach(ob.pSample);
      if (!os) break;
      UINT32 cp=0;
      if (SUCCEEDED(os->GetUINT32(MFSampleExtension_CleanPoint,&cp))&&cp) key=true;
      ComPtr<IMFMediaBuffer> b;
      DWORD n=0;
      if (SUCCEEDED(os->ConvertToContiguousBuffer(&b))&&SUCCEEDED(b->Lock(&p,nullptr,&n))) {
        out.append((const char*)p,n);
        b->Unlock();
      }
    }
    if (out.empty()) return got::none;
    if (key) {
      want_key_=false;
      if (!has_sps(out)) out.insert(0,seq_hdr_);
    }
    return got::frame;
  }
  got broken() {close_encoder(); return got::unavailable;}   // made again on the next call

  crew crew_;
  int fps_=30,kbps_=8000;
  int W_=0,H_=0,w_=0,h_=0;                   // the screen, and what is encoded (even)
  bool com_=false,mf_=false,have_=false,want_key_=true,ptr_vis_=true,cur_vis_=false;
  int y0_=0,y1_=0;                           // lines changed since the last encoded picture
  int cur_top_=0,cur_bot_=0;                 // lines the pointer is drawn on
  POINT cur_{};
  HCURSOR cur_h_=nullptr;
  HDC dc_=nullptr;
  HBITMAP bmp_=nullptr;
  HGDIOBJ old_=nullptr;
  uint8_t* px_=nullptr;
  std::vector<uint8_t> clean_,nv12_;
  std::string seq_hdr_;
  HRESULT dupl_hr_=S_OK;
  ComPtr<ID3D11Device> dev_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11Texture2D> staging_;
  ComPtr<IDXGIOutputDuplication> dupl_;
  ComPtr<IMFTransform> enc_;
  ComPtr<ICodecAPI> api_;
};
}

std::unique_ptr<video_source> make_video_source() {return std::make_unique<win_source>();}
