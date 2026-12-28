#include "TuyaFan.h"
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <time.h>

#ifdef ESP32
  #include <esp_random.h>
  static uint32_t randomWord() { return esp_random(); }   // hardware random numbers
#else
  extern uint32_t randomWord();                            // supplied by the PC test
#endif

// ---------- small helpers ----------

// Write a 32-bit number as 4 bytes, biggest byte first ("big-endian")
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static uint32_t get32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static void randomBytes(uint8_t *out, size_t n) {
  for (size_t i = 0; i < n; i += 4) {
    uint32_t r = randomWord();
    for (size_t j = 0; j < 4 && i + j < n; j++) out[i + j] = r >> (8 * j);
  }
}

// AES-128-GCM: encrypts AND produces a 16-byte "tag" that proves nobody changed it
static bool gcmEncrypt(const uint8_t *key, const uint8_t *iv, const uint8_t *aad, size_t aadLen,
                       const uint8_t *in, size_t len, uint8_t *out, uint8_t *tag) {
  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  bool ok = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 128) == 0 &&
            mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, len, iv, 12, aad, aadLen, in, out, 16, tag) == 0;
  mbedtls_gcm_free(&ctx);
  return ok;
}

static bool gcmDecrypt(const uint8_t *key, const uint8_t *iv, const uint8_t *aad, size_t aadLen,
                       const uint8_t *in, size_t len, const uint8_t *tag, uint8_t *out) {
  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  bool ok = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 128) == 0 &&
            mbedtls_gcm_auth_decrypt(&ctx, len, iv, 12, aad, aadLen, tag, 16, in, out) == 0;  // fails if tag is wrong
  mbedtls_gcm_free(&ctx);
  return ok;
}

// HMAC-SHA256: a 32-byte "signature" of data that only someone with the key can make
static void hmacSha256(const uint8_t *key, size_t keyLen, const uint8_t *data, size_t len, uint8_t *out) {
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, keyLen, data, len, out);
}

// ---------- the class ----------

TuyaFan::TuyaFan(Client &client, const char *localKey, const char *devId)
  : _client(client), _devId(devId) {
  memcpy(_realKey, localKey, 16);
  memcpy(_sessKey, localKey, 16);
}

// One Tuya 3.5 message on the wire:
//   00 00 66 99 | 00 00 | seq(4) | cmd(4) | len(4) | iv(12) | encrypted data | tag(16) | 00 00 99 66
// The 14 header bytes after the prefix are also fed into GCM as "extra authenticated data",
// so the fan can tell if anyone changed the seq/cmd/len.
bool TuyaFan::sendFrame(uint32_t cmd, const uint8_t *data, size_t len, const uint8_t *key) {
  static uint8_t frame[18 + 12 + 512 + 16 + 4];
  if (len > 512) return false;

  uint8_t *hdr = frame;
  put32(hdr, 0x00006699);
  hdr[4] = 0; hdr[5] = 0;
  put32(hdr + 6, _seq++);
  put32(hdr + 10, cmd);
  put32(hdr + 14, 12 + len + 16);

  uint8_t *iv = frame + 18;
  randomBytes(iv, 12);                                  // a new random IV for every message
  uint8_t *ct = iv + 12;
  uint8_t *tag = ct + len;
  if (!gcmEncrypt(key, iv, hdr + 4, 14, data, len, ct, tag)) return false;
  put32(tag + 16, 0x00009966);

  size_t total = 18 + 12 + len + 16 + 4;
  return _client.write(frame, total) == total;
}

int TuyaFan::readFrame(uint32_t &cmd, uint8_t *plain, size_t &plainLen, const uint8_t *key) {
  // Collect bytes into _rx without blocking
  while (_client.available() && _rxLen < sizeof(_rx)) {
    int n = _client.read(_rx + _rxLen, sizeof(_rx) - _rxLen);
    if (n <= 0) break;
    _rxLen += n;
  }
  if (_rxLen < 18) return 0;                            // header not here yet

  if (get32(_rx) != 0x00006699) { _rxLen = 0; return -1; }   // out of sync: throw it away
  uint32_t len = get32(_rx + 14);
  size_t total = 18 + len + 4;
  if (len < 28 || total > sizeof(_rx)) { _rxLen = 0; return -1; }
  if (_rxLen < total) return 0;                         // rest of the message not here yet

  cmd = get32(_rx + 10);
  const uint8_t *iv = _rx + 18;
  size_t ctLen = len - 12 - 16;
  const uint8_t *ct = iv + 12;
  const uint8_t *tag = ct + ctLen;
  bool ok = gcmDecrypt(key, iv, _rx + 4, 14, ct, ctLen, tag, plain);
  plainLen = ok ? ctLen : 0;

  // remove this frame from the buffer, keep anything after it
  memmove(_rx, _rx + total, _rxLen - total);
  _rxLen -= total;
  return ok ? 1 : -1;
}

// Wait (up to timeoutMs) for one frame - only used during the handshake
int TuyaFan::waitFrame(uint32_t &cmd, uint8_t *plain, size_t &plainLen, const uint8_t *key, unsigned long timeoutMs) {
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    int r = readFrame(cmd, plain, plainLen, key);
    if (r != 0) return r;
    delay(5);
  }
  return 0;
}

bool TuyaFan::handshake(unsigned long timeoutMs) {
  _ready = false;
  _rxLen = 0;

  // Step 1: send our random number ("local nonce"), encrypted with the real key
  uint8_t localNonce[16];
  randomBytes(localNonce, 16);
  if (!sendFrame(3, localNonce, 16, _realKey)) return false;

  // Step 2: the fan answers with ITS random number + proof it knows the key
  uint32_t cmd; uint8_t plain[128]; size_t plainLen;
  if (waitFrame(cmd, plain, plainLen, _realKey, timeoutMs) != 1) return false;
  if (cmd != 4 || plainLen < 4 + 48) return false;
  const uint8_t *remoteNonce = plain + 4;               // skip 4-byte return code
  uint8_t check[32];
  hmacSha256(_realKey, 16, localNonce, 16, check);
  if (memcmp(check, plain + 4 + 16, 32) != 0) return false;   // the fan doesn't know our key?!

  // Step 3: prove WE know the key too, by signing the fan's number
  uint8_t proof[32];
  hmacSha256(_realKey, 16, remoteNonce, 16, proof);
  if (!sendFrame(5, proof, 32, _realKey)) return false;

  // Both sides now compute the same session key:
  //   encrypt (localNonce XOR remoteNonce) with the real key, IV = first 12 bytes of localNonce
  uint8_t mixed[16], tag[16];
  for (int i = 0; i < 16; i++) mixed[i] = localNonce[i] ^ remoteNonce[i];
  if (!gcmEncrypt(_realKey, localNonce, nullptr, 0, mixed, 16, _sessKey, tag)) return false;

  _ready = true;
  return true;
}

// Control/query messages carry "3.5" + 12 zero bytes in front of the JSON
bool TuyaFan::sendJson(uint32_t cmd, const String &json, bool versionHeader) {
  if (!_ready) return false;
  static uint8_t buf[512];
  size_t n = 0;
  if (versionHeader) {
    memcpy(buf, "3.5", 3);
    memset(buf + 3, 0, 12);
    n = 15;
  }
  if (n + json.length() > sizeof(buf)) return false;
  memcpy(buf + n, json.c_str(), json.length());
  n += json.length();
  return sendFrame(cmd, buf, n, _sessKey);
}

bool TuyaFan::setDp(int dp, int value) {
  String json = "{\"protocol\":5,\"t\":" + String((unsigned long)time(nullptr)) +
                ",\"data\":{\"dps\":{\"" + String(dp) + "\":" + String(value) + "}}}";
  return sendJson(CMD_CONTROL, json, true);
}

bool TuyaFan::setDp(int dp, bool value) {
  String json = "{\"protocol\":5,\"t\":" + String((unsigned long)time(nullptr)) +
                ",\"data\":{\"dps\":{\"" + String(dp) + "\":" + (value ? "true" : "false") + "}}}";
  return sendJson(CMD_CONTROL, json, true);
}

bool TuyaFan::heartbeat() {
  String json = String("{\"gwId\":\"") + _devId + "\",\"devId\":\"" + _devId + "\"}";
  return sendJson(CMD_HEARTBEAT, json, false);
}

bool TuyaFan::requestStatus() {
  return sendJson(CMD_QUERY, "{}", false);
}

bool TuyaFan::poll(uint32_t &cmd, String &json) {
  if (!_ready) return false;
  static uint8_t plain[1024];
  size_t plainLen;
  int r = readFrame(cmd, plain, plainLen, _sessKey);
  if (r != 1) return false;

  size_t start = 4;                                     // skip 4-byte return code
  if (plainLen >= start + 15 && memcmp(plain + start, "3.5", 3) == 0) start += 15;   // skip "3.5" header
  json = "";
  for (size_t i = start; i < plainLen; i++) json += (char)plain[i];
  return true;
}
