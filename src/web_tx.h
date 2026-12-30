#pragma once
// TX node web layer: WiFi access point + the page from LittleFS + a websocket on the SAME port.
// The unmodified index.html connects to ws://<host>:<page port> and alternates between the paths "/" and "/ws" on each
// failed attempt, so both are served (a plain GET of "/" still returns the page).
// All page commands are only queued here (from the network task); the main loop drains them, so the shadow state and the
// command sender never need a lock.
#include <Arduino.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <DNSServer.h>
#include "ab_web.h"
#include "config.h"
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef TX_AP_SSID
#define TX_AP_SSID "AB-Sender"
#endif
#ifndef TX_AP_PASS
#define TX_AP_PASS "change-me-please"     // set your own in secrets.h (min. 8 characters)
#endif

namespace web {

static AsyncWebServer server(80);
static AsyncWebSocket wsPath("/ws");
static AsyncWebSocket wsRoot("/");
static ab::Shadow shadow;
static QueueHandle_t inbox = nullptr;
static bool apOn = false, fsOk = false, serverStarted = false, captive = false;
static DNSServer dns;
static bool dnsOn = false;
static const IPAddress AP_IP(192, 168, 5, 1);
static uint32_t lastPushMs = 0, lastCleanMs = 0;

static void onWsEvent(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data, size_t len) {
  if (type == WS_EVT_CONNECT) { Serial.printf("[WEB] page connected (client %u)\n", client->id()); return; }
  if (type == WS_EVT_DISCONNECT) { Serial.printf("[WEB] page disconnected (client %u)\n", client->id()); return; }
  if (type != WS_EVT_DATA) return;
  AwsFrameInfo* info = (AwsFrameInfo*)arg;
  if (!info->final || info->index != 0 || info->len != len || info->opcode != WS_TEXT || len > 255) {   // small single-frame text only
    Serial.printf("[WEB] ignored page frame (final=%d index=%u len=%u/%u opcode=%d)\n", info->final, (unsigned)info->index, (unsigned)len, (unsigned)info->len, info->opcode);
    return;
  }
  ab::WebCmd cmds[6];
  size_t n = ab::parseWebCommands((const char*)data, len, cmds, 6);
  for (size_t i = 0; i < n; i++) {
    cmds[i].client = client->id();
    if (inbox) xQueueSend(inbox, &cmds[i], 0);          // full queue: drop (the page repeats what matters)
  }
}

static void startDns() {                                // setup mode: every name resolves to us, so a phone's connectivity check opens the page by itself
  if (dnsOn) return;
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dnsOn = dns.start(53, "*", AP_IP);
}
static void stopDns() { if (dnsOn) { dns.stop(); dnsOn = false; } }
static void apStart() {
  IPAddress ip = AP_IP, mask(255, 255, 255, 0);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(ip, ip, mask);
  WiFi.softAP(TX_AP_SSID, TX_AP_PASS, 6, 0, 2);         // channel 6, visible, at most 2 clients
  WiFi.setSleep(false);
  apOn = true;
  // The TCP/IP stack only exists once WiFi has been started, so the server may only begin now (calling server.begin()
  // earlier hits assert 'tcpip_api_call ... Invalid mbox' and boot-loops). It then keeps running across AP on/off.
  if (!serverStarted) { server.begin(); serverStarted = true; }
  Serial.printf("[WEB] access point '%s' up, page at http://%s/\n", TX_AP_SSID, ip.toString().c_str());
  if (captive) startDns();
}
static void apStop() {
  stopDns();
  wsPath.closeAll(); wsRoot.closeAll();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  apOn = false;
  Serial.println("[WEB] access point off");
}
static void apToggle() { if (captive) return; if (apOn) apStop(); else apStart(); }   // setup mode: the access point stays on
static void setCaptive(bool on) { captive = on; if (on && apOn) startDns(); if (!on) stopDns(); }

static void begin() {
  inbox = xQueueCreate(8, sizeof(ab::WebCmd));
  fsOk = LittleFS.begin(false);                          // never format on a failed mount: that would erase the uploaded page
  if (!fsOk) Serial.println("[WEB] LittleFS mount failed: upload the page with 'pio run -e TX -t uploadfs'");
  else if (!LittleFS.exists("/index.html.gz") && !LittleFS.exists("/index.html")) Serial.println("[WEB] no page in LittleFS: run tools/pack_page.py, then 'pio run -e TX -t uploadfs'");
  wsPath.onEvent(onWsEvent);
  wsRoot.onEvent(onWsEvent);
  server.addHandler(&wsPath);
  server.addHandler(&wsRoot);                           // must come before serveStatic so websocket upgrades on "/" match first
  if (fsOk) server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html").setCacheControl("no-cache");
  server.onNotFound([](AsyncWebServerRequest* r) {
    if (captive) r->redirect(String("http://") + AP_IP.toString() + "/");     // captive portal: unknown names and check pages go to our page
    else r->send(404, "text/plain", "not found");
  });
#if AB_AP_ALWAYS_ON
  apStart();
#else
  Serial.println("[WEB] access point is off by default (AB_AP_ALWAYS_ON=0): press 'w' to switch it on");
#endif
}

static void onStatus(const ab::Status& s) { shadow.onStatus(s); }
static void onNoData(bool abUp, bool abWifi) { shadow.onNoData(abUp, abWifi); }
static void setRadio(const ab::RadioInfo& r) { shadow.setRadio(r); }
static void setLink(const ab::LinkInfo& l) { shadow.setLink(l); }
static void onConfig(const ab::Config& c) { shadow.onConfig(c); }
static void onSettings(const ab::Settings& st) { shadow.setSettings(st); }
static void setSetupMode(bool on) { shadow.setSetupMode(on); }
static void setRadioCfg(uint8_t state, uint8_t why) { shadow.setRadioCfg(state, why); }
static void cmdFeedback(uint8_t kind, uint8_t state, int16_t value) { shadow.setCmd(kind, state, value); }
static bool haveStatus() { return shadow.haveStatus(); }
static bool haveConfig() { return shadow.haveConfig(); }
static bool haveAll() { return shadow.haveStatus() && shadow.haveConfig(); }
static bool apActive() { return apOn; }
static size_t clients() { return wsPath.count() + wsRoot.count(); }

// Main loop: returns true and fills `out` while page commands are waiting.
static bool next(ab::WebCmd& out) { return inbox && xQueueReceive(inbox, &out, 0) == pdTRUE; }

static void sendText(uint32_t client, const char* buf, size_t n) {   // one reply to the asking client only
  if (wsPath.hasClient(client)) wsPath.text(client, buf, n);
  else if (wsRoot.hasClient(client)) wsRoot.text(client, buf, n);
}

static void sendFull(uint32_t client) {                 // answer Refresh locally, to the asking client only
  char buf[1024];
  size_t n = shadow.fullJson(buf, sizeof buf);
  if (!n) return;                                       // nothing received over LoRa yet: the page keeps showing "waiting"
  if (wsPath.hasClient(client)) wsPath.text(client, buf, n);
  else if (wsRoot.hasClient(client)) wsRoot.text(client, buf, n);
}

// Main loop: push what changed to every connected page (a few times a second at most).
static void loop(uint32_t now) {
  if (dnsOn) dns.processNextRequest();
  if (now - lastCleanMs >= 1000) { lastCleanMs = now; wsPath.cleanupClients(); wsRoot.cleanupClients(); }
  if (now - lastPushMs < 250) return;
  lastPushMs = now;
  char buf[1024];
  size_t n = shadow.diffJson(buf, sizeof buf);
  if (n && clients()) { wsPath.textAll(buf, n); wsRoot.textAll(buf, n); }
}

}  // namespace web
