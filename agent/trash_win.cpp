#include "trash.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

std::string to_trash(const std::string&path) {
  const int n=MultiByteToWideChar(CP_UTF8,0,path.data(),(int)path.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,path.data(),(int)path.size(),&w[0],n);
  if (w.size()>=MAX_PATH) return "the path is too long";
  w+=L'\0';                                  // a list of names, ended by an empty one
  SHFILEOPSTRUCTW o{};
  o.wFunc=FO_DELETE; o.pFrom=w.c_str();
  o.fFlags=FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_SILENT|FOF_NOERRORUI;
  const int r=SHFileOperationW(&o);
  if (r==0&&!o.fAnyOperationsAborted) return "";
  return r==ERROR_ACCESS_DENIED||r==0x78?"no permission":r==ERROR_SHARING_VIOLATION?"a program is using it":"could not be moved to the recycle bin ("+std::to_string(r)+")";
}
