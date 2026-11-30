#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
struct mrow { // ข้อมูล 1 เครื่อง ณ วินาทีนี้ (คัดมาจาก snapshot)
  std::string id, status;
  double rx = 0, tx = 0;
};
struct alert { // 1 แจ้งเตือนของกลุ่ม
  std::string kind, group;
  int n = 0, total = 0;
  int64_t since = 0;
  std::vector<std::string> ids;
};
struct counter { // สถานะจำต่อ (กลุ่ม, ชนิด)
  int on = 0, off = 0;
  bool active = false;
  int64_t since = 0;
  // เครื่องที่เข้าเงื่อนไขล่าสุด: ใช้แสดงต่อระหว่างรอเลิกเตือน (ไม่ให้ขึ้น 0/N)
  int n = 0;
  std::vector<std::string> ids;
};
struct astate { // เจ้าของคือลูปหลักเท่านั้น ไม่ต้องใช้ mutex
  std::map<std::string, counter> c; // key = kind + "|" + group
};
std::string group_of(const std::string& id);
std::vector<alert> eval_alerts(const std::vector<mrow>& rows, astate& st,
                               int64_t now);
