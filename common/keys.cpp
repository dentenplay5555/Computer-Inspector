#include "keys.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>
#include <mbedtls/md.h>
#include <psa/crypto.h>
#ifndef _WIN32
#include <cerrno>
#include <unistd.h>
#else
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#endif

static std::string to_hex(const unsigned char* p,size_t n) {
  static const char* hx="0123456789abcdef";
  std::string s;
  for (size_t i=0;i<n;i++) {s+=hx[p[i]>>4]; s+=hx[p[i]&15];}
  return s;
}

std::string rand_hex(size_t n) {
  std::vector<unsigned char> b(n);
  if (psa_generate_random(b.data(),n)!=PSA_SUCCESS) return std::string();
  return to_hex(b.data(),n);
}

std::string hmac_hex(const std::string& key,const std::string& msg) {
  unsigned char out[32];
  if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),(const unsigned char*)key.data(),key.size(),
                      (const unsigned char*)msg.data(),msg.size(),out)!=0) return std::string();
  return to_hex(out,sizeof out);
}

// looks at every byte whatever it finds, so timing does not tell how much of a guess was right
bool same_secret(const std::string& a,const std::string& b) {
  if (a.empty()||a.size()!=b.size()) return false;
  volatile unsigned char d=0;
  for (size_t i=0;i<a.size();i++) d|=(unsigned char)(a[i]^b[i]);
  return d==0;
}

std::string make_join_key() {
  static const char* b32="ABCDEFGHJKLMNPQRSTUVWXYZ23456789";   // no I, O, 0, 1: easy to type
  unsigned char b[17];
  if (psa_generate_random(b,sizeof b)!=PSA_SUCCESS) return std::string();
  std::string s;
  for (int i=0;i<26;i++) {                 // 26 x 5 bits = 130 bits from 136 random bits
    int bit=i*5,v=0;
    for (int k=0;k<5;k++) v=(v<<1)|((b[(bit+k)/8]>>(7-(bit+k)%8))&1);
    if (i&&i%4==0) s+='-';
    s+=b32[v];
  }
  return s;
}

std::string norm_join_key(const std::string& k) {
  std::string s;
  for (char c:k) if (c!='-'&&c!=' ') s+=(char)std::toupper((unsigned char)c);
  return s;
}

bool write_secret_file(const std::string& path,const std::string& data) {
  std::filesystem::path dst(path);
#ifndef _WIN32
  std::string pattern=path+".tmp.XXXXXX";
  std::vector<char> tmp(pattern.begin(),pattern.end());
  tmp.push_back('\0');
  int fd=mkstemp(tmp.data());             // creates the temporary file as 0600
  if (fd<0) return false;
  size_t off=0;
  while (off<data.size()) {
    ssize_t n=::write(fd,data.data()+off,data.size()-off);
    if (n<0&&errno==EINTR) continue;
    if (n<=0) {::close(fd);::unlink(tmp.data());return false;}
    off+=static_cast<size_t>(n);
  }
  bool ok=::fsync(fd)==0;
  if (::close(fd)!=0) ok=false;
  if (!ok||::rename(tmp.data(),dst.c_str())!=0) {::unlink(tmp.data());return false;}
#else
  std::filesystem::path tmp=dst;
  std::string suffix=rand_hex(12);
  if (suffix.empty()) return false;
  tmp+=L".tmp."+std::wstring(suffix.begin(),suffix.end());
  HANDLE token=nullptr;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return false;
  DWORD user_size=0;
  GetTokenInformation(token,TokenUser,nullptr,0,&user_size);
  std::vector<unsigned char> user_data(user_size);
  bool got_user=user_size&&GetTokenInformation(token,TokenUser,user_data.data(),user_size,&user_size);
  CloseHandle(token);
  if (!got_user) return false;
  LPWSTR sid_text=nullptr;
  if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user_data.data())->User.Sid,&sid_text)) return false;
  // and administrators: an agent that joined as the student is started with their rights at times
  std::wstring sddl=L"D:P(A;;FA;;;"+std::wstring(sid_text)+L")(A;;FA;;;BA)";
  LocalFree(sid_text);
  PSECURITY_DESCRIPTOR descriptor=nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&descriptor,nullptr)) return false;
  SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
  HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,&sa,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  LocalFree(descriptor);
  if (h==INVALID_HANDLE_VALUE) return false;
  size_t off=0;
  while (off<data.size()) {
    DWORD count=static_cast<DWORD>(std::min<size_t>(data.size()-off,1u<<20)),written=0;
    if (!WriteFile(h,data.data()+off,count,&written,nullptr)||written==0) {CloseHandle(h);DeleteFileW(tmp.c_str());return false;}
    off+=written;
  }
  bool ok=FlushFileBuffers(h)!=0;
  if (!CloseHandle(h)) ok=false;
  if (!ok||!MoveFileExW(tmp.c_str(),dst.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(tmp.c_str());
    return false;
  }
#endif
  return true;
}
