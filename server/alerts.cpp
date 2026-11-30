#include "alerts.hpp"
#include <set>

constexpr int MIN_N = 3;            // ต้องไม่น้อยกว่านี้จึงจะเรียกว่า "พร้อมกัน"
constexpr double MIN_FRAC = 0.6;
constexpr double NET_KBPS = 3000;
constexpr int HOLD_OFF = 5;         // วินาทีต่อเนื่องก่อนขึ้น group_offline
constexpr int HOLD_OTHER = 10;      // สำหรับ group_net / group_load
constexpr int CLEAR_AFTER = 10;     // วินาทีที่ไม่จริงติดกันก่อนเลิกเตือน
constexpr size_t MAX_IDS = 50;
constexpr size_t MAX_GROUP_LEN = 64;
static const char* const UNKNOWN_GROUP = "(ไม่ระบุ)";

std::string group_of(const std::string& id) {
    size_t p = id.rfind('-');
    if (p == std::string::npos || p == 0) return UNKNOWN_GROUP;
    std::string g = id.substr(0, p);
    if (g.size() > MAX_GROUP_LEN) g.resize(MAX_GROUP_LEN);
    return g;
}

static bool is_hit(const std::string& kind, const mrow& r) {
    if (kind == "group_offline") return r.status == "offline";
    if (kind == "group_load") return r.status == "crit";
    if (kind == "group_net") return r.rx >= NET_KBPS || r.tx >= NET_KBPS;
    return false;
}

std::vector<alert> eval_alerts(const std::vector<mrow>& rows, astate& st,
                               int64_t now) {
    std::vector<alert> out;
    static const char* const kinds[] = {"group_offline", "group_net", "group_load"};

    // 1) แบ่งเครื่องเข้ากลุ่ม
    std::map<std::string, std::vector<const mrow*>> g;
    for (const auto& r : rows) g[group_of(r.id)].push_back(&r);

    std::set<std::string> seen;  // key ที่ยังใช้อยู่ ไว้ลบของเก่า

    // 2) วนทุกกลุ่ม x ทุก kind
    for (const auto& kv : g) {
        const std::string& name = kv.first;
        if (name == UNKNOWN_GROUP) continue;  // กลุ่ม (ไม่ระบุ) ไม่ตรวจ
        const std::vector<const mrow*>& members = kv.second;
        const int total = static_cast<int>(members.size());

        for (const char* k : kinds) {
            const std::string kind = k;
            const std::string key = kind + "|" + name;
            seen.insert(key);

            int hit = 0;
            for (const mrow* r : members)
                if (is_hit(kind, *r)) ++hit;

            const bool cond = total >= MIN_N && hit >= MIN_N &&
                              hit >= total * MIN_FRAC;

            // 3) อัปเดต counter
            counter& c = st.c[key];
            if (cond) { ++c.on; c.off = 0; }
            else      { ++c.off; c.on = 0; }

            const int hold = (kind == "group_offline") ? HOLD_OFF : HOLD_OTHER;
            if (!c.active && c.on >= hold) {
                c.active = true;
                c.since = now;               // ตั้งครั้งแรกครั้งเดียว
            } else if (c.active && c.off >= CLEAR_AFTER) {
                c.active = false;
                c.since = 0;
            }

            // จำเครื่องที่เข้าเงื่อนไขไว้ ตอนเงื่อนไขยังจริง
            if (cond) {
                c.n = hit;
                c.ids.clear();
                for (const mrow* r : members) {
                    if (c.ids.size() >= MAX_IDS) break;
                    if (is_hit(kind, *r)) c.ids.push_back(r->id);
                }
            }

            // 4) active -> ส่ง alert (ระหว่างรอเลิกเตือนใช้ชุดเครื่องล่าสุดที่จำไว้)
            if (c.active) {
                alert a;
                a.kind = kind;
                a.group = name;
                a.n = c.n;
                a.total = total;
                a.since = c.since;
                a.ids = c.ids;
                out.push_back(a);
            }
        }
    }

    // 5) ลบ counter ของกลุ่มที่ไม่มีเครื่องแล้ว
    for (auto it = st.c.begin(); it != st.c.end();) {
        if (seen.count(it->first)) ++it;
        else it = st.c.erase(it);
    }
    return out;
}
