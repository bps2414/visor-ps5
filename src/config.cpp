#include "config.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr size_t kMaxHeadsets = 8;

std::string ConfPath(const std::string& dir) { return dir + "/visor.conf"; }
std::string HeadsetsPath(const std::string& dir) { return dir + "/headsets.conf"; }

int Clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

std::string Sanitize(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '|' || c == '\r' || c == '\n') continue;
    out.push_back(c);
  }
  return out;
}

std::vector<std::string> SplitPipe(const std::string& line) {
  std::vector<std::string> parts;
  size_t start = 0;
  for (;;) {
    size_t pos = line.find('|', start);
    if (pos == std::string::npos) {
      parts.push_back(line.substr(start));
      break;
    }
    parts.push_back(line.substr(start, pos - start));
    start = pos + 1;
  }
  return parts;
}

bool SerialMatchesService(const std::string& serial, const std::string& service) {
  return !serial.empty() && !service.empty() &&
         service.find(serial) != std::string::npos;
}

} // namespace

void Config::Load(const std::string& dir) {
  if (FILE* f = fopen(ConfPath(dir).c_str(), "r")) {
    char key[32], value[64];
    while (fscanf(f, " %31[^=\n]=%63[^\n]", key, value) == 2) {
      int n = atoi(value);
      if (!strcmp(key, "host")) stream.host = value;
      else if (!strcmp(key, "port")) stream.port = Clamp(n, 1, 65535);
      else if (!strcmp(key, "max_size")) stream.max_size = Clamp(n, 480, 1920);
      else if (!strcmp(key, "bitrate_mbps")) stream.bitrate_mbps = Clamp(n, 1, 50);
      else if (!strcmp(key, "fps")) stream.fps = Clamp(n, 15, 120);
      else if (!strcmp(key, "hevc")) stream.hevc = n != 0;
      else if (!strcmp(key, "eye")) stream.eye = Clamp(n, 0, 2);
      else if (!strcmp(key, "zoom")) stream.zoom = Clamp(n, 0, 2);
      else if (!strcmp(key, "offset_x")) stream.offset_x = Clamp(n, -400, 400);
      else if (!strcmp(key, "offset_y")) stream.offset_y = Clamp(n, -400, 400);
      else if (!strcmp(key, "angle")) stream.angle = Clamp(n, -45, 45);
      else if (!strcmp(key, "english")) english = n != 0;
      else if (!strcmp(key, "auto_connect")) auto_connect = n != 0;
    }
    fclose(f);
  }

  headsets.clear();
  if (FILE* f = fopen(HeadsetsPath(dir).c_str(), "r")) {
    char line[512];
    while (fgets(line, sizeof(line), f)) {
      size_t len = strlen(line);
      while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        line[--len] = 0;
      if (len == 0 || line[0] == '#') continue;

      auto parts = SplitPipe(line);
      if (parts.size() < 2 || parts[0].empty()) continue;
      SavedHeadset h;
      h.host = parts[0];
      h.port = Clamp(atoi(parts[1].c_str()), 1, 65535);
      if (parts.size() > 2) h.tls = atoi(parts[2].c_str()) != 0;
      if (parts.size() > 3) h.name = parts[3];
      if (parts.size() > 4) h.serial = parts[4];
      if (parts.size() > 5) h.service = parts[5];
      if (headsets.size() < kMaxHeadsets) headsets.push_back(std::move(h));
    }
    fclose(f);
  }

  // Migracao automatica de versoes antigas (so tinha host= no visor.conf).
  if (headsets.empty() && !stream.host.empty()) {
    SavedHeadset h;
    h.host = stream.host;
    h.port = stream.port > 0 ? stream.port : 5555;
    h.name = "Quest";
    headsets.push_back(std::move(h));
  }
}

void Config::Save(const std::string& dir) const {
  if (FILE* f = fopen(ConfPath(dir).c_str(), "w")) {
    fprintf(f,
            "host=%s\nport=%d\nmax_size=%d\nbitrate_mbps=%d\nfps=%d\nhevc=%d\n"
            "eye=%d\nzoom=%d\noffset_x=%d\noffset_y=%d\nangle=%d\n"
            "english=%d\nauto_connect=%d\n",
            stream.host.c_str(), stream.port, stream.max_size,
            stream.bitrate_mbps, stream.fps, int(stream.hevc), stream.eye,
            stream.zoom, stream.offset_x, stream.offset_y, stream.angle,
            int(english), int(auto_connect));
    fclose(f);
  }

  if (FILE* f = fopen(HeadsetsPath(dir).c_str(), "w")) {
    for (const auto& h : headsets) {
      if (h.host.empty()) continue;
      fprintf(f, "%s|%d|%d|%s|%s|%s\n", Sanitize(h.host).c_str(),
              Clamp(h.port, 1, 65535), int(h.tls), Sanitize(h.name).c_str(),
              Sanitize(h.serial).c_str(), Sanitize(h.service).c_str());
    }
    fclose(f);
  }
}

int Config::FindHeadset(const std::string& serial, const std::string& service,
                        const std::string& host, int port) const {
  // 1. Serial exato ou embutido na instancia mDNS ("adb-<serial>-xxxxxx").
  if (!serial.empty()) {
    for (size_t i = 0; i < headsets.size(); i++) {
      if (headsets[i].serial == serial ||
          SerialMatchesService(serial, headsets[i].service))
        return int(i);
    }
  }
  if (!service.empty()) {
    for (size_t i = 0; i < headsets.size(); i++) {
      if (headsets[i].service == service ||
          SerialMatchesService(headsets[i].serial, service))
        return int(i);
    }
  }
  // 2. Host + porta exatos.
  if (!host.empty() && port > 0) {
    for (size_t i = 0; i < headsets.size(); i++) {
      if (headsets[i].host == host && headsets[i].port == port) return int(i);
    }
  }
  // 3. Mesmo IP (cobre troca de porta no mesmo headset).
  if (!host.empty()) {
    for (size_t i = 0; i < headsets.size(); i++) {
      if (headsets[i].host == host) return int(i);
    }
  }
  return -1;
}

void Config::UpsertHeadset(const SavedHeadset& h, bool promote_front) {
  if (h.host.empty()) return;
  int idx = FindHeadset(h.serial, h.service, h.host, h.port);
  SavedHeadset merged = h;
  merged.port = Clamp(merged.port > 0 ? merged.port : 5555, 1, 65535);

  if (idx >= 0) {
    const SavedHeadset& old = headsets[size_t(idx)];
    if (merged.name.empty()) merged.name = old.name;
    if (merged.serial.empty()) merged.serial = old.serial;
    if (merged.service.empty()) merged.service = old.service;
    headsets[size_t(idx)] = merged;
    if (promote_front && idx > 0) {
      SavedHeadset moved = headsets[size_t(idx)];
      headsets.erase(headsets.begin() + idx);
      headsets.insert(headsets.begin(), std::move(moved));
    }
  } else {
    if (promote_front) headsets.insert(headsets.begin(), std::move(merged));
    else headsets.push_back(std::move(merged));
    if (headsets.size() > kMaxHeadsets) headsets.resize(kMaxHeadsets);
  }
}

void Config::RemoveHeadset(size_t index) {
  if (index < headsets.size()) headsets.erase(headsets.begin() + index);
}
