// Ajustes salvos em <pasta do app>/visor.conf e headsets vinculados em
// <pasta do app>/headsets.conf (um "host|port|tls|name|serial|service" por linha).
#pragma once

#include <string>
#include <vector>

#include "session.h"

struct SavedHeadset {
  std::string host;
  int port = 5555;
  bool tls = false;
  std::string name;     // ex: "Quest 2", "Quest 3"
  std::string serial;   // ro.serialno (reconhece mesmo se IP/porta mudar)
  std::string service;  // instancia mDNS (ex: adb-<serial>-xxxxxx)
};

struct Config {
  StreamSettings stream;
  bool english = false;
  bool auto_connect = false;
  std::vector<SavedHeadset> headsets;

  void Load(const std::string& dir);
  void Save(const std::string& dir) const;

  // Procura um headset vinculado que corresponda ao serial, instancia mDNS ou IP.
  int FindHeadset(const std::string& serial, const std::string& service,
                  const std::string& host, int port = 0) const;

  // Atualiza (preservando metadados existentes) ou adiciona um headset vinculado.
  void UpsertHeadset(const SavedHeadset& h, bool promote_front = true);
  void RemoveHeadset(size_t index);
};
