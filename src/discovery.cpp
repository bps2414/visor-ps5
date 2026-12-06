#include "discovery.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <SDL.h>

namespace {

constexpr const char* kMdnsGroup = "224.0.0.251";
constexpr uint16_t kMdnsPort = 5353;

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0]) << 8 | p[1]; }

// Le um nome DNS (RFC 1035), seguindo ponteiros de compressao (0xC0) com limite.
bool ReadDnsName(const uint8_t* pkt, size_t len, size_t& off, std::string& out) {
  out.clear();
  size_t cur = off;
  bool jumped = false;
  int hops = 0;

  while (cur < len && hops++ < 64) {
    uint8_t n = pkt[cur];
    if (n == 0) {
      if (!jumped) off = cur + 1;
      return true;
    }
    if ((n & 0xC0) == 0xC0) {
      if (cur + 1 >= len) return false;
      uint16_t ptr = uint16_t((n & 0x3F) << 8 | pkt[cur + 1]);
      if (ptr >= len) return false;
      if (!jumped) {
        off = cur + 2;
        jumped = true;
      }
      cur = ptr;
      continue;
    }
    if (n & 0xC0) return false;
    cur++;
    if (cur + n > len) return false;
    if (!out.empty()) out.push_back('.');
    out.append(reinterpret_cast<const char*>(pkt + cur), n);
    cur += n;
  }
  return false;
}

std::string Lower(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return s;
}

bool EndsWith(const std::string& s, const char* suffix) {
  size_t sl = strlen(suffix);
  return s.size() >= sl && s.compare(s.size() - sl, sl, suffix) == 0;
}

// Monta uma query DNS PTR para 'name' (ex: "_adb-tls-connect._tcp.local").
size_t BuildPtrQuery(uint8_t* buf, size_t cap, const char* name, bool unicast) {
  if (cap < 64) return 0;
  memset(buf, 0, 12);
  buf[5] = 1; // QDCOUNT = 1
  size_t pos = 12;

  const char* p = name;
  while (*p) {
    const char* dot = strchr(p, '.');
    size_t l = dot ? size_t(dot - p) : strlen(p);
    if (l == 0 || l > 63 || pos + 1 + l + 5 > cap) return 0;
    buf[pos++] = uint8_t(l);
    memcpy(buf + pos, p, l);
    pos += l;
    p += l + (dot ? 1 : 0);
  }
  buf[pos++] = 0;
  // QTYPE = PTR (12)
  buf[pos++] = 0x00;
  buf[pos++] = 0x0C;
  // QCLASS = IN (1) | optional QU bit (0x8000)
  buf[pos++] = unicast ? 0x80 : 0x00;
  buf[pos++] = 0x01;
  return pos;
}

struct MdnsSrv {
  uint16_t port = 0;
  std::string target;
  std::string sender_ip;
  bool tls = false;
};

struct MdnsState {
  // Mapa de instancia (lowercase) -> SRV info
  std::map<std::string, MdnsSrv> srvs;
  // Mapa de instancia (lowercase) -> nome original (antes do sufixo _adb...)
  std::map<std::string, std::string> labels;
  // Mapa de hostname (lowercase) -> IPv4
  std::map<std::string, std::string> hosts;
};

std::string InstanceLabel(const std::string& fqdn) {
  size_t dot = fqdn.find('.');
  return dot == std::string::npos ? fqdn : fqdn.substr(0, dot);
}

void ParseMdnsPacket(const uint8_t* pkt, size_t len, const std::string& sender_ip,
                     MdnsState& st) {
  if (len < 12) return;
  uint16_t flags = rd16(pkt + 2);
  if ((flags & 0x8000) == 0) return; // ignora queries, so queremos respostas

  uint16_t qd = rd16(pkt + 4);
  uint16_t an = rd16(pkt + 6);
  uint16_t ns = rd16(pkt + 8);
  uint16_t ar = rd16(pkt + 10);
  size_t off = 12;

  std::string name;
  for (uint16_t i = 0; i < qd; i++) {
    if (!ReadDnsName(pkt, len, off, name) || off + 4 > len) return;
    off += 4;
  }

  uint32_t total = uint32_t(an) + ns + ar;
  for (uint32_t i = 0; i < total; i++) {
    if (!ReadDnsName(pkt, len, off, name) || off + 10 > len) return;
    uint16_t type = rd16(pkt + off);
    uint16_t rdlen = rd16(pkt + off + 8);
    off += 10;
    if (off + rdlen > len) return;
    size_t rdata = off;
    off += rdlen;

    std::string lname = Lower(name);
    if (type == 12) { // PTR
      std::string ptr_name;
      size_t tmp = rdata;
      if (ReadDnsName(pkt, len, tmp, ptr_name)) {
        std::string lptr = Lower(ptr_name);
        if (EndsWith(lptr, "._adb-tls-connect._tcp.local")) {
          st.srvs[lptr].tls = true;
          st.labels[lptr] = InstanceLabel(ptr_name);
        } else if (EndsWith(lptr, "._adb._tcp.local")) {
          st.srvs[lptr].tls = false;
          st.labels[lptr] = InstanceLabel(ptr_name);
        }
      }
    } else if (type == 33 && rdlen >= 6) { // SRV
      bool is_tls = EndsWith(lname, "._adb-tls-connect._tcp.local");
      bool is_tcp = EndsWith(lname, "._adb._tcp.local");
      if (is_tls || is_tcp) {
        uint16_t port = rd16(pkt + rdata + 4);
        std::string target;
        size_t tmp = rdata + 6;
        if (port > 0 && ReadDnsName(pkt, len, tmp, target)) {
          MdnsSrv& srv = st.srvs[lname];
          srv.port = port;
          srv.target = Lower(target);
          srv.sender_ip = sender_ip;
          srv.tls = is_tls;
          if (st.labels[lname].empty()) st.labels[lname] = InstanceLabel(name);
        }
      }
    } else if (type == 1 && rdlen == 4) { // A
      char ip[32];
      snprintf(ip, sizeof(ip), "%u.%u.%u.%u", pkt[rdata], pkt[rdata + 1],
               pkt[rdata + 2], pkt[rdata + 3]);
      st.hosts[lname] = ip;
    }
  }
}

void SendMdnsQueries(int fd, bool unicast) {
  if (fd < 0) return;
  sockaddr_in dst{};
  dst.sin_family = AF_INET;
  dst.sin_port = htons(kMdnsPort);
  inet_pton(AF_INET, kMdnsGroup, &dst.sin_addr);

  const char* services[] = {"_adb-tls-connect._tcp.local", "_adb._tcp.local"};
  uint8_t q[128];
  for (const char* svc : services) {
    size_t n = BuildPtrQuery(q, sizeof(q), svc, unicast);
    if (n) sendto(fd, q, n, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
  }
}

int OpenMdnsUnicastSocket() {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  sockaddr_in sa{};
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(INADDR_ANY);
  sa.sin_port = 0;
  if (bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

int OpenMdnsMulticastSocket(in_addr local_ip) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);

  sockaddr_in sa{};
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(INADDR_ANY);
  sa.sin_port = htons(kMdnsPort);
  if (bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) < 0) {
    close(fd);
    return -1;
  }

  ip_mreq mreq{};
  inet_pton(AF_INET, kMdnsGroup, &mreq.imr_multiaddr);
  mreq.imr_interface = local_ip;
  if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
  }
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &local_ip, sizeof(local_ip));
  return fd;
}

void DrainMdns(int fd, MdnsState& st) {
  if (fd < 0) return;
  uint8_t buf[2048];
  for (;;) {
    sockaddr_in from{};
    socklen_t flen = sizeof(from);
    ssize_t n = recvfrom(fd, buf, sizeof(buf), 0,
                         reinterpret_cast<sockaddr*>(&from), &flen);
    if (n <= 0) break;
    char ip[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
    ParseMdnsPacket(buf, size_t(n), ip, st);
  }
}

struct TcpProbe {
  int fd = -1;
  std::string host;
  int port = 5555;
  bool from_saved = false;
  bool open = false;
};

int StartNonBlockingConnect(const char* ip, int port) {
  sockaddr_in sa{};
  sa.sin_family = AF_INET;
  sa.sin_port = htons(uint16_t(port));
  if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return -1;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
  return fd;
}

} // namespace

std::vector<DiscoveredHeadset> DiscoverHeadsets(
    const std::vector<ProbeTarget>& extra_targets) {
  // Descobre IP local via socket UDP "conectado" (nenhum pacote sai).
  sockaddr_in probe{}, self{};
  socklen_t slen = sizeof(self);
  probe.sin_family = AF_INET;
  probe.sin_port = htons(53);
  inet_pton(AF_INET, "8.8.8.8", &probe.sin_addr);
  int udp = socket(AF_INET, SOCK_DGRAM, 0);
  bool have_ip = udp >= 0 &&
                 !connect(udp, reinterpret_cast<sockaddr*>(&probe), sizeof(probe)) &&
                 !getsockname(udp, reinterpret_cast<sockaddr*>(&self), &slen);
  if (udp >= 0) close(udp);

  // 1. Abre sockets mDNS (unicast + multicast best-effort).
  int mdns_uni = OpenMdnsUnicastSocket();
  int mdns_mc = have_ip ? OpenMdnsMulticastSocket(self.sin_addr) : -1;
  SendMdnsQueries(mdns_uni, true);
  SendMdnsQueries(mdns_mc, false);

  // 2. Inicia probes TCP nos headsets salvos + /24:5555.
  std::vector<TcpProbe> probes;
  std::set<std::pair<std::string, int>> queued;
  std::string self_ip;
  if (have_ip) {
    char buf[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &self.sin_addr, buf, sizeof(buf));
    self_ip = buf;
  }

  auto enqueue = [&](const std::string& host, int port, bool saved) {
    if (host.empty() || port < 1 || port > 65535 || host == self_ip) return;
    auto key = std::make_pair(host, port);
    if (!queued.insert(key).second) return;
    int fd = StartNonBlockingConnect(host.c_str(), port);
    if (fd >= 0) probes.push_back({fd, host, port, saved, false});
  };

  for (const auto& t : extra_targets) {
    enqueue(t.host, t.port, true);
    if (t.port != 5555) enqueue(t.host, 5555, true);
  }

  if (have_ip) {
    uint32_t base = ntohl(self.sin_addr.s_addr) & 0xffffff00;
    for (int i = 1; i <= 254; i++) {
      in_addr ia;
      ia.s_addr = htonl(base | uint32_t(i));
      char ip[INET_ADDRSTRLEN] = {};
      inet_ntop(AF_INET, &ia, ip, sizeof(ip));
      enqueue(ip, 5555, false);
    }
  }

  // 3. Um unico loop poll() recebe mDNS e respostas TCP em ~950 ms.
  MdnsState mdns;
  std::vector<pollfd> pfds;
  pfds.reserve(probes.size() + 2);
  auto start = std::chrono::steady_clock::now();
  auto deadline = start + std::chrono::milliseconds(950);
  bool requery_sent = false;

  for (;;) {
    auto now = std::chrono::steady_clock::now();
    if (!requery_sent && now - start >= std::chrono::milliseconds(350)) {
      requery_sent = true;
      SendMdnsQueries(mdns_uni, true);
      SendMdnsQueries(mdns_mc, false);
    }
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - now)
                    .count();
    if (left <= 0) break;

    pfds.clear();
    int uni_idx = -1, mc_idx = -1;
    if (mdns_uni >= 0) {
      uni_idx = int(pfds.size());
      pfds.push_back({mdns_uni, POLLIN, 0});
    }
    if (mdns_mc >= 0) {
      mc_idx = int(pfds.size());
      pfds.push_back({mdns_mc, POLLIN, 0});
    }
    std::vector<size_t> probe_map;
    probe_map.reserve(probes.size());
    for (size_t i = 0; i < probes.size(); i++) {
      if (probes[i].fd >= 0) {
        probe_map.push_back(i);
        pfds.push_back({probes[i].fd, POLLOUT, 0});
      }
    }

    int wait_ms = int(left < 40 ? left : 40);
    if (!pfds.empty()) poll(pfds.data(), nfds_t(pfds.size()), wait_ms);
    else SDL_Delay(Uint32(wait_ms));

    if (uni_idx >= 0 && (pfds[uni_idx].revents & POLLIN))
      DrainMdns(mdns_uni, mdns);
    if (mc_idx >= 0 && (pfds[mc_idx].revents & POLLIN))
      DrainMdns(mdns_mc, mdns);

    size_t base_idx = size_t(uni_idx >= 0) + size_t(mc_idx >= 0);
    for (size_t j = 0; j < probe_map.size(); j++) {
      short rev = pfds[base_idx + j].revents;
      if (!rev) continue;
      TcpProbe& p = probes[probe_map[j]];
      int err = 1;
      socklen_t errlen = sizeof(err);
      if ((rev & POLLOUT) && !(rev & (POLLERR | POLLHUP)) &&
          !getsockopt(p.fd, SOL_SOCKET, SO_ERROR, &err, &errlen) && !err) {
        p.open = true;
      }
      close(p.fd);
      p.fd = -1;
    }
  }

  if (mdns_uni >= 0) {
    DrainMdns(mdns_uni, mdns);
    close(mdns_uni);
  }
  if (mdns_mc >= 0) {
    DrainMdns(mdns_mc, mdns);
    close(mdns_mc);
  }
  for (auto& p : probes) {
    if (p.fd >= 0) close(p.fd);
  }

  // 4. Combina e deduplica resultados (mDNS tem prioridade por ter metadados).
  std::vector<DiscoveredHeadset> out;
  std::map<std::pair<std::string, int>, size_t> seen;

  for (const auto& kv : mdns.srvs) {
    const MdnsSrv& srv = kv.second;
    if (srv.port == 0) continue;
    std::string ip;
    auto hit = mdns.hosts.find(srv.target);
    if (hit != mdns.hosts.end()) ip = hit->second;
    else ip = srv.sender_ip;
    if (ip.empty() || ip == self_ip) continue;

    auto key = std::make_pair(ip, int(srv.port));
    if (seen.count(key)) continue;
    DiscoveredHeadset d;
    d.host = ip;
    d.port = int(srv.port);
    d.tls = srv.tls;
    auto lit = mdns.labels.find(kv.first);
    if (lit != mdns.labels.end()) d.service = lit->second;
    d.source = srv.tls ? "mdns-tls" : "mdns-tcp";
    seen[key] = out.size();
    out.push_back(std::move(d));
  }

  for (const auto& p : probes) {
    if (!p.open) continue;
    auto key = std::make_pair(p.host, p.port);
    if (seen.count(key)) continue;
    DiscoveredHeadset d;
    d.host = p.host;
    d.port = p.port;
    d.tls = false;
    d.source = p.from_saved ? "saved" : "scan";
    seen[key] = out.size();
    out.push_back(std::move(d));
  }

  return out;
}
