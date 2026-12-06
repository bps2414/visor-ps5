// Descoberta hibrida de headsets na rede local:
//   1. mDNS (_adb-tls-connect._tcp e _adb._tcp) para Auto-ADB em porta dinamica
//   2. Probe direto nos IPs/portas dos headsets ja vinculados
//   3. Varredura /24 na porta padrao 5555
#pragma once

#include <string>
#include <vector>

struct ProbeTarget {
  std::string host;
  int port = 5555;
};

struct DiscoveredHeadset {
  std::string host;
  int port = 5555;
  bool tls = false;       // true quando anunciado em _adb-tls-connect._tcp
  std::string service;    // instancia mDNS (ex: adb-<serial>-xxxxxx)
  std::string source;     // "mdns-tls", "mdns-tcp", "saved", "scan"
};

// Bloqueia ~1 s e devolve todos os endpoints ADB encontrados (sem duplicatas).
std::vector<DiscoveredHeadset> DiscoverHeadsets(
    const std::vector<ProbeTarget>& extra_targets = {});
