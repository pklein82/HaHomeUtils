/*
 * NiceFlorS.h - Encoder für Nice Flor-S 433.92 MHz Rolling-Code
 *
 * Portiert aus rtl_433 (decoder) durch Umkehrung:
 *   https://github.com/merbanan/rtl_433/blob/master/src/devices/nice_flor_s.c
 *
 * Algorithmus-Quelle: phreakerclub.com/1615
 *
 * Frame-Aufbau (52 bit, 13 nibbles):
 *   S0     : Button-ID (1=AUF, 2=STOP, 4=AB, 8=PROG ...)
 *   S1     : Retransmission-Counter XOR ~S0
 *   S2,S7-12: 28-bit verschlüsselte Seriennummer
 *   S3-S6  : 16-bit verschlüsselter Rolling-Code
 *
 * Modulation: ASK/OOK, PWM
 *   short pulse: ~500 us + ~1000 us gap
 *   long  pulse: ~1000 us + ~500 us gap
 *   sync:        ~1500 us + ~1500 us gap
 *
 * (c) 2026 - eigener Code unter MIT, basiert auf GPL2-rtl_433 Algorithmus
 */

#ifndef NICEFLORS_H
#define NICEFLORS_H

#include <Arduino.h>

// Button-IDs für Nice Flor-S
#define NICE_BTN_UP    1
#define NICE_BTN_STOP  2
#define NICE_BTN_DOWN  4
#define NICE_BTN_PROG  8

// Timing in Mikrosekunden (laut rtl_433 Decoder)
#define NICE_T_SHORT    500
#define NICE_T_LONG    1000
#define NICE_T_SYNC    1500
#define NICE_T_GAP_LONG 1000
#define NICE_T_GAP_SHORT 500

class NiceFlorS {
public:
  /*
   * @param tx_pin    GPIO der zum CC1101 GDO0 geht (Modulations-Eingang)
   * @param serial    28-bit virtuelle Seriennummer deines Senders
   */
  NiceFlorS(uint8_t tx_pin, uint32_t serial);
  
  /*
   * Sendet einen Befehl
   * @param button     Button-ID (NICE_BTN_UP/STOP/DOWN/PROG)
   * @param repeats    Wie oft das Frame wiederholt wird (3-10 typisch)
   * Counter wird automatisch inkrementiert und im NVS gespeichert
   */
  void send(uint8_t button, uint8_t repeats = 4);
  
  /*
   * Sendet einen Befehl mit langem Tastendruck-Simulation
   * Wichtig für die Anlern-Sequenz (z.B. STOP 8 Sekunden lang)
   * @param button     Button-ID
   * @param duration_ms Wie lange "gedrückt" gehalten wird
   */
  void sendLongPress(uint8_t button, uint16_t duration_ms);
  
  /* Aktuellen Rolling-Counter aus NVS laden */
  void loadCounter();
  
  /* Rolling-Counter zurücksetzen (gefährlich - nur für Test!) */
  void resetCounter(uint16_t value = 1);
  
  uint16_t getCounter() { return _counter; }
  uint32_t getSerial()  { return _serial; }
  
private:
  uint8_t  _tx_pin;
  uint32_t _serial;
  uint16_t _counter;
  uint8_t  _retransmission;
  
  /* Speicherung in NVS */
  void saveCounter();
  
  /* Encoder: 28bit serial + 16bit code + button -> 52bit Frame
   * Schreibt 7 Bytes (=52 bit) in encbuff */
  void encode(uint8_t button, uint16_t code, uint32_t serial, uint8_t *encbuff);
  
  /* Inverse zu rtl_433's pl_reverse() - das ist die FloR-S Verschlüsselung */
  void pl_encrypt(uint8_t *p);
  
  /* Sendet die fertigen 52 Bit als ASK/OOK Pulse über tx_pin */
  void transmitBits(uint8_t *encbuff);
  
  /* Helper: XOR Array (wie rtl_433) */
  static void xor_array(uint8_t *p, uint8_t k);
};

#endif
