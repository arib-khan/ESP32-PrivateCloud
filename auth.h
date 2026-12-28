#pragma once
#include <Arduino.h>

namespace Auth {
void begin();                        // call after Wi-Fi radio is on (for true randomness)
const String &apPassword();          // also serves as the one-time setup code
bool hasPassword();
bool setPassword(const String &pw);
bool checkPassword(const String &pw);
bool lockedOut();
void recordAttempt(bool ok);
String newSession();
bool validSession(const char *token, bool touch = true);
void endSession(const char *token);
void factoryReset();                 // erases credentials, not files
}
