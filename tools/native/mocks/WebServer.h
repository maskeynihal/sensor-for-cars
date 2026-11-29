// Minimal ESP32 WebServer for native tests. Requests are injected with
// sim::httpGet("/path?a=1"), which calls the registered handler
// synchronously (as if handleClient() had picked the request up).
#pragma once
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Arduino.h"

typedef enum { HTTP_ANY, HTTP_GET, HTTP_HEAD, HTTP_POST, HTTP_PUT, HTTP_PATCH, HTTP_DELETE, HTTP_OPTIONS } HTTPMethod;

class WebServer {
public:
  typedef std::function<void(void)> THandlerFunction;

  explicit WebServer(int port = 80) : port_(port) {}
  ~WebServer() { if (began_) sim::httpServe = nullptr; }

  void on(const char *uri, THandlerFunction fn) { routes_.push_back({uri, fn}); }
  void on(const char *uri, HTTPMethod, THandlerFunction fn) { on(uri, fn); }
  void onNotFound(THandlerFunction fn) { notFound_ = fn; }

  void begin() {
    began_ = true;
    sim::httpServe = [this](const std::string &pq) { return serve(pq); };
  }
  void begin(uint16_t port) { port_ = port; begin(); }
  void handleClient() {}
  void close() { began_ = false; sim::httpServe = nullptr; }
  void stop() { close(); }

  String uri() const { return String(uri_); }
  String arg(const String &name) const {
    auto it = args_.find(name.str());
    return it == args_.end() ? String() : String(it->second);
  }
  bool hasArg(const String &name) const { return args_.count(name.str()) > 0; }
  int args() const { return (int)args_.size(); }

  void sendHeader(const String &, const String &, bool = false) {}
  void send(int code, const char *contentType, const char *content) { record(code, contentType, content); }
  void send(int code, const char *contentType = nullptr, const String &content = String("")) {
    record(code, contentType, content.c_str());
  }
  void send(int code, const String &contentType, const String &content) {
    record(code, contentType.c_str(), content.c_str());
  }
  void send_P(int code, const char *contentType, const char *content) { record(code, contentType, content); }

private:
  struct Route { std::string uri; THandlerFunction fn; };

  void record(int code, const char *type, const char *body) {
    resp_.code = code;
    resp_.contentType = type ? type : "";
    resp_.body = body ? body : "";
  }

  sim::HttpResponse serve(const std::string &pq) {
    resp_ = sim::HttpResponse();
    args_.clear();
    size_t q = pq.find('?');
    uri_ = pq.substr(0, q);
    if (q != std::string::npos) {
      std::string rest = pq.substr(q + 1);
      size_t pos = 0;
      while (pos <= rest.size()) {
        size_t amp = rest.find('&', pos);
        std::string kv = rest.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        if (!kv.empty()) {
          size_t eq = kv.find('=');
          args_[kv.substr(0, eq)] = eq == std::string::npos ? "" : kv.substr(eq + 1);
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
      }
    }
    for (const Route &r : routes_)
      if (r.uri == uri_) { r.fn(); return resp_; }
    if (notFound_) { notFound_(); return resp_; }
    record(404, "text/plain", "Not found");
    return resp_;
  }

  int port_;
  bool began_ = false;
  std::vector<Route> routes_;
  THandlerFunction notFound_;
  std::string uri_;
  std::map<std::string, std::string> args_;
  sim::HttpResponse resp_;
};
