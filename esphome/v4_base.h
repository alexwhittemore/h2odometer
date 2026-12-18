#pragma once
#include "v3_reference.h"
inline V3Reference v3_reference;
#include "v4_link.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esp_random.h"
#include <mutex>

class V4Base : public AsyncWebHandler {
  std::mutex lock_;
  v4::Report report_{};
  v4::Request pending_{};
  uint32_t requested_ = 0, received_ = 0;
  bool seen_ = false;
  int rssi_ = 0;
  const char *status_ = "No request";

  struct Entry {
    uint32_t at;
    float turns, v3_turns;
    int64_t mcf, v3_mcf;
    uint32_t samples, wakes, errors, rejected;
    int rssi;
    uint16_t seq;
    uint8_t mode, axes;
  };
  Entry history_[64]{};
  unsigned head_ = 0, count_ = 0;
  int64_t production_mcf_ = H2O_I64_NONE;
  float production_turns_ = NAN;

  void expire() {
    if (pending_.command && uint32_t(esphome::millis() - requested_) >= 300000) {
      pending_ = {};
      status_ = "Not confirmed";
    }
  }

 public:
  void production(const H2oReport &r) {
    std::lock_guard<std::mutex> guard(lock_);
    production_mcf_ = r.total_mcf;
    production_turns_ = r.cycles;
  }

  v4::Request receive(const v4::Report &report, float rssi) {
    std::lock_guard<std::mutex> guard(lock_);
    report_ = report;
    rssi_ = int(rssi);
    seen_ = true;
    received_ = esphome::millis();
    history_[head_] = {received_, report.turns, production_turns_, report.total_mcf, production_mcf_,
                       report.samples, report.wakes, report.errors, report.rejected, rssi_, report.seq,
                       uint8_t(report.mode), report.axes};
    head_ = (head_ + 1) % 64;
    if (count_ < 64) ++count_;
    expire();
    if (pending_.command && pending_.token == report.ack) {
      pending_ = {};
      status_ = "Acknowledged";
    }
    if (pending_.command == v4::reading && (!report.supports_meter || !report.axes)) return {};
    return pending_;
  }

  bool canHandle(AsyncWebServerRequest *request) const override {
    char path[AsyncWebServerRequest::URL_BUF_SIZE];
    const auto url = request->url_to(path);
    return (request->method() == HTTP_GET && (url == "/v4" || url == "/v4/log.csv")) ||
           (request->method() == HTTP_POST && (url == "/v4/start" || url == "/v4/stop" || url == "/v4/reading"));
  }

  void handleRequest(AsyncWebServerRequest *request) override {
    char route[AsyncWebServerRequest::URL_BUF_SIZE];
    if (request->url_to(route) == "/v4/log.csv") {
      std::string csv = "age_s,seq,rssi_dbm,mode,axes,samples,wakes,errors,rejected,v4_turns,v3_last_turns,v4_ft3,v3_last_ft3\n";
      {
        std::lock_guard<std::mutex> guard(lock_);
        const auto now = esphome::millis();
        for (unsigned i=0; i<count_; ++i) {
          const auto &e = history_[(head_ + 64 - count_ + i) % 64];
          char line[200];
          snprintf(line,sizeof line,"%u,%u,%d,%u,%u,%u,%u,%u,%u,%.5f,%.5f,%.3f,%.3f\n",
                   unsigned((now-e.at)/1000), e.seq, e.rssi, e.mode, e.axes, unsigned(e.samples),
                   unsigned(e.wakes), unsigned(e.errors), unsigned(e.rejected), double(e.turns), double(e.v3_turns),
                   e.mcf == H2O_I64_NONE ? NAN : e.mcf/1000.0, e.v3_mcf == H2O_I64_NONE ? NAN : e.v3_mcf/1000.0);
          csv += line;
        }
      }
      request->send(200, "text/csv", csv.c_str());
      return;
    }
    if (request->method() == HTTP_POST) {
      char path[AsyncWebServerRequest::URL_BUF_SIZE];
      const auto url = request->url_to(path);
      const bool enable = url == "/v4/start";
      const bool reading = url == "/v4/reading";
      uint64_t mcf = 0;
      if (reading) {
        const auto *param = request->getParam("mcf");
        if (!param || param->value().empty() || param->value().size() > 12 ||
            param->value().find_first_not_of("0123456789") != std::string::npos) {
          request->send(400,"text/plain","Invalid meter reading"); return;
        }
        mcf = strtoull(param->value().c_str(), nullptr, 10);
      }
      {
        std::lock_guard<std::mutex> guard(lock_);
        expire();
        if (reading && (!seen_ || !report_.supports_meter || !report_.axes ||
                        uint32_t(esphome::millis()-received_) >= 300000 || pending_.command)) {
          request->send(409,"text/plain","Wait for a fresh calibrated V4 report and no pending request"); return;
        }
        if (pending_.command == v4::reading) {
          request->send(409,"text/plain","V4 reading pending"); return;
        }
        uint16_t token;
        do { token = uint16_t(esp_random()); } while (!token || token == report_.ack || token == pending_.token);
        pending_ = {token, reading ? v4::reading : enable ? v4::start : v4::stop, mcf};
        requested_ = esphome::millis();
        status_ = reading ? "V4 reading requested" : enable ? "Wi-Fi requested" : "Stop requested";
      }
      request->redirect("/v4");
      return;
    }
    static const char *modes[] = {"Low power", "Sampling", "Connecting", "Wi-Fi online", "Fallback AP", "Wi-Fi failed"};
    static const char *axes[] = {"Learning", "XY", "YZ", "XZ"};
    char details[960];
    bool can_read = false;
    {
      std::lock_guard<std::mutex> guard(lock_);
      expire();
      const auto &report = report_;
      const uint32_t age = (esphome::millis() - received_) / 1000;
      const uint32_t ip = report.ip;
      char die[32] = "Unknown";
      if (seen_ && report.die_x10 != INT16_MIN)
        snprintf(die, sizeof die, "%.1f &deg;C", report.die_x10 / 10.0);
      char temperature[32] = "Unknown";
      if (seen_ && report.temperature_raw != INT16_MIN)
        snprintf(temperature, sizeof temperature, "%.1f &deg;C", double(report.temperature_c()));
      can_read = seen_ && report.supports_meter && report.axes && age < 300 && !pending_.command;
      char total[48] = "Awaiting manual reading";
      if (report.total_mcf != H2O_I64_NONE)
        snprintf(total,sizeof total,"%.3f ft³",report.total_mcf/1000.0);
      snprintf(details, sizeof(details),
               "<p>%s &middot; %s</p><p>%s &middot; last report %us ago &middot; %d dBm</p>"
               "<p>IP %u.%u.%u.%u</p><p>%s &middot; %.4f magnetic turns</p>"
               "<p>Samples %u &middot; rejected %u &middot; gaps %u &middot; wakes %u</p><p>Magnetometer %s &middot; ESP32 die %s</p>"
               "<p>V4 total: %s &middot; %.7f ft³/turn (%s)</p>"
               "<p>Battery %.3f V &middot; calibrations %u &middot; bus errors %u &middot; reading status %d %s</p>",
               !seen_ ? "Waiting for V4" : age > 300 ? "Stale" : "Connected", status_,
               seen_ ? modes[report.mode] : "Unknown", unsigned(age), rssi_,
               unsigned(ip >> 24), unsigned(ip >> 16 & 255), unsigned(ip >> 8 & 255), unsigned(ip & 255),
               axes[report.axes], double(report.turns), unsigned(report.samples), unsigned(report.rejected),
               unsigned(report.gaps), unsigned(report.wakes), temperature, die, total, double(report.factor),
               report.flags & 2 ? "measured" : "initial estimate", report.battery_mv/1000.0,
               unsigned(report.calibrations), unsigned(report.errors), report.reading_status,
               report.flags & 1 ? "Checkpoint error" : "");
    }
    std::string page = R"html(<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
      <title>V4 test sensor</title>
      <style>body{font:16px system-ui;margin:3em auto;max-width:40em;padding:1em}form{display:inline}button{font:inherit;padding:.6em}</style>
      <a href="/">V3 production controls</a><h2>V4 test sensor · LIS2MDL</h2>)html";
    page += details;
    page += R"html(<p><a href="/v4/log.csv">Download last 64 reports with latest V3 values</a></p>)html";
    if (can_read) page += R"html(<form id="baseline"><label>V4 mechanical reading (ft³)
      <input type="number" required step="0.001" min="0" max="999999999.999" id="ft"></label>
      <button>Apply to V4 only</button></form>
      <script>document.getElementById('baseline').onsubmit=async function(e){
        e.preventDefault();
        const r=await fetch('/v4/reading?mcf='+Math.round(document.getElementById('ft').valueAsNumber*1000),{method:'POST',body:''});
        if(r.ok)location.reload();else alert(await r.text());
      }</script>)html";
    else page += "<p>Reading entry requires a fresh V4 report with magnetic lock and no pending command.</p>";
    page += R"html(<script>setInterval(()=>{const f=document.getElementById('ft');if(!f||(!f.value&&document.activeElement!==f))location.reload()},15000)</script><p></p>)html";
    page += R"html(<form method="post" action="/v4/start"><button>Start Wi-Fi OTA</button></form>
      <form method="post" action="/v4/stop"><button>Stop Wi-Fi</button></form>
      <p>Commands wait for a check-in (up to about 2 minutes) and expire after 5 minutes. Wi-Fi lasts 30 minutes.</p>)html";
    request->send(200, "text/html; charset=utf-8", page.c_str());
  }
};

inline V4Base v4_base;
