#include <Arduino.h>
// Display test: 5161AS single-digit 7-segment (common cathode).
// Counts 0,1,2,...,6 then shows "A", one per second, forever.
 
// Which ESP32 pin drives each segment:      a   b   c   d   e   f   g
const int SEG_PINS[7] =                    {18, 5, 17, 22, 23, 19, 21};   // a b c d e f g
const int DP_PIN = 16;                     // the little dot
 
// Which segments to light for each symbol (1 = on).
//                       a  b  c  d  e  f  g
const byte DIGITS[8][7] = {
                        {1, 1, 1, 1, 1, 1, 0},   // 0
                        {0, 1, 1, 0, 0, 0, 0},   // 1
                        {1, 1, 0, 1, 1, 0, 1},   // 2
                        {1, 1, 1, 1, 0, 0, 1},   // 3
                        {0, 1, 1, 0, 0, 1, 1},   // 4
                        {1, 0, 1, 1, 0, 1, 1},   // 5
                        {1, 0, 1, 1, 1, 1, 1},   // 6
                        {1, 1, 1, 0, 1, 1, 1},   // 7 -> shown as "A" (air-con)
};
 
void showDigit(int n) {
  for (int i = 0; i < 7; i++) {
    digitalWrite(SEG_PINS[i], DIGITS[n][i] ? HIGH : LOW);  // common cathode: HIGH = segment on
  }
}
 
void setup() {
  for (int i = 0; i < 7; i++) pinMode(SEG_PINS[i], OUTPUT);
  pinMode(DP_PIN, OUTPUT);
  digitalWrite(DP_PIN, LOW);   // dot off
}
 
void loop() {
  for (int n = 0; n <= 7; n++) {
    showDigit(n);
    delay(1000);
  }
}
 