#include "auth.h"
#include "config.h"
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/pkcs5.h>

namespace {
Preferences prefs;
String apPw;
struct Session { char token[33]; uint32_t seen; };
Session sessions[4];
int failures = 0;
uint32_t lockedAt = 0;

bool derive(const String &pw, const uint8_t *salt, uint8_t *out) {
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
             reinterpret_cast<const unsigned char *>(pw.c_str()), pw.length(),
             salt, 16, PBKDF2_ROUNDS, 32, out) == 0;
}
bool sameBytes(const uint8_t *a, const uint8_t *b, size_t n) {  // constant time
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}
}  // namespace

namespace Auth {
void begin() {
  prefs.begin("cloudauth", false);
  apPw = prefs.getString("appw", "");
  if (apPw.length() < 8) {
    const char *abc = "abcdefghjkmnpqrstuvwxyz23456789";
    apPw = "";
    for (int i = 0; i < 12; i++) apPw += abc[esp_random() % 31];
    prefs.putString("appw", apPw);
  }
}
const String &apPassword() { return apPw; }
bool hasPassword() { return prefs.getBytesLength("cred") == 48; }

bool setPassword(const String &pw) {
  uint8_t cred[48];  // 16 salt + 32 hash
  esp_fill_random(cred, 16);
  if (!derive(pw, cred, cred + 16)) return false;
  return prefs.putBytes("cred", cred, 48) == 48;
}
bool checkPassword(const String &pw) {
  uint8_t cred[48], hash[32];
  if (prefs.getBytes("cred", cred, 48) != 48 || !derive(pw, cred, hash)) return false;
  return sameBytes(hash, cred + 16, 32);
}

bool lockedOut() {
  if (failures < 5) return false;
  if (millis() - lockedAt > 60000) { failures = 0; return false; }
  return true;
}
void recordAttempt(bool ok) {
  if (ok) failures = 0;
  else if (++failures >= 5) lockedAt = millis();
}

String newSession() {
  Session *s = &sessions[0];
  for (auto &c : sessions) {
    if (!c.token[0]) { s = &c; break; }
    if (millis() - c.seen > millis() - s->seen) s = &c;  // replace the stalest
  }
  uint8_t raw[16];
  esp_fill_random(raw, sizeof raw);
  for (int i = 0; i < 16; i++) sprintf(s->token + i * 2, "%02x", raw[i]);
  s->seen = millis();
  return String(s->token);
}
bool validSession(const char *t, bool touch) {
  if (strlen(t) != 32) return false;
  for (auto &s : sessions) {
    if (!s.token[0] || !sameBytes((const uint8_t *)t, (const uint8_t *)s.token, 32)) continue;
    if (millis() - s.seen > SESSION_IDLE_MS) { s.token[0] = 0; return false; }
    if (touch) s.seen = millis();
    return true;
  }
  return false;
}
void endSession(const char *t) {
  for (auto &s : sessions)
    if (!strcmp(s.token, t)) s.token[0] = 0;
}
void factoryReset() {
  prefs.clear();
  Preferences w;
  w.begin("cloudwifi", false);
  w.clear();
}
}  // namespace Auth
