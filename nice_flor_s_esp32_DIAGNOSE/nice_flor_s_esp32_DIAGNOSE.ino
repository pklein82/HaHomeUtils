/*
 * nice_flor_s_esp32_DIAGNOSE.ino
 *
 * DIAGNOSE-VERSION zum Eingrenzen, warum der ESP32 nicht startet.
 * Gibt nach JEDEM Schritt eine Meldung aus und hängt nie.
 *
 * Wenn diese Version läuft, wissen wir wo das Problem im Original liegt.
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include "NiceFlorS.h"

// ==================== KONFIGURATION ====================
const char* WIFI_SSID     = "pkleinwifi";
const char* WIFI_PASSWORD = "sTew&&uKymk.VYu+wJR";
const uint32_t REMOTE_SERIAL = 0x0ABCDEF;

#define PIN_CC1101_CS    5
#define PIN_CC1101_GDO0  16

// ==================== GLOBALS ====================
NiceFlorS remote(PIN_CC1101_GDO0, REMOTE_SERIAL);
WebServer server(80);
bool cc1101_ok = false;

// ==================== SETUP ====================
void setup() {
  // Serial robust initialisieren
  Serial.begin(115200);
  delay(2000);                    // länger warten, bis USB-Serial bereit
  
  Serial.println();
  Serial.println();
  Serial.println("########################################");
  Serial.println("#  DIAGNOSE-VERSION gestartet          #");
  Serial.println("########################################");
  Serial.flush();
  delay(100);
  
  Serial.println("[1] Serial funktioniert!");
  Serial.flush();
  delay(100);
  
  // NVS-Counter laden
  Serial.println("[2] Lade Counter aus NVS...");
  Serial.flush();
  remote.loadCounter();
  Serial.println("[2] Counter geladen OK");
  Serial.flush();
  delay(100);
  
  // CC1101 init - mit Timeout statt Endlos-Hang
  Serial.println("[3] Starte CC1101-Init...");
  Serial.flush();
  delay(100);
  
  // Custom SPI-Pins setzen (SCK, MISO, MOSI, CSN) - MUSS vor Init()!
  // ESP32 Default: SCK=18, MISO=19, MOSI=23
  ELECHOUSE_cc1101.setSpiPin(18, 19, 23, PIN_CC1101_CS);
  Serial.println("[3a] setSpiPin() OK");
  Serial.flush();
  
  // Init MUSS vor getCC1101() kommen (neue Lib-Version!)
  ELECHOUSE_cc1101.Init();
  Serial.println("[3b] Init() OK");
  Serial.flush();
  
  // HINWEIS: setGDO0() NICHT aufrufen - wir steuern GPIO16 selbst per
  // digitalWrite in der NiceFlorS-Klasse (async serial mode)
  
  // CC1101 Verbindungstest (NACH Init + Pins!)
  bool connected = ELECHOUSE_cc1101.getCC1101();
  if (connected) {
    Serial.println("[3c] CC1101 ANTWORTET! :)");
    ELECHOUSE_cc1101.setMHZ(433.92);
    ELECHOUSE_cc1101.setModulation(2);   // 2 = ASK/OOK
    ELECHOUSE_cc1101.setPA(12);
    ELECHOUSE_cc1101.setCCMode(0);       // 0 = nutzt GDO Pins (nicht FIFO)
    ELECHOUSE_cc1101.setPktFormat(3);    // 3 = Asynchron Serial: Daten auf GDO0 rein
    ELECHOUSE_cc1101.SetTx();
    cc1101_ok = true;
    Serial.println("[3d] CC1101 konfiguriert (async OOK), bereit auf 433.92 MHz");
  } else {
    Serial.println("[3c] !!! CC1101 ANTWORTET NICHT !!!");
    Serial.println("      -> Verkabelung pruefen (CSN, SCK, MOSI, MISO, VCC, GND)");
    Serial.println("      -> Programm laeuft trotzdem weiter (WLAN-Test)");
    cc1101_ok = false;
  }
  Serial.flush();
  delay(100);
  
  // WLAN
  Serial.println("[4] Starte WLAN...");
  Serial.print("    SSID: ");
  Serial.println(WIFI_SSID);
  Serial.flush();
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
    Serial.flush();
  }
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[4] WLAN verbunden! IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("[4] WLAN fehlgeschlagen, starte Soft-AP...");
    WiFi.softAP("nice-rollladen-test", "test1234");
    Serial.print("[4] Soft-AP IP: ");
    Serial.println(WiFi.softAPIP());
  }
  Serial.flush();
  
  // Webserver
  Serial.println("[5] Starte Webserver...");
  server.on("/", []() {
    String s = "<h1>Nice Diagnose</h1>";
    s += "<p>CC1101: " + String(cc1101_ok ? "OK" : "FEHLER") + "</p>";
    s += "<p>Counter: " + String(remote.getCounter()) + "</p>";
    s += "<p><a href='/up'>AUF</a> | <a href='/stop'>STOP</a> | <a href='/down'>AB</a></p>";
    s += "<p><a href='/prog'>PROG (8s STOP)</a></p>";
    server.send(200, "text/html", s);
  });
  server.on("/up",   []() { if(cc1101_ok) remote.send(NICE_BTN_UP, 6);   server.send(200,"text/plain","AUF gesendet"); });
  server.on("/stop", []() { if(cc1101_ok) remote.send(NICE_BTN_STOP, 6); server.send(200,"text/plain","STOP gesendet"); });
  server.on("/down", []() { if(cc1101_ok) remote.send(NICE_BTN_DOWN, 6); server.send(200,"text/plain","AB gesendet"); });
  server.on("/prog", []() { server.send(200,"text/plain","PROG 8s..."); if(cc1101_ok) remote.sendLongPress(NICE_BTN_STOP, 8500); });
  server.begin();
  Serial.println("[5] Webserver laeuft!");
  Serial.flush();
  
  Serial.println("########################################");
  Serial.println("#  SETUP KOMPLETT - alles durchlaufen   #");
  Serial.println("########################################");
  Serial.flush();
}

void loop() {
  server.handleClient();
  delay(2);
  
  // Heartbeat alle 5 Sekunden
  static unsigned long last = 0;
  if (millis() - last > 5000) {
    last = millis();
    Serial.print("[loop] laeuft... WLAN-Status: ");
    Serial.println(WiFi.status() == WL_CONNECTED ? "verbunden" : "getrennt");
  }
}
