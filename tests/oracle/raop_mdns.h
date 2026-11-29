// raop_mdns.h - oracle adapter for airplay2-sender-cpp's mdns_tests.cpp:
// the same C++ API, implemented on BoingCast's C port (src/net/bc_mdns.c).
#pragma once

#include "raop_auth.h"
#include "raop_log.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

extern "C" {
#include "../../src/net/bc_mdns.h"
}

namespace fxchain {

struct RaopReceiver {
    std::string name, deviceId, host, ip;
    uint16_t raopPort = 0, airplayPort = 0;
    std::string model;
    uint64_t features = 0;
    uint32_t statusFlags = 0;
    bool passwordRequired = false;
    std::map<std::string, std::string> raopTxt, airplayTxt;
    bool airplay2 = false;
    RaopDeviceInfo::Auth auth = RaopDeviceInfo::Auth::None;
    uint16_t port() const { return raopPort ? raopPort : airplayPort; }
};

namespace detail {
inline std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
inline std::map<std::string, std::string> txtMap(const uint8_t* t, size_t n) {
    std::map<std::string, std::string> m;
    size_t p = 0;
    while (p < n) {
        size_t l = t[p++];
        if (p + l > n) break;
        std::string item(reinterpret_cast<const char*>(t + p), l);
        p += l;
        if (item.empty()) continue;
        size_t eq = item.find('=');
        std::string k = lower(item.substr(0, eq));
        if (!k.empty() && !m.count(k)) m[k] = eq == std::string::npos ? std::string() : item.substr(eq + 1);
    }
    return m;
}
inline std::vector<uint8_t> txtBytes(const std::map<std::string, std::string>& m) {
    std::vector<uint8_t> b;
    for (const auto& [k, v] : m) {
        std::string item = v.empty() ? k + "=" : k + "=" + v;
        b.push_back(uint8_t(item.size()));
        b.insert(b.end(), item.begin(), item.end());
    }
    return b;
}
inline std::string ipStr(uint32_t v) {
    if (!v) return {};
    return std::to_string(v >> 24) + "." + std::to_string((v >> 16) & 255) + "." +
           std::to_string((v >> 8) & 255) + "." + std::to_string(v & 255);
}
inline RaopDeviceInfo::Auth authOf(bc_auth a) {
    switch (a) {
    case BC_AUTH_PASSWORD: return RaopDeviceInfo::Auth::Password;
    case BC_AUTH_AUTHSETUP: return RaopDeviceInfo::Auth::AuthSetup;
    case BC_AUTH_LEGACY: return RaopDeviceInfo::Auth::LegacyPin;
    case BC_AUTH_TRANSIENT: return RaopDeviceInfo::Auth::HapTransient;
    case BC_AUTH_PIN: return RaopDeviceInfo::Auth::HapPin;
    default: return RaopDeviceInfo::Auth::None;
    }
}
inline RaopReceiver fromC(const bc_mdns_receiver& c) {
    RaopReceiver r;
    r.name = c.name; r.deviceId = c.device_id; r.host = c.host; r.ip = ipStr(c.ip);
    r.raopPort = c.raop_port; r.airplayPort = c.airplay_port; r.model = c.model;
    r.features = (uint64_t(c.features_hi) << 32) | c.features_lo;
    r.statusFlags = c.status_flags; r.passwordRequired = c.password != 0;
    r.raopTxt = txtMap(c.raop_txt, c.raop_txt_len); r.airplayTxt = txtMap(c.airplay_txt, c.airplay_txt_len);
    r.airplay2 = c.airplay2 != 0; r.auth = authOf(c.auth);
    return r;
}
}  // namespace detail

inline void raopClassifyReceiver(RaopReceiver& r) {
    bc_mdns_receiver c;
    std::memset(&c, 0, sizeof c);
    std::strncpy(c.model, r.model.c_str(), sizeof c.model - 1);
    c.features_lo = uint32_t(r.features); c.features_hi = uint32_t(r.features >> 32);
    c.status_flags = r.statusFlags; c.password = r.passwordRequired;
    auto rt = detail::txtBytes(r.raopTxt), at = detail::txtBytes(r.airplayTxt);
    if (!rt.empty()) std::memcpy(c.raop_txt, rt.data(), std::min(rt.size(), sizeof c.raop_txt)); c.raop_txt_len = rt.size();
    if (!at.empty()) std::memcpy(c.airplay_txt, at.data(), std::min(at.size(), sizeof c.airplay_txt)); c.airplay_txt_len = at.size();
    bc_mdns_classify(&c);
    r.airplay2 = c.airplay2 != 0;
    r.auth = detail::authOf(c.auth);
}
inline uint64_t raopParseFeatures(const std::string& v) {
    uint32_t lo, hi;
    bc_mdns_parse_features(v.c_str(), &lo, &hi);
    return (uint64_t(hi) << 32) | lo;
}
inline uint32_t raopParseHexFlags(const std::string& v) { return bc_mdns_parse_hex(v.c_str()); }

namespace raop_mdns {
constexpr uint16_t kTypeA = 1, kTypePtr = 12, kTypeTxt = 16, kTypeSrv = 33;
constexpr const char* kRaopService = "_raop._tcp.local";
constexpr const char* kAirplayService = "_airplay._tcp.local";

struct Record {
    std::vector<std::string> labels;
    std::string name;
    uint16_t type = 0;
    uint32_t ttl = 0;
    std::vector<std::string> targetLabels;
    std::string target;
    uint16_t port = 0;
    std::string ipv4;
    std::map<std::string, std::string> txt;
    std::shared_ptr<bc_mdns_rr> c;   // the C record (txt bytes copied)
    std::shared_ptr<std::vector<uint8_t>> txtRaw;
};
using Question = std::pair<std::string, uint16_t>;

inline std::vector<uint8_t> buildQuery(const std::vector<Question>& qs, bool unicast) {
    std::vector<bc_mdns_question> q;
    for (const auto& [n, t] : qs) q.push_back({n.c_str(), t});
    std::vector<uint8_t> out(4096);
    size_t n = bc_mdns_build_query(out.data(), out.size(), q.data(), int(q.size()), unicast);
    out.resize(n);
    return out;
}
inline bool isResponse(std::span<const uint8_t> m) { return bc_mdns_is_response(m.data(), m.size()) != 0; }

inline void collect_(void* ctx, const bc_mdns_rr* rr) {
    auto* out = static_cast<std::vector<Record>*>(ctx);
    Record r;
    r.c = std::make_shared<bc_mdns_rr>(*rr);
    if (rr->txt) {
        r.txtRaw = std::make_shared<std::vector<uint8_t>>(rr->txt, rr->txt + rr->txt_len);
        r.c->txt = r.txtRaw->data();
        r.txt = detail::txtMap(rr->txt, rr->txt_len);
    }
    r.name = rr->name; r.type = rr->type; r.ttl = rr->ttl; r.target = rr->target; r.port = rr->port;
    if (rr->nlabels) r.labels.push_back(rr->label0);
    if (rr->ntarget) r.targetLabels.push_back(rr->target0);
    if (rr->type == kTypeA) r.ipv4 = detail::ipStr(rr->ipv4);
    out->push_back(r);
}
inline bool parseMessage(std::span<const uint8_t> msg, std::vector<Record>& out) {
    std::vector<Record> tmp;
    if (bc_mdns_parse(msg.data(), msg.size(), collect_, &tmp)) return false;
    out.insert(out.end(), tmp.begin(), tmp.end());
    return true;
}

class Catalog {
public:
    Catalog() : c_(std::make_unique<bc_mdns_catalog>()) { bc_mdns_catalog_init(c_.get()); }
    void add(const std::vector<Record>& records) {
        for (const auto& r : records) if (r.c) bc_mdns_catalog_add(c_.get(), r.c.get());
    }
    std::vector<RaopReceiver> receivers() const {
        std::vector<bc_mdns_receiver> buf(32);
        int n = bc_mdns_receivers(c_.get(), buf.data(), 32);
        std::vector<RaopReceiver> out;
        for (int i = 0; i < n; ++i) out.push_back(detail::fromC(buf[size_t(i)]));
        return out;
    }
    std::vector<std::string> unresolvedHosts() const {
        const char* h[32];
        int n = bc_mdns_unresolved(c_.get(), h, 32);
        return std::vector<std::string>(h, h + n);
    }
private:
    std::unique_ptr<bc_mdns_catalog> c_;
};
}  // namespace raop_mdns

struct RaopBrowseOptions {
    std::chrono::milliseconds window{2000};
    std::string interfaceIp;
};
// The socket side is the host's in BoingCast; the live test is not run.
inline std::vector<RaopReceiver> raopBrowseReceivers(const RaopBrowseOptions& = {}, const RaopLogSink& = {}) { return {}; }

}  // namespace fxchain
