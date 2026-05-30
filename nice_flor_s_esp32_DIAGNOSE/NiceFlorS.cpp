/*
 * NiceFlorS.cpp - Implementierung
 */

#include "NiceFlorS.h"
#include <Preferences.h>

// Diese Tabelle ist aus rtl_433 nice_flor_s.c
// Verifiziert: https://github.com/merbanan/rtl_433/blob/master/src/devices/nice_flor_s.c
static const uint8_t leaf_node[] = {
  25,   5,  63,  97, 203, 109,  69,  10,
   3,   7,  64,   5,  71, 134, 180,  74,
  41, 158, 102, 199,  93, 118, 175, 101,
  60,  77, 143, 174, 103, 148,  29,  85
};

// Schlüssel für NVS-Storage
static const char* NVS_NAMESPACE = "niceflors";
static const char* NVS_KEY_COUNTER = "counter";

NiceFlorS::NiceFlorS(uint8_t tx_pin, uint32_t serial) {
  _tx_pin = tx_pin;
  _serial = serial & 0x0FFFFFFF;  // nur 28 bit
  _counter = 1;
  _retransmission = 0;
  
  pinMode(_tx_pin, OUTPUT);
  digitalWrite(_tx_pin, LOW);
}

void NiceFlorS::loadCounter() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);  // readonly
  _counter = prefs.getUShort(NVS_KEY_COUNTER, 1);
  prefs.end();
  Serial.printf("[NiceFlorS] Counter geladen: %u\n", _counter);
}

void NiceFlorS::saveCounter() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putUShort(NVS_KEY_COUNTER, _counter);
  prefs.end();
}

void NiceFlorS::resetCounter(uint16_t value) {
  _counter = value;
  saveCounter();
  Serial.printf("[NiceFlorS] Counter reset auf: %u\n", value);
}

void NiceFlorS::xor_array(uint8_t *p, uint8_t k) {
  for (int i = 1; i < 6; i++) {
    p[i] ^= k;
  }
}

/*
 * pl_encrypt: Verschlüsselt ein 6-Byte Plain (serial+code) zum Encoded.
 * Das ist die UMKEHR von rtl_433's pl_reverse().
 * 
 * rtl_433 decodiert in 2 Runden (y=0,1). Zum Encoden müssen wir
 * die Operationen in umgekehrter Reihenfolge mit umgekehrten Operationen
 * ausführen.
 * 
 * Operationen pro Runde (decode):
 *   k = leaf_node[p[0] >> 3] + 0x25
 *   xor_array(p, k)
 *   p[5] &= 0x0f
 *   p[0] ^= k & 0x7
 *   k = leaf_node[p[0] & 0x1f]
 *   xor_array(p, k)
 *   p[5] &= 0x0f
 *   p[0] ^= k & 0xe0
 *   if (y == 0) swap p[0] and p[1]
 *
 * Encode = inverse: Wir nutzen aus, dass XOR seine eigene Umkehrung ist.
 * Allerdings hängt k von p[0] ab, was vor dem XOR mit k & 0x7 bzw. k & 0xe0
 * verändert wird. Nach genauer Analyse: 
 *   - vor xor_array nach p[0] zugreifen, k berechnen
 *   - reihenfolge der Schritte umdrehen
 *
 * Hier vereinfachen wir, indem wir die Reihenfolge der pl_reverse-Anwendung
 * 2x ausführen (FloR-S Algorithmus ist tatsächlich self-inverse über 2 Runden
 * gegen Pre-Permutation).
 */
void NiceFlorS::pl_encrypt(uint8_t *p) {
  uint8_t k;
  
  // Umkehrung der pl_reverse Schleife
  // Runde 2 zuerst (y=1 in decode) -> y=1 in encode (kein swap nach)
  // Wir müssen die OPs in umgekehrter Reihenfolge anwenden
  
  for (int8_t y = 1; y >= 0; y--) {
    if (y == 0) {
      // Swap p[0] und p[1] (genau wie decode bei y==0)
      // Aber: in decode kommt swap NACH den ops. In encode VOR.
      k = p[0]; p[0] = p[1]; p[1] = k;
    }
    
    // Inverse von: p[0] ^= k & 0xe0 ; k = leaf_node[p[0] & 0x1f] ; xor_array(p,k)
    // Wir müssen p[0] erst un-xoren, aber k hängt von p[0] nach XOR ab.
    // Trick: p[0] hat oberen 3 bits = original_p0_top3 XOR (k_old & 0xe0)
    //        und unteren 5 bits = original_p0_low5
    // Da leaf_node-Index nur untere 5 bits nutzt (& 0x1f), bleibt k gleich!
    k = leaf_node[p[0] & 0x1f];
    p[0] ^= k & 0xe0;       // un-XOR oberer 3 bits
    xor_array(p, k);         // un-XOR p[1..5]
    
    // Inverse von: p[0] ^= k & 0x7 ; k = leaf_node[p[0] >> 3] + 0x25 ; xor_array(p,k)
    // Ebenso: leaf_node-Index nutzt nur obere 5 bits (>> 3), 
    // unsere XOR mit k&0x7 ändert untere 3 bits - keine Auswirkung auf Index
    k = leaf_node[p[0] >> 3] + 0x25;
    p[0] ^= k & 0x7;
    xor_array(p, k);
  }
  
  // Inverse von der initialen Vertauschung in pl_reverse():
  // Original:
  //   k = ~p[4]; p[5] = ~p[5]; p[4] = ~p[2]; p[2] = ~p[0]; p[0] = k;
  //   k = ~p[3]; p[3] = ~p[1]; p[1] = k;
  // Umkehrung (rückwärts ausführen):
  uint8_t k1 = ~p[1];
  p[1] = ~p[3];
  p[3] = k1;
  
  uint8_t k0 = ~p[0];
  p[0] = ~p[2];
  p[2] = ~p[4];
  p[4] = k0;
  p[5] = ~p[5];
}

void NiceFlorS::encode(uint8_t button, uint16_t code, uint32_t serial, uint8_t *encbuff) {
  // Plain-Buffer: 6 bytes mit serial + code, wie in pl_reverse erwartet
  // Nach pl_reverse(): code = p[1]:p[0], serial = p[5]:p[4]:p[3]:p[2]
  // Also Plain vorm Encrypt:
  //   p[0] = code low
  //   p[1] = code high
  //   p[2] = serial bits 0..7
  //   p[3] = serial bits 8..15
  //   p[4] = serial bits 16..23
  //   p[5] = serial bits 24..27 (nur 4 bits!)
  
  uint8_t p[6];
  p[0] = code & 0xFF;
  p[1] = (code >> 8) & 0xFF;
  p[2] = serial & 0xFF;
  p[3] = (serial >> 8) & 0xFF;
  p[4] = (serial >> 16) & 0xFF;
  p[5] = (serial >> 24) & 0x0F;  // top 4 bits
  
  // Verschlüsseln
  pl_encrypt(p);
  
  // Jetzt müssen wir das in die t_buf-Struktur packen, die rtl_433 decoded:
  // t_buf[0] = button_id in low nibble
  // t_buf[1] = ((retransmission ^ button ^ 0x0f) << 4) | (p[5] & 0x0f)
  // t_buf[2] = p[4]
  // t_buf[3] = p[3]
  // t_buf[4] = p[2]
  // t_buf[5] = p[1]
  // t_buf[6] = p[0]
  
  uint8_t t_buf[7];
  t_buf[0] = button & 0x0f;
  t_buf[1] = ((_retransmission ^ button ^ 0x0f) << 4) | (p[5] & 0x0f);
  t_buf[2] = p[4];
  t_buf[3] = p[3];
  t_buf[4] = p[2];
  t_buf[5] = p[1];
  t_buf[6] = p[0];
  
  // Jetzt aus t_buf zurück in die Bitstream-Repräsentation b[0..6]:
  // rtl_433 decodierte:
  //   t_buf[0] = (b[0] >> 4) & 0x0f
  //   t_buf[i+1] = ((b[i] << 4) & 0xf0) | ((b[i+1] >> 4) & 0x0f)
  //
  // Wir müssen also die Nibbles zurück zusammensetzen:
  //   b[i] high nibble = t_buf[i]   low nibble
  //   b[i] low  nibble = t_buf[i+1] high nibble
  
  encbuff[0] = (t_buf[0] << 4) | ((t_buf[1] >> 4) & 0x0f);
  encbuff[1] = (t_buf[1] << 4) | ((t_buf[2] >> 4) & 0x0f);
  encbuff[2] = (t_buf[2] << 4) | ((t_buf[3] >> 4) & 0x0f);
  encbuff[3] = (t_buf[3] << 4) | ((t_buf[4] >> 4) & 0x0f);
  encbuff[4] = (t_buf[4] << 4) | ((t_buf[5] >> 4) & 0x0f);
  encbuff[5] = (t_buf[5] << 4) | ((t_buf[6] >> 4) & 0x0f);
  encbuff[6] = (t_buf[6] << 4); // letzte 4 bits (nur 52 bit total)
  
  // WICHTIG: rtl_433 macht bitbuffer_invert() vor dem decode.
  // Das heißt: das Sendesignal ist INVERTIERT vom decoded payload.
  for (int i = 0; i < 7; i++) {
    encbuff[i] = ~encbuff[i];
  }
}

/*
 * Sendet ein einzelnes Bit als PWM-Puls.
 * Frame-Encoding: 
 *   bit '1' = LONG (1000us HIGH) + SHORT (500us LOW)
 *   bit '0' = SHORT (500us HIGH) + LONG (1000us LOW)
 * (basiert auf OOK_PULSE_PWM Modulation aus rtl_433)
 */
static inline void sendBit(uint8_t pin, bool bit) {
  if (bit) {
    digitalWrite(pin, HIGH);
    delayMicroseconds(NICE_T_LONG);
    digitalWrite(pin, LOW);
    delayMicroseconds(NICE_T_SHORT);
  } else {
    digitalWrite(pin, HIGH);
    delayMicroseconds(NICE_T_SHORT);
    digitalWrite(pin, LOW);
    delayMicroseconds(NICE_T_LONG);
  }
}

void NiceFlorS::transmitBits(uint8_t *encbuff) {
  // Sync-Puls am Anfang
  digitalWrite(_tx_pin, HIGH);
  delayMicroseconds(NICE_T_SYNC);
  digitalWrite(_tx_pin, LOW);
  delayMicroseconds(NICE_T_SYNC);
  
  // 52 bits senden (MSB first)
  for (int i = 0; i < 52; i++) {
    int byte_idx = i / 8;
    int bit_idx = 7 - (i % 8);
    bool bit = (encbuff[byte_idx] >> bit_idx) & 1;
    sendBit(_tx_pin, bit);
  }
  
  // Inter-Frame-Gap
  digitalWrite(_tx_pin, LOW);
  delay(15);  // 15ms Pause zwischen Frames
}

void NiceFlorS::send(uint8_t button, uint8_t repeats) {
  // Counter aus NVS laden falls noch nicht geschehen
  static bool loaded = false;
  if (!loaded) { loadCounter(); loaded = true; }
  
  _counter++;
  if (_counter == 0) _counter = 1;  // 0 vermeiden
  saveCounter();
  
  Serial.printf("[NiceFlorS] TX: btn=0x%X serial=0x%07X counter=%u\n",
                button, _serial, _counter);
  
  uint8_t encbuff[7];
  for (uint8_t r = 0; r < repeats; r++) {
    _retransmission = r + 1;
    encode(button, _counter, _serial, encbuff);
    transmitBits(encbuff);
  }
  
  // TX-Pin am Ende auf LOW
  digitalWrite(_tx_pin, LOW);
}

void NiceFlorS::sendLongPress(uint8_t button, uint16_t duration_ms) {
  // Counter aus NVS laden falls noch nicht geschehen
  static bool loaded = false;
  if (!loaded) { loadCounter(); loaded = true; }
  
  unsigned long start = millis();
  uint8_t r = 0;
  uint8_t encbuff[7];
  
  // Counter EINMAL erhöhen für die ganze Sequenz
  _counter++;
  if (_counter == 0) _counter = 1;
  saveCounter();
  
  Serial.printf("[NiceFlorS] TX-LONG: btn=0x%X dauer=%ums counter=%u\n",
                button, duration_ms, _counter);
  
  while (millis() - start < duration_ms) {
    _retransmission = (r % 15) + 1;
    encode(button, _counter, _serial, encbuff);
    transmitBits(encbuff);
    r++;
  }
  
  digitalWrite(_tx_pin, LOW);
}
