#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <SPI.h>
#include <RadioLib.h>
#include <Wire.h>
#include <U8g2lib.h>

// Wireless Stick V1: SX1276 and 64x32 OLED. Match frequency to both radios.
constexpr float FREQUENCY_MHZ = 915.0;
SX1276 radio = new Module(18, 26, 14, 35);
U8G2_SSD1306_64X32_1F_F_HW_I2C oled(U8G2_R0, 16);
WebServer server(80);
Preferences settings;
String ssid, password, serialLine;
bool wifiWasConnected = false;
uint32_t lastWifiAttempt = 0;
volatile bool received = false;
bool radioOK = false, haveValue = false;
float value = 0;
uint32_t lastReading = 0, lastScreen = 0;
void IRAM_ATTR onRadio() { received = true; }
const char page[] PROGMEM = R"HTML(<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><title>LoRa sensor</title><style>body{font:17px system-ui;background:#101b25;color:#eff7fa;margin:0;padding:32px}main{max-width:520px;margin:auto}section{background:#203341;border-radius:12px;padding:18px;margin:12px 0}.dot{display:inline-block;width:12px;height:12px;border-radius:50%;background:#f16c6c;margin-right:9px}.ok{background:#61dc99}.value{font-size:2.5rem;font-weight:700}small{color:#afc5cf}</style></head><body><main><h1>LoRa sensor</h1><section><span id="browser" class="dot"></span>Browser to base: <strong id="browserText">Connecting</strong></section><section><span id="sensor" class="dot"></span>Sensor to base: <strong id="sensorText">Unknown</strong></section><section><small>Sensor value</small><div class="value" id="value">—</div><small id="age">Waiting for sensor</small></section></main><script>
let lastAck=0;async function heartbeat(){const c=new AbortController(),t=setTimeout(()=>c.abort(),1800);try{const r=await fetch('/status?'+Date.now(),{cache:'no-store',signal:c.signal});if(!r.ok)throw Error();const s=await r.json();lastAck=Date.now();document.getElementById('sensor').className='dot'+(s.connected?' ok':'');document.getElementById('sensorText').textContent=s.connected?'Connected':'Disconnected';document.getElementById('value').textContent=s.valid?s.value.toFixed(3):'—';document.getElementById('age').textContent=s.valid?(s.connected?'Live reading':'Last reading, '+Math.round(s.age_ms/1000)+' seconds old'):'Waiting for sensor';}catch(e){}finally{clearTimeout(t)}}function refresh(){let live=Date.now()-lastAck<4000;document.getElementById('browser').className='dot'+(live?' ok':'');document.getElementById('browserText').textContent=live?'Connected':'Disconnected';if(!live){document.getElementById('sensor').className='dot';document.getElementById('sensorText').textContent='Unknown';document.getElementById('age').textContent='Base unavailable';}}setInterval(heartbeat,1000);setInterval(refresh,250);heartbeat();refresh();</script></body></html>)HTML";
void serialConfig() {
 while (Serial.available()) { char c=Serial.read(); if(c=='\n') { serialLine.trim(); if(serialLine.startsWith("SSID=")){ssid=serialLine.substring(5);settings.putString("ssid",ssid);Serial.println("SSID saved");} else if(serialLine.startsWith("PASS=")){password=serialLine.substring(5);settings.putString("pass",password);Serial.println("Password saved");} else if(serialLine=="CONNECT" && ssid.length()){WiFi.disconnect();WiFi.begin(ssid.c_str(),password.c_str());lastWifiAttempt=millis();Serial.println("WiFi connecting");} serialLine="";} else if(c!='\r' && serialLine.length()<160) serialLine+=c; }
}
void setup() {
 Serial.begin(115200); pinMode(21, OUTPUT); digitalWrite(21, LOW); delay(50);
 Wire.begin(4,15); oled.begin(); oled.setFont(u8g2_font_5x7_tf);
 settings.begin("network",false); ssid=settings.getString("ssid", ""); password=settings.getString("pass", ""); WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true); WiFi.setSleep(false); if(ssid.length()) WiFi.begin(ssid.c_str(),password.c_str());
 server.on("/", []{ server.send_P(200,"text/html; charset=utf-8",page); });
 server.on("/status", []{ bool live=haveValue && uint32_t(millis()-lastReading)<6000; String j="{\"connected\":"+String(live?"true":"false")+",\"valid\":"+String(haveValue?"true":"false")+",\"value\":"+(haveValue?String(value,3):String("null"))+",\"age_ms\":"+String(haveValue?millis()-lastReading:0)+"}"; server.sendHeader("Cache-Control","no-store"); server.send(200,"application/json",j); }); server.begin();
 SPI.begin(5,19,27,18); int state=radio.begin(FREQUENCY_MHZ,125.0,7,5,0x12,2,8); Serial.printf("Radio init: %d\n",state); radioOK=state==RADIOLIB_ERR_NONE; if(radioOK){radio.setDio0Action(onRadio, RISING);radio.startReceive();} Serial.println("Configure Wi-Fi over serial using SSID=, PASS=, CONNECT");
}
void loop(){serialConfig();server.handleClient(); bool wifiConnected=WiFi.status()==WL_CONNECTED; if(wifiConnected!=wifiWasConnected){wifiWasConnected=wifiConnected;if(wifiConnected) Serial.printf("WIFI IP=%s\n",WiFi.localIP().toString().c_str());else Serial.println("WIFI disconnected");} if(!wifiConnected && ssid.length() && uint32_t(millis()-lastWifiAttempt)>20000){lastWifiAttempt=millis();WiFi.reconnect();} if(received && radioOK){received=false; String msg; int st=radio.readData(msg); unsigned long seq; float v; char extra; if(st==RADIOLIB_ERR_NONE && sscanf(msg.c_str(),"R,%lu,%f%c",&seq,&v,&extra)==2 && isfinite(v) && v>=0 && v<=1){value=v;haveValue=true;lastReading=millis();String ack="A,"+String(seq);delay(50);radio.transmit(ack);Serial.printf("READ %lu %.3f\n",seq,v);} radio.startReceive();} if(millis()-lastScreen>=500){lastScreen=millis(); bool live=haveValue && uint32_t(millis()-lastReading)<6000;oled.clearBuffer();oled.drawStr(0,7,"BASE / LoRa");oled.setCursor(0,15);oled.print(!radioOK?"Radio error":live?"Sensor: OK":"Sensor: --");oled.setCursor(0,23);oled.print("Value: ");if(haveValue)oled.print(value,3);else oled.print("--");oled.setFont(u8g2_font_4x6_tf);oled.setCursor(0,31);oled.print(wifiConnected?WiFi.localIP().toString():String("WiFi connecting"));oled.setFont(u8g2_font_5x7_tf);oled.sendBuffer();}}
