#include "web.h"
#include "auth.h"
#include "config.h"
#include "net.h"
#include "paths.h"
#include "storage.h"
#include "web_assets.h"
#include <WiFi.h>
#include <dirent.h>
#include <esp_flash.h>
#include <esp_http_server.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// The HTTP server runs one task, so these handlers never run concurrently
// and can share one I/O buffer.
namespace {
char ioBuf[IO_BUF];

String jsonStr(const char *s) {
  String o = "\"";
  for (; *s; s++) {
    unsigned char c = *s;
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c < 0x20) { char u[7]; snprintf(u, sizeof u, "\\u%04x", c); o += u; }
    else o += (char)c;
  }
  return o + "\"";
}
String num(uint64_t v) { char b[24]; snprintf(b, sizeof b, "%llu", (unsigned long long)v); return b; }

esp_err_t reply(httpd_req_t *r, const String &json, const char *status = "200 OK") {
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
  return httpd_resp_send(r, json.c_str(), json.length());
}
esp_err_t ok(httpd_req_t *r) { return reply(r, "{\"ok\":true}"); }
esp_err_t fail(httpd_req_t *r, const char *status, const char *msg) {
  return reply(r, "{\"error\":" + jsonStr(msg) + "}", status);
}

// ---------- request parsing ----------
bool sessionToken(httpd_req_t *r, char (&t)[40]) {
  size_t n = sizeof t;
  return httpd_req_get_cookie_val(r, "sid", t, &n) == ESP_OK;
}
bool authed(httpd_req_t *r) {
  char t[40];
  return sessionToken(r, t) && Auth::validSession(t);
}
// A custom header cannot be sent cross-site without CORS, which we never grant.
bool ownPage(httpd_req_t *r) { return httpd_req_get_hdr_value_len(r, "X-NAS") > 0; }

bool param(const char *encoded, const char *key, String &out) {
  static char raw[512];
  std::string dec;
  out = "";
  if (httpd_query_key_value(encoded, key, raw, sizeof raw) != ESP_OK || !urlDecode(raw, dec)) return false;
  out = dec.c_str();
  return true;
}
bool query(httpd_req_t *r, const char *key, String &out) {
  static char q[CONFIG_HTTPD_MAX_URI_LEN + 1];
  return httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && param(q, key, out);
}
bool readForm(httpd_req_t *r, char *body, size_t cap) {
  if (r->content_len >= cap) return false;
  size_t got = 0;
  int timeouts = 0;
  while (got < r->content_len) {
    int n = httpd_req_recv(r, body + got, r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
    if (n <= 0) return false;
    got += n;
  }
  body[got] = 0;
  return true;
}

// ---------- filesystem ----------
String full(const String &p) { return String(storage().root()) + (p == "/" ? "" : p); }
bool isDir(const String &p) {
  if (p == "/") return true;
  struct stat st;
  return stat(full(p).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool exists(const String &p) {
  struct stat st;
  return p == "/" || stat(full(p).c_str(), &st) == 0;
}
String parentOf(const String &p) {
  int i = p.lastIndexOf('/');
  return i <= 0 ? String("/") : p.substring(0, i);
}
bool goodPath(const String &p) { return validPath(p.c_str()); }

// Returns the first real entry of a directory, or "" if empty.
bool firstEntry(const String &dir, String &name) {
  DIR *d = opendir(dir.c_str());
  if (!d) return false;
  name = "";
  while (dirent *e = readdir(d)) {
    if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { name = e->d_name; break; }
  }
  closedir(d);
  return true;
}
// Iterative, so deep folder trees cannot overflow the stack.
bool removeTree(const String &target) {
  struct stat st;
  if (stat(target.c_str(), &st)) return false;
  if (!S_ISDIR(st.st_mode)) return unlink(target.c_str()) == 0;
  String cur = target, name;
  while (true) {
    if (!firstEntry(cur, name)) return false;
    if (name.length()) {
      String child = cur + "/" + name;
      if (stat(child.c_str(), &st)) return false;
      if (S_ISDIR(st.st_mode)) cur = child;
      else if (unlink(child.c_str())) return false;
    } else {
      if (rmdir(cur.c_str())) return false;
      if (cur == target) return true;
      cur = cur.substring(0, cur.lastIndexOf('/'));
    }
    delay(1);
  }
}

const char *mimeFor(const String &p, bool &inlineOk) {
  static const struct { const char *ext, *mime; } types[] = {
      {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".png", "image/png"},
      {".gif", "image/gif"}, {".webp", "image/webp"}, {".pdf", "application/pdf"},
      {".txt", "text/plain; charset=utf-8"}, {".mp3", "audio/mpeg"}, {".mp4", "video/mp4"}};
  String l = p;
  l.toLowerCase();
  for (auto &t : types)
    if (l.endsWith(t.ext)) { inlineOk = true; return t.mime; }
  inlineOk = false;  // HTML, SVG etc. must never run from this origin
  return "application/octet-stream";
}

// ---------- handlers ----------
esp_err_t hAsset(httpd_req_t *r) {
  const Asset *a = static_cast<const Asset *>(r->user_ctx);
  httpd_resp_set_type(r, a->mime);
  httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(r, "Content-Security-Policy", "default-src 'self'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'");
  return httpd_resp_send(r, reinterpret_cast<const char *>(a->data), a->len);
}

esp_err_t hState(httpd_req_t *r) {
  return reply(r, String("{\"setup\":") + (Auth::hasPassword() ? "false" : "true") +
                      ",\"auth\":" + (authed(r) ? "true" : "false") + "}");
}

esp_err_t startSession(httpd_req_t *r) {
  static char cookie[100];  // must outlive the send
  snprintf(cookie, sizeof cookie, "sid=%s; HttpOnly; SameSite=Strict; Path=/", Auth::newSession().c_str());
  httpd_resp_set_hdr(r, "Set-Cookie", cookie);
  return ok(r);
}

bool wifiValid(const String &s, const String &p) {
  return s.length() >= 1 && s.length() <= 32 && (p.length() == 0 || (p.length() >= 8 && p.length() <= 63));
}

esp_err_t hSetup(httpd_req_t *r) {
  char body[768];
  String code, pw, ssid, wpass;
  if (!ownPage(r) || Auth::hasPassword()) return fail(r, "403 Forbidden", "Setup is not available");
  if (Auth::lockedOut()) return fail(r, "429 Too Many Requests", "Too many attempts. Wait one minute");
  if (!readForm(r, body, sizeof body)) return fail(r, "400 Bad Request", "Bad request");
  param(body, "code", code);
  param(body, "password", pw);
  param(body, "ssid", ssid);
  param(body, "wpass", wpass);
  bool good = code == Auth::apPassword();
  Auth::recordAttempt(good);
  if (!good) return fail(r, "403 Forbidden", "Wrong setup code (see the serial monitor)");
  if (pw.length() < 8 || pw.length() > 64) return fail(r, "400 Bad Request", "Password must be 8 to 64 characters");
  if (ssid.length() && !wifiValid(ssid, wpass)) return fail(r, "400 Bad Request", "Check the Wi-Fi name and password");
  if (!Auth::setPassword(pw)) return fail(r, "500 Internal Server Error", "Could not save the password");
  if (ssid.length()) Net::saveCredentials(ssid, wpass);
  return startSession(r);
}

esp_err_t hLogin(httpd_req_t *r) {
  char body[512];
  String pw;
  if (!ownPage(r)) return fail(r, "403 Forbidden", "Forbidden");
  if (Auth::lockedOut()) return fail(r, "429 Too Many Requests", "Too many attempts. Wait one minute");
  if (!readForm(r, body, sizeof body) || !param(body, "password", pw))
    return fail(r, "400 Bad Request", "Enter a password");
  bool good = Auth::checkPassword(pw);
  Auth::recordAttempt(good);
  return good ? startSession(r) : fail(r, "401 Unauthorized", "Wrong password");
}

// Every handler below this line goes through these guards.
#define NEED_AUTH() if (!authed(r)) return fail(r, "401 Unauthorized", "Sign in again")
#define NEED_WRITE() NEED_AUTH(); if (!ownPage(r)) return fail(r, "403 Forbidden", "Forbidden")
#define NEED_FS() \
  std::unique_lock<std::recursive_mutex> fileGuard(storage().io, std::try_to_lock); \
  if (!fileGuard || !storage().mounted()) return fail(r, "503 Service Unavailable", storage().problem())

bool sameDrive(httpd_req_t *r) {
  String gen;
  return !query(r, "generation", gen) || gen == String(storage().generation.load());
}

esp_err_t hLogout(httpd_req_t *r) {
  NEED_WRITE();
  char t[40];
  if (sessionToken(r, t)) Auth::endSession(t);
  return ok(r);
}

// Background media checks must not keep an idle admin session alive or
// trigger FAT free-space scans. Only read the worker's published state.
esp_err_t hMedia(httpd_req_t *r) {
  char t[40];
  if (!sessionToken(r, t) || !Auth::validSession(t, false))
    return fail(r, "401 Unauthorized", "Sign in again");
  bool ready = storage().mounted();
  return reply(r, String("{\"generation\":") + num(storage().generation.load()) +
                  ",\"problem\":" + jsonStr(ready ? "" : storage().problem()) + "}");
}

esp_err_t hStatus(httpd_req_t *r) {
  NEED_AUTH();
  uint64_t total = 0, used = 0;
  std::unique_lock<std::recursive_mutex> guard(storage().io, std::try_to_lock);
  bool mounted = guard && storage().usage(total, used);
  uint32_t flash = 0;
  esp_flash_get_physical_size(nullptr, &flash);
  bool sta = WiFi.status() == WL_CONNECTED;
  String j = String("{\"storage\":") + jsonStr(storage().name()) + ",\"mounted\":" + (mounted ? "true" : "false") +
             ",\"generation\":" + num(storage().generation.load()) +
             ",\"storageError\":" + jsonStr(mounted ? "" : storage().problem()) +
             ",\"total\":" + num(total) + ",\"used\":" + num(used) + ",\"free\":" + num(total - used) +
             ",\"flash\":" + num(flash) +
             ",\"ip\":" + jsonStr((sta ? WiFi.localIP() : WiFi.softAPIP()).toString().c_str()) +
             ",\"ssid\":" + jsonStr(sta ? WiFi.SSID().c_str() : "") + ",\"heap\":" + num(ESP.getFreeHeap()) + "}";
  return reply(r, j);
}

esp_err_t hList(httpd_req_t *r) {
  NEED_AUTH(); NEED_FS();
  String path;
  if (!query(r, "path", path) || !goodPath(path)) return fail(r, "400 Bad Request", "Invalid path");
  DIR *d = isDir(path) ? opendir(full(path).c_str()) : nullptr;
  if (!d) return fail(r, "404 Not Found", "Folder not found");
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_sendstr_chunk(r, "{\"items\":[");
  bool first = true;
  while (storage().mounted() && err == ESP_OK) {
    dirent *e = readdir(d);
    if (!e) break;
    String name = e->d_name;
    if (!validName(name.c_str())) continue;  // hides . .. and .part files
    struct stat st;
    if (stat((full(path) + "/" + name).c_str(), &st)) continue;
    bool dir = S_ISDIR(st.st_mode);
    String item = String(first ? "" : ",") + "{\"n\":" + jsonStr(name.c_str()) + ",\"d\":" + (dir ? "1" : "0") +
                  ",\"s\":" + num(dir ? 0 : st.st_size) + "}";
    first = false;
    err = httpd_resp_sendstr_chunk(r, item.c_str());
  }
  closedir(d);
  if (!storage().mounted() || err != ESP_OK) return ESP_FAIL;
  httpd_resp_sendstr_chunk(r, "]}");
  return httpd_resp_sendstr_chunk(r, nullptr);
}

esp_err_t hDownload(httpd_req_t *r) {
  NEED_AUTH(); NEED_FS();
  String path, dl;
  if (!query(r, "path", path) || path == "/" || !goodPath(path)) return fail(r, "400 Bad Request", "Invalid path");
  query(r, "dl", dl);
  FILE *f = isDir(path) ? nullptr : fopen(full(path).c_str(), "rb");
  if (!f) return fail(r, "404 Not Found", "File not found");
  bool inlineOk;
  const char *mime = mimeFor(path, inlineOk);
  // RFC 5987 encoding keeps any file name safe inside the header.
  String cd = String(dl == "1" || !inlineOk ? "attachment" : "inline") + "; filename*=UTF-8''";
  for (const char *p = path.c_str() + path.lastIndexOf('/') + 1; *p; p++) {
    unsigned char c = *p;
    if (isalnum(c) || c == '.' || c == '-' || c == '_') cd += (char)c;
    else { char h[4]; snprintf(h, sizeof h, "%%%02X", c); cd += h; }
  }
  httpd_resp_set_type(r, mime);
  httpd_resp_set_hdr(r, "Content-Disposition", cd.c_str());
  httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  esp_err_t err = ESP_OK;
  size_t n;
  while (storage().mounted() && err == ESP_OK && (n = fread(ioBuf, 1, sizeof ioBuf, f)) > 0) err = httpd_resp_send_chunk(r, ioBuf, n);
  bool readError = !storage().mounted() || ferror(f);
  fclose(f);
  // Closing without the final chunk tells the browser the download is incomplete.
  if (err != ESP_OK || readError) return ESP_FAIL;
  return httpd_resp_send_chunk(r, nullptr, 0);
}

// One chunk per request: /api/upload?path=&offset=&size=&overwrite=
esp_err_t hUpload(httpd_req_t *r) {
  NEED_WRITE(); NEED_FS();
  if (!sameDrive(r)) return fail(r, "409 Conflict", "Drive changed. Refresh and retry.");
  String path, sOff, sSize, over;
  if (!query(r, "path", path) || path == "/" || !goodPath(path))
    return fail(r, "400 Bad Request", "Invalid file name or path too long");
  query(r, "offset", sOff);
  query(r, "size", sSize);
  query(r, "overwrite", over);
  uint64_t off = strtoull(sOff.c_str(), nullptr, 10), size = strtoull(sSize.c_str(), nullptr, 10);
  size_t len = r->content_len;
  if (!sOff.length() || !sSize.length() || size > 0x7FFFFFFFULL || len > MAX_CHUNK || off + len > size ||
      (len == 0 && size != 0))
    return fail(r, "400 Bad Request", "Invalid upload request");
  if (!isDir(parentOf(path))) return fail(r, "404 Not Found", "Folder not found");
  if (exists(path) && isDir(path)) return fail(r, "409 Conflict", "A folder has this name");
  String dst = full(path), part = dst + ".part";
  struct stat st;

  if (off == 0) {
    if (exists(path) && over != "1") return fail(r, "409 Conflict", "exists");
    unlink(part.c_str());
    uint64_t total = 0, used = 0;
    if (!storage().usage(total, used)) return fail(r, "503 Service Unavailable", storage().problem());
    if (size + SPACE_RESERVE > total - used) return fail(r, "507 Insufficient Storage", "Not enough free space");
  } else {
    uint64_t have = stat(part.c_str(), &st) == 0 ? st.st_size : 0;
    if (have != off) {
      // The last reply may have been lost after the file was already finished.
      if (!have && off + len == size && stat(dst.c_str(), &st) == 0 && (uint64_t)st.st_size == size)
        return reply(r, "{\"received\":" + num(size) + "}");
      return reply(r, "{\"error\":\"offset\",\"offset\":" + num(have) + "}", "409 Conflict");
    }
  }

  FILE *f = fopen(part.c_str(), off ? "ab" : "wb");
  if (!f) return fail(r, "500 Internal Server Error", "Cannot create the file");
  size_t left = len;
  int timeouts = 0;
  while (left) {
    int n = httpd_req_recv(r, ioBuf, left < sizeof ioBuf ? left : sizeof ioBuf);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
    if (n <= 0) { fclose(f); return ESP_FAIL; }  // keep .part so the browser can resume
    if (!storage().mounted()) { fclose(f); return ESP_FAIL; }
    if (fwrite(ioBuf, 1, n, f) != (size_t)n) {
      fclose(f);
      unlink(part.c_str());
      return fail(r, "507 Insufficient Storage", "Write failed. Storage may be full");
    }
    left -= n;
    timeouts = 0;
  }
  if (fclose(f)) {
    unlink(part.c_str());
    return fail(r, "507 Insufficient Storage", "Write failed. Storage may be full");
  }
  if (!storage().mounted()) return ESP_FAIL;
  if (off + len == size) {
    if (!storage().renameReplaces()) unlink(dst.c_str());
    if (rename(part.c_str(), dst.c_str())) return fail(r, "500 Internal Server Error", "Could not save the file");
  }
  return reply(r, "{\"received\":" + num(off + len) + "}");
}

esp_err_t hCancel(httpd_req_t *r) {
  NEED_WRITE(); NEED_FS();
  if (!sameDrive(r)) return fail(r, "409 Conflict", "Drive changed. Refresh and retry.");
  String path;
  if (!query(r, "path", path) || path == "/" || !goodPath(path)) return fail(r, "400 Bad Request", "Invalid path");
  unlink((full(path) + ".part").c_str());
  return ok(r);
}

// mkdir, delete, rename and move
esp_err_t hFileOp(httpd_req_t *r) {
  NEED_WRITE(); NEED_FS();
  if (!sameDrive(r)) return fail(r, "409 Conflict", "Drive changed. Refresh and retry.");
  char body[1024];
  String op, path, to;
  if (!readForm(r, body, sizeof body)) return fail(r, "400 Bad Request", "Bad request");
  param(body, "op", op);
  if (!param(body, "path", path) || path == "/" || !goodPath(path))
    return fail(r, "400 Bad Request", "Invalid name or path too long");
  if (op == "mkdir") {
    if (exists(path)) return fail(r, "409 Conflict", "That name already exists");
    return mkdir(full(path).c_str(), 0777) == 0 ? ok(r) : fail(r, "500 Internal Server Error", "Could not create folder");
  }
  if (!exists(path)) return fail(r, "404 Not Found", "Item not found");
  if (op == "delete")
    return removeTree(full(path)) ? ok(r) : fail(r, "500 Internal Server Error", "Delete did not finish");
  if (op == "rename") {
    if (!param(body, "to", to) || to == "/" || !goodPath(to))
      return fail(r, "400 Bad Request", "Invalid name or path too long");
    if (to.startsWith(path + "/")) return fail(r, "400 Bad Request", "A folder cannot move into itself");
    if (exists(to)) return fail(r, "409 Conflict", "That name already exists");
    if (!isDir(parentOf(to))) return fail(r, "404 Not Found", "Destination folder not found");
    return rename(full(path).c_str(), full(to).c_str()) == 0 ? ok(r)
           : fail(r, "500 Internal Server Error", "Could not rename");
  }
  return fail(r, "400 Bad Request", "Unknown operation");
}

esp_err_t hWifi(httpd_req_t *r) {
  NEED_WRITE();
  char body[768];
  String ssid, wpass;
  if (!readForm(r, body, sizeof body)) return fail(r, "400 Bad Request", "Bad request");
  param(body, "ssid", ssid);
  param(body, "wpass", wpass);
  if (!wifiValid(ssid, wpass)) return fail(r, "400 Bad Request", "Check the Wi-Fi name and password");
  Net::saveCredentials(ssid, wpass);
  return ok(r);
}
}  // namespace

void cleanPartialUploads() {
  if (!storage().mounted()) return;
  std::vector<String> dirs{storage().root()};
  while (storage().mounted() && !dirs.empty()) {
    String cur = dirs.back();
    dirs.pop_back();
    std::vector<String> stale;
    DIR *d = opendir(cur.c_str());
    if (!d) continue;
    while (dirent *e = readdir(d)) {
      String name = e->d_name, p = cur + "/" + name;
      if (name == "." || name == "..") continue;
      if (e->d_type == DT_DIR) dirs.push_back(p);
      else if (name.endsWith(".part")) stale.push_back(p);
    }
    closedir(d);
    for (auto &p : stale) unlink(p.c_str());
  }
}

bool startWebServer() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = HTTP_PORT;
  cfg.stack_size = 10240;
  cfg.max_uri_handlers = 16;
  cfg.max_open_sockets = 5;  // leave sockets for the Tailscale client
  cfg.lru_purge_enable = true;
  cfg.recv_wait_timeout = 10;
  cfg.send_wait_timeout = 10;
  httpd_handle_t server;
  if (httpd_start(&server, &cfg) != ESP_OK) return false;
  auto route = [&](const char *uri, httpd_method_t m, esp_err_t (*h)(httpd_req_t *), const void *ctx = nullptr) {
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = m;
    u.handler = h;
    u.user_ctx = const_cast<void *>(ctx);
    httpd_register_uri_handler(server, &u);
  };
  for (const Asset &a : ASSETS) route(a.uri, HTTP_GET, hAsset, &a);
  route("/api/state", HTTP_GET, hState);
  route("/api/setup", HTTP_POST, hSetup);
  route("/api/login", HTTP_POST, hLogin);
  route("/api/logout", HTTP_POST, hLogout);
  route("/api/status", HTTP_GET, hStatus);
  route("/api/media", HTTP_GET, hMedia);
  route("/api/list", HTTP_GET, hList);
  route("/api/file", HTTP_GET, hDownload);
  route("/api/upload", HTTP_POST, hUpload);
  route("/api/cancel", HTTP_POST, hCancel);
  route("/api/fileop", HTTP_POST, hFileOp);
  route("/api/wifi", HTTP_POST, hWifi);
  return true;
}
