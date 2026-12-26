#pragma once
// Pure C++ so it can be tested on a PC.
#include <string>
#include <cctype>
#include <cstring>

constexpr size_t MAX_PATH_BYTES = 150;
constexpr size_t MAX_NAME_BYTES = 58;  // leaves room for ".part" in LittleFS

inline bool validUtf8(const std::string &s) {
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i];
    int n = c < 0x80 ? 0 : (c >= 0xC2 && c <= 0xDF) ? 1 : (c >= 0xE0 && c <= 0xEF) ? 2
            : (c >= 0xF0 && c <= 0xF4) ? 3 : -1;
    if (n < 0 || i + n >= s.size()) return false;
    for (int k = 1; k <= n; k++)
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
    i += n + 1;
  }
  return true;
}

inline bool validName(const std::string &n) {
  if (n.empty() || n.size() > MAX_NAME_BYTES || n == "." || n == "..") return false;
  if (n.front() == ' ' || n.back() == ' ' || n.back() == '.') return false;
  for (unsigned char c : n)
    if (c < 0x20 || c == 0x7F || strchr("/\\:*?\"<>|", c)) return false;
  if (n.size() >= 5) {  // ".part" is reserved for unfinished uploads
    std::string e = n.substr(n.size() - 5);
    for (char &c : e) c = tolower(static_cast<unsigned char>(c));
    if (e == ".part") return false;
  }
  return validUtf8(n);
}

// "/" or "/a/b". Anything else is rejected rather than "cleaned up".
inline bool validPath(const std::string &p) {
  if (p == "/") return true;
  if (p.empty() || p[0] != '/' || p.size() > MAX_PATH_BYTES) return false;
  size_t start = 1;
  while (true) {
    size_t slash = p.find('/', start);
    if (!validName(p.substr(start, slash == std::string::npos ? std::string::npos : slash - start)))
      return false;
    if (slash == std::string::npos) return true;
    start = slash + 1;
  }
}

inline int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c |= 0x20;
  return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

inline bool urlDecode(const char *in, std::string &out) {
  out.clear();
  for (; *in; in++) {
    if (*in == '+') out += ' ';
    else if (*in != '%') out += *in;
    else {
      int h = hexVal(in[1]);
      int l = h < 0 ? -1 : hexVal(in[2]);
      if (l < 0 || (h == 0 && l == 0)) return false;
      out += static_cast<char>(h * 16 + l);
      in += 2;
    }
  }
  return true;
}
