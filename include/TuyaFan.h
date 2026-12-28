// TuyaFan: talks to a Tuya protocol 3.5 device (your Smart Life fan) over a
// TCP connection you have already opened (your NetworkClient on port 6668).
//
// What it does for you:
//   1. handshake()  - agrees a fresh session key with the fan (3 messages)
//   2. setDp(...)   - sends {"dps":{"<dp>":<value>}} encrypted with that key
//   3. heartbeat()  - a tiny "still here" message so the fan doesn't hang up
//   4. poll()       - reads anything the fan sent back (status updates, acks)
//
// After every NEW client.connect() you must call handshake() again,
// because the session key only lives as long as that one connection.
#pragma once
#include <Arduino.h>
#include <Client.h>

class TuyaFan {
public:
  // localKey: the 16-character "key" from devices.json
  // devId:    the "id" from devices.json (used in heartbeat messages)
  TuyaFan(Client &client, const char *localKey, const char *devId);

  bool handshake(unsigned long timeoutMs = 3000);   // true = session key ready
  bool ready() const { return _ready; }             // handshake done on this connection?
  void reset() { _ready = false; }                  // call when the connection drops

  bool setDp(int dp, int value);                    // e.g. setDp(3, 4)    -> speed 4
  bool setDp(int dp, bool value);                   // e.g. setDp(15, true) -> light on
  bool heartbeat();                                 // send every ~10-15 s
  bool requestStatus();                             // ask the fan for all its DPs

  // Non-blocking: if a whole message from the fan is waiting, decrypt it.
  // Returns true and fills cmd/json when it got one. Call it often in loop().
  bool poll(uint32_t &cmd, String &json);

  // Command numbers you may see in poll():
  static const uint32_t CMD_HEARTBEAT = 9;
  static const uint32_t CMD_STATUS    = 8;    // fan reports its DPs changed
  static const uint32_t CMD_CONTROL   = 13;   // reply to setDp
  static const uint32_t CMD_QUERY     = 16;   // reply to requestStatus

private:
  Client &_client;
  uint8_t _realKey[16];     // the long-term local key
  uint8_t _sessKey[16];     // the key for this connection only
  const char *_devId;
  bool _ready = false;
  uint32_t _seq = 1;

  uint8_t _rx[1024];        // buffer for one incoming message
  size_t _rxLen = 0;

  bool sendFrame(uint32_t cmd, const uint8_t *data, size_t len, const uint8_t *key);
  bool sendJson(uint32_t cmd, const String &json, bool versionHeader);
  // Try to pull one complete frame out of the socket into plain[]:
  // 1 = got one, 0 = not complete yet, -1 = garbage/decrypt failed
  int  readFrame(uint32_t &cmd, uint8_t *plain, size_t &plainLen, const uint8_t *key);
  int  waitFrame(uint32_t &cmd, uint8_t *plain, size_t &plainLen, const uint8_t *key, unsigned long timeoutMs);
};
