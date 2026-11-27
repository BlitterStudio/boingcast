// raop_sender.h - oracle adapter.
//
// The C++ test suite of airplay2-sender-cpp (core_tests.cpp, copied here as
// oracle_tests.cpp) includes "raop_sender.h". This header shadows the C++
// sender with a class of the same API that drives BoingCast's C port, so the
// original tests and their in-process fake receiver check the port.
#pragma once

#include "raop_auth.h"
#include "raop_creds.h"
#include "raop_io.h"
#include "raop_log.h"
#include "ring_buffer.h"

#include <chrono>
#include <cstring>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

extern "C" {
#include "../../src/core/bc_sender.h"
#include "../../src/crypto/bc_dispatch.h"
}

namespace fxchain {

struct RaopEvents {
    std::function<void(bool ok, const std::string& error)> launched;
    std::function<void()> closed;
    std::function<void(const std::string& deviceName)> pinRequired;
    std::function<void(const std::string& deviceId, const std::string& credsJson)> credentialsObtained;
};

struct RaopIdentity {
    std::string name     = "airplay2-sender-cpp";
    std::string deviceId = "AA:BB:CC:DD:EE:FF";
    std::string model    = "iPhone14,3";
};

inline uint32_t ipOf(const std::string& s) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    std::sscanf(s.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d);
    return (a << 24) | (b << 16) | (c << 8) | d;
}
inline std::string ipStr(uint32_t v) {
    return std::to_string(v >> 24) + "." + std::to_string((v >> 16) & 255) + "." +
           std::to_string((v >> 8) & 255) + "." + std::to_string(v & 255);
}

class RaopSender {
public:
    using Clock = std::chrono::steady_clock;

    RaopSender(RaopIo& io, RaopEvents events, RaopLogSink log = {})
        : io_(io), events_(std::move(events)), log_(std::move(log)),
          clock_([] { return Clock::now(); }), mem_(bc_sender_size() + 16) {
        bc_kernels_select(&k_, BC_T_COUNT);
        bio_ = { this, &tcpConnect_, &tcpSend_, &tcpClose_, &udpBind_, &udpSend_, &udpClose_ };
        env_ = { this, &nowUs_, &ntpNow_, &random_, &log_cb_, nullptr, nullptr, &alloc_, &free_ };
        bc_sender_events ev = { this, &launched_, &closed_, &pin_, nullptr, &failed_, &creds_ };
        s_ = bc_sender_init(mem_.data(), &bio_, &env_, &ev, &k_);
        ringStore_.resize(1u << 16);
        bc_ring_init(&ring_, ringStore_.data(), 1u << 16);
        bc_sender_attach_ring(s_, &ring_);
        RaopIdentity d;
        setIdentity(d);
    }
    ~RaopSender() { if (active()) stop(); }

    void attachRing(RingBuffer<int16_t>* ring) { src_ = ring; }
    void setInputFormat(uint32_t) {}
    void setAuth(RaopDeviceInfo::Auth auth, bool airplay2, const std::string& deviceId,
                 const std::string& credsJson, const std::string& password) {
        auth_ = auth; ap2_ = airplay2; deviceId_ = deviceId; credsJson_ = credsJson; password_ = password;
    }
    void setIdentity(const RaopIdentity& id) {
        idName_ = id.name; idDev_ = id.deviceId; idModel_ = id.model;
        bc_identity b = { idName_.c_str(), idDev_.c_str(), idModel_.c_str() };
        bc_sender_set_identity(s_, &b);
    }
    void setStrictReceiverAuth(bool strict) { bc_sender_set_strict(s_, strict ? BC_TRUE : BC_FALSE); }
    void setClock(std::function<Clock::time_point()> c) { clock_ = c ? c : [] { return Clock::now(); }; }
    void setNowPlaying(const std::string& t, const std::string& ar, const std::string& al,
                       const std::string& cover = {}, const std::string& mime = {}) {
        cover_ = cover;
        bc_sender_set_now_playing(s_, t.c_str(), ar.c_str(), al.c_str(),
                                  reinterpret_cast<const uint8_t*>(cover_.data()), cover_.size(), mime.c_str());
    }

    void start(const std::string& host, uint16_t port, const std::string& name) {
        name_ = name;
        bc_receiver r{};
        r.addr = ipOf(host); r.port = port; r.name = name_.c_str();
        r.airplay2 = ap2_ ? BC_TRUE : BC_FALSE;
        switch (auth_) {
        case RaopDeviceInfo::Auth::None: r.auth = BC_AUTH_NONE; break;
        case RaopDeviceInfo::Auth::Password: r.auth = BC_AUTH_PASSWORD; break;
        case RaopDeviceInfo::Auth::AuthSetup: r.auth = BC_AUTH_AUTHSETUP; break;
        case RaopDeviceInfo::Auth::LegacyPin: r.auth = BC_AUTH_LEGACY; break;
        case RaopDeviceInfo::Auth::HapTransient: r.auth = BC_AUTH_TRANSIENT; break;
        case RaopDeviceInfo::Auth::HapPin: r.auth = BC_AUTH_PIN; break;
        }
        blob_.clear();
        if (!credsJson_.empty()) {
            if (auto c = raopCredsFromJson(credsJson_)) {
                if (c->ltsk.size() == 32 && c->ltpk.size() == 32) {
                    blob_.assign({'B', 'C', 'C', '1'});
                    blob_.insert(blob_.end(), c->ltsk.begin(), c->ltsk.end());
                    blob_.insert(blob_.end(), c->ltpk.begin(), c->ltpk.end());
                    blob_.push_back(uint8_t(c->atvId.size()));
                    blob_.insert(blob_.end(), c->atvId.begin(), c->atvId.end());
                    blob_.push_back(uint8_t(c->clientId.size()));
                    blob_.insert(blob_.end(), c->clientId.begin(), c->clientId.end());
                }
            }
        }
        if (!credsJson_.empty() && blob_.empty()) blob_.assign({'b', 'a', 'd'});   // unusable: the core says so
        r.password = password_.c_str();
        r.creds = blob_.empty() ? nullptr : blob_.data();
        r.creds_len = blob_.size();
        bc_sender_start(s_, &r);
    }
    void stop() { bc_sender_stop(s_); }
    void submitPin(const std::string& code) { bc_sender_submit_pin(s_, code.c_str()); }
    void setVolume(double pct) { bc_sender_set_volume(s_, int(pct + 0.5)); }
    bool active() const { return bc_sender_state(s_) != BC_ST_IDLE; }
    bool waitingForPin() const { return bc_sender_waiting_for_pin(s_) != 0; }
    std::optional<Clock::time_point> nextDeadline() const {
        long us = bc_sender_next_deadline_us(s_);
        if (us < 0) return std::nullopt;
        return clock_() + std::chrono::microseconds(us);
    }

    void onTcpConnected(RaopTcp ch, const RaopEndpoint& local, const RaopEndpoint& peer) {
        bc_endpoint l{ipOf(local.ip), local.port}, p{ipOf(peer.ip), peer.port};
        bc_sender_on_tcp_connected(s_, bc_tcp(ch), &l, &p);
    }
    void onTcpConnectFailed(RaopTcp ch, const std::string& reason) {
        bc_sender_on_tcp_failed(s_, bc_tcp(ch), reason.c_str());
    }
    void onTcpData(RaopTcp ch, std::span<const uint8_t> bytes) {
        pump_();
        bc_sender_on_tcp_data(s_, bc_tcp(ch), bytes.data(), bytes.size());
    }
    void onTcpClosed(RaopTcp ch, const std::string& reason) {
        bc_sender_on_tcp_closed(s_, bc_tcp(ch), reason.empty() ? nullptr : reason.c_str());
    }
    void onUdpDatagram(RaopUdp s, std::span<const uint8_t> bytes, const RaopEndpoint& from) {
        bc_endpoint f{ipOf(from.ip), from.port};
        bc_sender_on_udp(s_, bc_udp(s), bytes.data(), bytes.size(), &f);
    }
    void tick() { pump_(); bc_sender_tick(s_); }

private:
    // move the test's int16 ring into the port's frame ring
    void pump_() {
        if (!src_) return;
        int16_t buf[2];
        while (src_->availableRead() >= 2 && bc_ring_fill(&ring_) < (1u << 16)) {
            src_->tryPop(std::span<int16_t>(buf, 2));
            uint32_t f = (uint32_t(uint16_t(buf[0])) << 16) | uint16_t(buf[1]);
            bc_ring_write(&ring_, &f, 1);
        }
    }
    static RaopSender* self(void* c) { return static_cast<RaopSender*>(c); }
    static void tcpConnect_(void* c, bc_tcp ch, uint32_t a, uint16_t p) { self(c)->io_.tcpConnect(RaopTcp(ch), ipStr(a), p); }
    static void tcpSend_(void* c, bc_tcp ch, const uint8_t* d, size_t n) { self(c)->io_.tcpSend(RaopTcp(ch), std::span<const uint8_t>(d, n)); }
    static void tcpClose_(void* c, bc_tcp ch, bc_bool f) { self(c)->io_.tcpClose(RaopTcp(ch), f != 0); }
    static uint16_t udpBind_(void* c, bc_udp s) { return self(c)->io_.udpBind(RaopUdp(s)); }
    static void udpSend_(void* c, bc_udp s, const bc_endpoint* to, const uint8_t* d, size_t n) {
        self(c)->io_.udpSend(RaopUdp(s), RaopEndpoint{ipStr(to->addr), to->port}, std::span<const uint8_t>(d, n));
    }
    static void udpClose_(void* c, bc_udp s) { self(c)->io_.udpClose(RaopUdp(s)); }
    static uint64_t nowUs_(void* c) {
        return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(self(c)->clock_().time_since_epoch()).count());
    }
    static uint64_t ntpNow_(void*) {
        using namespace std::chrono;
        const uint64_t us = uint64_t(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());
        return ((us / 1000000ULL + 0x83AA7E80ULL) << 32) | (((us % 1000000ULL) << 32) / 1000000ULL);
    }
    static void random_(void*, uint8_t* out, size_t n) {
        static std::random_device rd;
        for (size_t i = 0; i < n; ++i) out[i] = uint8_t(rd());
    }
    static void log_cb_(void* c, bc_log_level lv, const char* t) {
        if (self(c)->log_) self(c)->log_(lv <= BC_LOG_WARN ? RaopLogLevel::Warn : RaopLogLevel::Info, t);
    }
    static void* alloc_(void*, size_t n) { return std::calloc(1, n); }
    static void free_(void*, void* p) { std::free(p); }
    static void launched_(void* c, bc_bool ok) {
        if (self(c)->events_.launched) self(c)->events_.launched(ok != 0, ok ? std::string() : self(c)->lastErr_);
    }
    static void closed_(void* c) { if (self(c)->events_.closed) self(c)->events_.closed(); }
    static void pin_(void* c) { if (self(c)->events_.pinRequired) self(c)->events_.pinRequired(self(c)->name_); }
    static void failed_(void* c, bc_error, const char* d) { self(c)->lastErr_ = d ? d : ""; }
    static void creds_(void* c, const uint8_t* b, size_t n) {
        // blob: "BCC1" ltsk[32] ltpk[32] idLen id clientLen client
        RaopCreds cr;
        if (n < 70) return;
        cr.ltsk.assign(b + 4, b + 36);
        cr.ltpk.assign(b + 36, b + 68);
        size_t p = 68, al = b[p++];
        cr.atvId.assign(b + p, b + p + al);
        p += al;
        size_t il = b[p++];
        cr.clientId.assign(reinterpret_cast<const char*>(b + p), il);
        if (self(c)->events_.credentialsObtained)
            self(c)->events_.credentialsObtained(self(c)->deviceId_, raopCredsToJson(cr));
    }

    RaopIo& io_;
    RaopEvents events_;
    RaopLogSink log_;
    std::function<Clock::time_point()> clock_;
    std::vector<uint8_t> mem_;
    bc_kernels k_{};
    bc_io bio_{};
    bc_env env_{};
    bc_sender* s_ = nullptr;
    bc_ring ring_{};
    std::vector<uint32_t> ringStore_;
    RingBuffer<int16_t>* src_ = nullptr;
    RaopDeviceInfo::Auth auth_ = RaopDeviceInfo::Auth::None;
    bool ap2_ = false;
    std::string deviceId_, credsJson_, name_, lastErr_;
    std::string idName_, idDev_, idModel_;
    std::vector<uint8_t> blob_;
    std::string cover_, password_;
};

} // namespace fxchain
