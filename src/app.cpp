#include "app.h"

#include <cstdio>

#include <SDL.h>

namespace {

struct Preset { const char* pt; const char* en; int size, mbps, fps; };
const Preset kPresets[] = {
  {"Baixa", "Low", 960, 4, 30},
  {"Média", "Medium", 1280, 8, 60},
  {"Alta", "High", 1600, 16, 60},
  {"Máxima", "Max", 1600, 30, 72},
};
const int kSizes[] = {960, 1280, 1600, 1920};
const int kFps[] = {30, 60, 72, 90};
const int kSettingsRows = 12;
const int kNudge = 20; // pixels do headset por toque no direcional

// Proximo valor de uma lista fixa, parando nas pontas.
int Step(const int* list, int count, int current, int dir) {
  int i = 0;
  while (i < count - 1 && list[i] < current) i++;
  i += dir;
  return list[i < 0 ? 0 : i >= count ? count - 1 : i];
}

int Clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int PresetOf(const StreamSettings& s) {
  for (int i = 0; i < 4; i++)
    if (kPresets[i].size == s.max_size && kPresets[i].mbps == s.bitrate_mbps &&
        kPresets[i].fps == s.fps)
      return i;
  return -1;
}

std::string EscapeRml(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
    case '&': out += "&amp;"; break;
    case '<': out += "&lt;"; break;
    case '>': out += "&gt;"; break;
    case '"': out += "&quot;"; break;
    default: out.push_back(c); break;
    }
  }
  return out;
}

std::string Key(const char* label, const char* text) {
  return std::string("<span class=\"hint\"><span class=\"key\">") + label +
         "</span>" + text + "</span>";
}

std::string Badge(const char* cls, const char* text) {
  return std::string("<span class=\"badge ") + cls + "\">" + text + "</span>";
}

std::string Row(bool selected, const std::string& title_rml,
                const std::string& value_rml, bool arrows = false) {
  std::string r = selected ? "<div class=\"row selected\">" : "<div class=\"row\">";
  r += "<span class=\"title\">" + title_rml + "</span><span class=\"value\">";
  if (arrows && selected) r += "<span class=\"arrow\">&lt;</span>";
  r += value_rml;
  if (arrows && selected) r += "<span class=\"arrow\">&gt;</span>";
  return r + "</span></div>";
}

std::string Endpoint(const std::string& host, int port, bool tls = false) {
  std::string s = host + ":" + std::to_string(port > 0 ? port : 5555);
  if (tls) s += " · TLS";
  return s;
}

} // namespace

App::~App() {
  // O documento sobrevive ao App e avisaria um ouvinte ja destruido.
  if (document_) document_->RemoveEventListener(Rml::EventId::Keydown, this, true);
  if (scan_thread_.joinable()) scan_thread_.join();
}

const char* App::T(const char* pt, const char* en) const {
  return config_.english ? en : pt;
}

int App::PortFromDigits() const {
  int p = port_digits_[0] * 10000 + port_digits_[1] * 1000 +
          port_digits_[2] * 100 + port_digits_[3] * 10 + port_digits_[4];
  if (p < 1) return 5555;
  if (p > 65535) return 65535;
  return p;
}

void App::SetPortDigits(int port) {
  port = Clamp(port > 0 ? port : 5555, 1, 65535);
  port_digits_[0] = (port / 10000) % 10;
  port_digits_[1] = (port / 1000) % 10;
  port_digits_[2] = (port / 100) % 10;
  port_digits_[3] = (port / 10) % 10;
  port_digits_[4] = port % 10;
}

bool App::Initialize(Rml::Context* context, const std::string& dir) {
  dir_ = dir;
  config_.Load(dir);
  saved_online_.assign(config_.headsets.size(), false);
  if (!(document_ = context->LoadDocument(dir + "/assets/main.rml"))) return false;
  document_->AddEventListener(Rml::EventId::Keydown, this, true);
  document_->Show();
  Scan();
  return true;
}

void App::Scan() {
  if (scanning_.exchange(true)) return;
  if (scan_thread_.joinable()) scan_thread_.join();

  std::vector<ProbeTarget> targets;
  for (const auto& h : config_.headsets) {
    if (!h.host.empty()) targets.push_back({h.host, h.port});
  }

  scan_thread_ = std::thread([this, targets = std::move(targets)] {
    auto found = DiscoverHeadsets(targets);
    std::lock_guard<std::mutex> lock(scan_mutex_);
    scan_result_ = std::move(found);
    scan_done_ = true;
  });
  dirty_ = true;
}

void App::Connect(const std::string& host, int port, bool tls,
                  const std::string& name, const std::string& serial,
                  const std::string& service) {
  port = Clamp(port > 0 ? port : 5555, 1, 65535);
  config_.stream.host = host;
  config_.stream.port = port;
  active_name_ = name;
  active_serial_ = serial;
  active_service_ = service;
  active_tls_ = tls;
  saved_this_session_ = false;
  config_.Save(dir_);

  screen_ = Screen::Watch;
  show_stats_ = false;
  seen_state_ = Session::State::Idle;
  session_.Start(config_.stream, dir_);
  dirty_ = true;
}

void App::OpenIpEditor(const std::string& host, int port, int edit_idx) {
  ip_[0] = 192; ip_[1] = 168; ip_[2] = 1; ip_[3] = 100;
  if (!host.empty()) {
    sscanf(host.c_str(), "%d.%d.%d.%d", &ip_[0], &ip_[1], &ip_[2], &ip_[3]);
    for (int i = 0; i < 4; i++) ip_[i] = Clamp(ip_[i], 0, 255);
  }
  SetPortDigits(port > 0 ? port : 5555);
  edit_headset_idx_ = edit_idx;
  confirm_forget_ = false;
  screen_ = Screen::Ip;
  sel_ = edit_idx >= 0 ? 4 : 3; // editando headset: vai direto na porta
  dirty_ = true;
}

void App::SaveActiveHeadset() {
  if (saved_this_session_) return;
  saved_this_session_ = true;

  Session::DeviceInfo info = session_.device_info();
  SavedHeadset h;
  h.host = config_.stream.host;
  h.port = config_.stream.port;
  h.tls = info.tls || active_tls_;
  h.name = !info.model.empty() ? info.model
         : !active_name_.empty() ? active_name_
                                 : "Quest";
  h.serial = !info.serial.empty() ? info.serial : active_serial_;
  h.service = active_service_;

  config_.UpsertHeadset(h, true);
  config_.Save(dir_);
  saved_online_.assign(config_.headsets.size(), false);
  if (!saved_online_.empty()) saved_online_[0] = true;
}

bool App::Update() {
  double now = SDL_GetTicks() / 1000.0;

  if (scan_done_.exchange(false)) {
    std::vector<DiscoveredHeadset> found;
    {
      std::lock_guard<std::mutex> lock(scan_mutex_);
      found = std::move(scan_result_);
    }

    // Recarrega headsets.conf caso o script de PC tenha registrado via HTTP.
    Config disk;
    disk.Load(dir_);
    for (const auto& h : disk.headsets) {
      if (config_.FindHeadset(h.serial, h.service, h.host, h.port) < 0)
        config_.UpsertHeadset(h, false);
    }

    saved_online_.assign(config_.headsets.size(), false);
    discovered_new_.clear();
    bool config_changed = false;

    for (const auto& d : found) {
      int idx = config_.FindHeadset("", d.service, d.host, d.port);
      if (idx >= 0) {
        SavedHeadset& s = config_.headsets[size_t(idx)];
        bool was_online = saved_online_[size_t(idx)];
        // Se o headset ja respondeu em 5555 (TCP plano) e tambem via TLS,
        // prefere atualizar para a porta que bate com o modo dele (ou a 1a).
        if (!was_online || (s.tls == d.tls)) {
          if (s.host != d.host || s.port != d.port ||
              (!d.service.empty() && s.service != d.service)) {
            s.host = d.host;
            s.port = d.port;
            s.tls = d.tls;
            if (!d.service.empty()) s.service = d.service;
            config_changed = true;
          }
          saved_online_[size_t(idx)] = true;
        }
      } else {
        discovered_new_.push_back(d);
      }
    }

    if (config_changed) config_.Save(dir_);
    scanning_ = false;
    fprintf(stderr, "[visor] busca achou %d endpoint(s) (%d novo(s))\n",
            int(found.size()), int(discovered_new_.size()));

    bool should_auto = first_scan_ && config_.auto_connect &&
                       screen_ == Screen::Home && !config_.headsets.empty() &&
                       saved_online_[0];
    first_scan_ = false;

    if (should_auto) {
      const SavedHeadset& h = config_.headsets[0];
      Connect(h.host, h.port, h.tls, h.name, h.serial, h.service);
    } else if (screen_ == Screen::Home) {
      int total = int(config_.headsets.size() + discovered_new_.size()) + 3;
      sel_ = Clamp(sel_, 0, total - 1);
    }
    dirty_ = true;
  }

  if (screen_ == Screen::Watch) {
    Session::State st = session_.state();
    if (st != seen_state_) {
      seen_state_ = st;
      fprintf(stderr, "[visor] estado %d %s\n", int(st), session_.error().c_str());
      if (st == Session::State::Starting || st == Session::State::Streaming) {
        SaveActiveHeadset();
      }
      dirty_ = true;
    }
    if (show_stats_ && now >= stats_at_) {
      stats_at_ = now + 1;
      dirty_ = true;
    }
    if (restart_at_ && now >= restart_at_) {
      restart_at_ = 0;
      config_.Save(dir_);
      session_.Start(config_.stream, dir_);
    }
  }

  if (dirty_) Rebuild();
  return !quit_;
}

void App::RenderVideo(SDL_Renderer* renderer, int w, int h) {
  if (screen_ == Screen::Watch) session_.Render(renderer, w, h);
}

// ---- RML ---------------------------------------------------------------

void App::Rebuild() {
  dirty_ = false;
  const char* cls = "home";
  std::string rml;
  switch (screen_) {
  case Screen::Home: rml = HomeRml(); break;
  case Screen::Ip: rml = IpRml(); cls = "ip"; break;
  case Screen::Settings: rml = SettingsRml(); cls = "settings"; break;
  case Screen::Watch: rml = WatchRml(); cls = "watch"; break;
  }
  document_->SetClassNames(cls);
  document_->GetElementById("root")->SetInnerRML(rml);
}

std::string App::HomeRml() {
  std::string r = "<div class=\"brand\"><img src=\"logo.png\"/><div>"
                  "<h1>Visor</h1><p class=\"tagline\">";
  r += T("Seu Quest na TV, direto pelo PS5", "Your Quest on the TV, straight from the PS5");
  r += "</p></div></div><div class=\"list home-list\">";

  int i = 0;
  bool any_online = !discovered_new_.empty();

  // 1. Headsets vinculados
  if (!config_.headsets.empty()) {
    r += "<p class=\"eyebrow\">";
    r += T("Meus headsets", "My headsets");
    r += "</p>";
    for (size_t k = 0; k < config_.headsets.size(); k++) {
      const SavedHeadset& h = config_.headsets[k];
      bool online = k < saved_online_.size() && saved_online_[k];
      if (online) any_online = true;
      std::string title = EscapeRml(h.name.empty() ? "Quest" : h.name);
      if (scanning_)
        title += Badge("muted", T("Verificando…", "Checking…"));
      else if (online)
        title += Badge("online", T("Pronto", "Ready"));
      else
        title += Badge("offline", "Offline");
      r += Row(sel_ == i++, title, EscapeRml(Endpoint(h.host, h.port, h.tls)));
    }
  }

  // 2. Novos encontrados na rede (mDNS / Auto-ADB / 5555)
  if (!discovered_new_.empty() || config_.headsets.empty()) {
    r += "<p class=\"eyebrow\">";
    if (scanning_)
      r += T("Procurando headsets na rede…", "Looking for headsets on the network…");
    else if (discovered_new_.empty())
      r += T("Nenhum headset encontrado", "No headset found");
    else
      r += T("Encontrados na rede", "Found on network");
    r += "</p>";
    for (const auto& d : discovered_new_) {
      std::string title = d.tls ? "Quest (Auto-ADB)" : "Quest";
      title += Badge("online", T("Novo", "New"));
      r += Row(sel_ == i++, title, EscapeRml(Endpoint(d.host, d.port, d.tls)));
    }
  }

  // 3. Acoes
  r += "<div class=\"actions\">";
  r += Row(sel_ == i,
           scanning_ ? T("Procurando na rede…", "Searching network…")
                     : T("Procurar na rede", "Search network"),
           "");
  r += Row(sel_ == i + 1, T("Conectar por IP e porta", "Connect by IP &amp; port"), "");
  r += Row(sel_ == i + 2, T("Ajustes", "Settings"), "");
  r += "</div></div>";

  if (!any_online && !scanning_) {
    r += "<p class=\"help\">";
    r += T("Ative o Auto-ADB / Depuração sem fio no Quest ou rode visor-prep no PC "
           "com o cabo USB. Para outra porta, use Conectar por IP e porta.",
           "Enable Auto-ADB / Wireless Debugging on the Quest or run visor-prep on PC "
           "over USB. For a custom port, use Connect by IP &amp; port.");
    r += "</p>";
  }

  r += "<div class=\"footer\">" + Key("X", T("Selecionar", "Select"));
  if (sel_ < int(config_.headsets.size()))
    r += Key(T("Quadrado", "Square"), T("Editar / Esquecer", "Edit / Forget"));
  r += Key("O", T("Sair", "Quit")) + "</div>";
  return r;
}

std::string App::IpRml() {
  std::string r = "<div class=\"card ip-card\"><h2>";
  if (edit_headset_idx_ >= 0 && edit_headset_idx_ < int(config_.headsets.size())) {
    const std::string& nm = config_.headsets[size_t(edit_headset_idx_)].name;
    r += EscapeRml(nm.empty() ? T("Editar headset", "Edit headset") : nm);
  } else {
    r += T("IP e porta do headset", "Headset IP &amp; port");
  }
  r += "</h2><div class=\"octets\">";
  for (int i = 0; i < 4; i++) {
    r += sel_ == i ? "<span class=\"octet selected\">" : "<span class=\"octet\">";
    r += std::to_string(ip_[i]) + "</span>";
    if (i < 3) r += "<span class=\"dot\">.</span>";
  }
  r += "</div><div class=\"port-block\"><span class=\"port-label\">";
  r += T("Porta", "Port");
  r += "</span><span class=\"colon\">:</span>";
  for (int i = 0; i < 5; i++) {
    r += sel_ == 4 + i ? "<span class=\"digit selected\">" : "<span class=\"digit\">";
    r += std::to_string(port_digits_[i]) + "</span>";
  }
  r += "</div><p class=\"help\">";
  if (confirm_forget_) {
    r += T("Aperte Quadrado de novo para remover este headset da lista.",
           "Press Square again to remove this headset from your list.");
  } else {
    r += T("No Quest: Configurações, Wi-Fi (IP) ou Depuração sem fio / Auto-ADB (porta).",
           "On Quest: Settings, Wi-Fi (IP) or Wireless Debugging / Auto-ADB (port).");
  }
  r += "</p></div><div class=\"footer\">" +
       Key(T("Direcional", "D-pad"), T("Alterar", "Change")) +
       Key("L1 R1", "10") +
       Key(T("Triângulo", "Triangle"), "5555");
  if (edit_headset_idx_ >= 0)
    r += Key(T("Quadrado", "Square"),
             confirm_forget_ ? T("Confirmar", "Confirm") : T("Esquecer", "Forget"));
  r += Key("X", T("Conectar", "Connect")) +
       Key("O", T("Voltar", "Back")) + "</div>";
  return r;
}

std::string App::SettingsRml() {
  const StreamSettings& s = config_.stream;
  int preset = PresetOf(s);
  const char* eyes[] = {T("Esquerdo", "Left"), T("Direito", "Right"),
                        T("Os dois", "Both")};
  const char* zooms[] = {T("Aberto", "Wide"), T("Médio", "Medium"),
                         T("Fechado", "Tight")};
  std::string values[kSettingsRows] = {
    preset < 0 ? T("Personalizada", "Custom")
               : T(kPresets[preset].pt, kPresets[preset].en),
    std::to_string(s.max_size) + " px",
    std::to_string(s.bitrate_mbps) + " Mbps",
    std::to_string(s.fps) + " fps",
    s.hevc ? "H.265" : "H.264",
    eyes[s.eye],
    zooms[s.zoom],
    std::to_string(s.offset_x),
    std::to_string(s.offset_y),
    std::to_string(s.angle) + "°",
    config_.auto_connect ? T("Ao abrir", "On startup") : T("Desligada", "Off"),
    config_.english ? "English" : "Português",
  };
  const char* titles[kSettingsRows] = {
    T("Qualidade", "Quality"), T("Resolução", "Resolution"), "Bitrate",
    T("Quadros por segundo", "Frame rate"), "Codec", T("Olho", "Eye"), "Zoom",
    T("Ajuste horizontal", "Horizontal offset"),
    T("Ajuste vertical", "Vertical offset"), T("Inclinação", "Tilt"),
    T("Conexão automática", "Auto-connect"),
    T("Idioma", "Language"),
  };

  std::string r = "<h2 class=\"page\">";
  r += T("Ajustes", "Settings");
  r += "</h2><div class=\"list tight\">";
  for (int i = 0; i < kSettingsRows; i++)
    r += Row(sel_ == i, titles[i], values[i], true);
  r += "</div><div class=\"footer\">" +
       Key(T("Direcional", "D-pad"), T("Alterar", "Change")) +
       Key("O", T("Voltar", "Back")) + "</div>";
  return r;
}

std::string App::WatchRml() {
  std::string r;
  Session::State st = session_.state();

  if (st == Session::State::Streaming) {
    if (!show_stats_) return r;
    Session::Stats stats = session_.stats();
    char buf[160];
    snprintf(buf, sizeof(buf), "%dx%d &nbsp; %.0f fps &nbsp; %.1f Mbps",
             stats.width, stats.height, stats.fps, stats.mbps);
    r = std::string("<div class=\"stats\">") + buf + "</div>";
    r += "<div class=\"footer\">";
    if (config_.stream.eye < 2)
      r += Key(T("Direcional", "D-pad"), T("Enquadrar", "Reframe")) +
           Key("L1 R1", "Zoom");
    r += Key("OPTIONS", T("Ocultar", "Hide")) + Key("O", T("Parar", "Stop")) +
         "</div>";
    return r;
  }

  std::string ep = EscapeRml(Endpoint(config_.stream.host, config_.stream.port));
  r = "<div class=\"card\"><h2>";
  if (st == Session::State::Failed) {
    adb_err_code_t code = session_.error_code();
    r += T("Não deu para conectar", "Could not connect");
    r += "</h2><p class=\"help\">";
    switch (code) {
    case ADB_ERR_CONNECT_REFUSED:
      r += T("A porta está fechada em ", "Port is closed on ") + ep + ". " +
           T("Ative o Auto-ADB no Quest, rode visor-prep no PC ou mude a porta.",
             "Enable Auto-ADB on Quest, run visor-prep on PC, or change the port.");
      break;
    case ADB_ERR_CONNECT_TIMEOUT:
      r += T("Sem resposta de ", "No response from ") + ep + ". " +
           T("Confira se o Quest está acordado, no mesmo Wi-Fi e se o IP não mudou.",
             "Check that the Quest is awake, on the same Wi-Fi, and has the right IP.");
      break;
    case ADB_ERR_TLS_UNPAIRED:
      r += T("O Quest recusou a chave TLS em ", "Quest rejected TLS key on ") + ep + ". " +
           T("Rode visor-prep no PC (porta 5555) para preparar ou autorize este PS5 primeiro.",
             "Run visor-prep on PC (port 5555) or authorize this PS5 first.");
      break;
    case ADB_ERR_PROTOCOL:
      r += ep + T(" não respondeu como ADB. Confira se a porta está correta.",
                  " did not respond as ADB. Check the port number.");
      break;
    case ADB_ERR_DISCONNECTED:
      r += T("Conexão encerrada pelo headset. Se o Quest entrou em repouso, coloque na cabeça e tente de novo.",
             "Connection closed by the headset. If the Quest went to sleep, put it back on and retry.");
      break;
    default:
      r += EscapeRml(session_.error());
      break;
    }
    r += "</p></div><div class=\"footer\">" +
         Key("X", T("Tentar de novo", "Try again")) +
         Key(T("Quadrado", "Square"), T("Editar IP / porta", "Edit IP / port")) +
         Key("O", T("Voltar", "Back")) + "</div>";
    return r;
  }
  if (st == Session::State::WaitingAuth) {
    r += T("Coloque o headset", "Put the headset on");
    r += "</h2><p class=\"help\">";
    r += T("Aceite o aviso de depuração USB e marque Sempre permitir.",
           "Accept the USB debugging prompt and tick Always allow.");
  } else {
    r += st == Session::State::Starting
             ? T("Iniciando a transmissão…", "Starting the stream…")
             : T("Conectando…", "Connecting…");
    r += "</h2><p class=\"help\">" + ep;
  }
  r += "</p></div><div class=\"footer\">" + Key("O", T("Cancelar", "Cancel")) +
       "</div>";
  return r;
}

// ---- Teclas ------------------------------------------------------------

void App::ProcessEvent(Rml::Event& event) {
  int key = event.GetParameter<int>("key_identifier", 0);
  switch (screen_) {
  case Screen::Home: KeyHome(key); break;
  case Screen::Ip: KeyIp(key); break;
  case Screen::Settings: KeySettings(key); break;
  case Screen::Watch: KeyWatch(key); break;
  }
  dirty_ = true;
  event.StopPropagation();
}

void App::KeyHome(int key) {
  int saved_n = int(config_.headsets.size());
  int new_n = int(discovered_new_.size());
  int total_devs = saved_n + new_n;

  switch (key) {
  case Rml::Input::KI_UP: sel_ = Clamp(sel_ - 1, 0, total_devs + 2); break;
  case Rml::Input::KI_DOWN: sel_ = Clamp(sel_ + 1, 0, total_devs + 2); break;
  case Rml::Input::KI_ESCAPE: quit_ = true; break;
  case Rml::Input::KI_TAB: // Quadrado: editar/esquecer headset salvo
    if (sel_ < saved_n) {
      const SavedHeadset& h = config_.headsets[size_t(sel_)];
      OpenIpEditor(h.host, h.port, sel_);
    }
    break;
  case Rml::Input::KI_RETURN:
    if (sel_ < saved_n) {
      const SavedHeadset& h = config_.headsets[size_t(sel_)];
      Connect(h.host, h.port, h.tls, h.name, h.serial, h.service);
    } else if (sel_ < total_devs) {
      const DiscoveredHeadset& d = discovered_new_[size_t(sel_ - saved_n)];
      Connect(d.host, d.port, d.tls, "", "", d.service);
    } else if (sel_ == total_devs) {
      Scan();
    } else if (sel_ == total_devs + 1) {
      OpenIpEditor(config_.stream.host, config_.stream.port, -1);
    } else {
      screen_ = Screen::Settings;
      sel_ = 0;
    }
    break;
  }
}

void App::KeyIp(int key) {
  if (key != Rml::Input::KI_TAB) confirm_forget_ = false;

  switch (key) {
  case Rml::Input::KI_LEFT: sel_ = Clamp(sel_ - 1, 0, 8); break;
  case Rml::Input::KI_RIGHT: sel_ = Clamp(sel_ + 1, 0, 8); break;
  case Rml::Input::KI_UP:
    if (sel_ < 4) ip_[sel_] = Clamp(ip_[sel_] + 1, 0, 255);
    else port_digits_[sel_ - 4] = (port_digits_[sel_ - 4] + 1) % 10;
    break;
  case Rml::Input::KI_DOWN:
    if (sel_ < 4) ip_[sel_] = Clamp(ip_[sel_] - 1, 0, 255);
    else port_digits_[sel_ - 4] = (port_digits_[sel_ - 4] + 9) % 10;
    break;
  case Rml::Input::KI_NEXT: // R1: +10 no octeto ou pula pra porta
    if (sel_ < 4) ip_[sel_] = Clamp(ip_[sel_] + 10, 0, 255);
    else SetPortDigits(Clamp(PortFromDigits() + 10, 1, 65535));
    break;
  case Rml::Input::KI_PRIOR: // L1: -10
    if (sel_ < 4) ip_[sel_] = Clamp(ip_[sel_] - 10, 0, 255);
    else SetPortDigits(Clamp(PortFromDigits() - 10, 1, 65535));
    break;
  case Rml::Input::KI_DELETE: // Triangulo: volta porta para 5555
    SetPortDigits(5555);
    break;
  case Rml::Input::KI_TAB: // Quadrado: esquecer headset (2 toques)
    if (edit_headset_idx_ >= 0 && edit_headset_idx_ < int(config_.headsets.size())) {
      if (!confirm_forget_) {
        confirm_forget_ = true;
      } else {
        config_.RemoveHeadset(size_t(edit_headset_idx_));
        config_.Save(dir_);
        saved_online_.assign(config_.headsets.size(), false);
        edit_headset_idx_ = -1;
        confirm_forget_ = false;
        screen_ = Screen::Home;
        sel_ = 0;
        Scan();
      }
    }
    break;
  case Rml::Input::KI_ESCAPE:
    edit_headset_idx_ = -1;
    screen_ = Screen::Home;
    sel_ = 0;
    break;
  case Rml::Input::KI_RETURN: {
    char host[32];
    snprintf(host, sizeof(host), "%d.%d.%d.%d", ip_[0], ip_[1], ip_[2], ip_[3]);
    int port = PortFromDigits();
    std::string name, serial, service;
    if (edit_headset_idx_ >= 0 && edit_headset_idx_ < int(config_.headsets.size())) {
      SavedHeadset& h = config_.headsets[size_t(edit_headset_idx_)];
      h.host = host;
      h.port = port;
      name = h.name;
      serial = h.serial;
      service = h.service;
      config_.Save(dir_);
    }
    edit_headset_idx_ = -1;
    Connect(host, port, false, name, serial, service);
    break;
  }
  }
}

void App::ChangeSetting(int row, int dir) {
  StreamSettings& s = config_.stream;
  switch (row) {
  case 0: {
    int p = Clamp(PresetOf(s) < 0 ? 2 : PresetOf(s) + dir, 0, 3);
    s.max_size = kPresets[p].size;
    s.bitrate_mbps = kPresets[p].mbps;
    s.fps = kPresets[p].fps;
    break;
  }
  case 1: s.max_size = Step(kSizes, 4, s.max_size, dir); break;
  case 2: s.bitrate_mbps = Clamp(s.bitrate_mbps + dir * 2, 2, 50); break;
  case 3: s.fps = Step(kFps, 4, s.fps, dir); break;
  case 4: s.hevc = !s.hevc; break;
  case 5: s.eye = Clamp(s.eye + dir, 0, 2); break;
  case 6: s.zoom = Clamp(s.zoom + dir, 0, 2); break;
  case 7: s.offset_x = Clamp(s.offset_x + dir * kNudge, -400, 400); break;
  case 8: s.offset_y = Clamp(s.offset_y + dir * kNudge, -400, 400); break;
  case 9: s.angle = Clamp(s.angle + dir, -45, 45); break;
  case 10: config_.auto_connect = !config_.auto_connect; break;
  case 11: config_.english = !config_.english; break;
  }
}

void App::KeySettings(int key) {
  switch (key) {
  case Rml::Input::KI_UP: sel_ = Clamp(sel_ - 1, 0, kSettingsRows - 1); break;
  case Rml::Input::KI_DOWN: sel_ = Clamp(sel_ + 1, 0, kSettingsRows - 1); break;
  case Rml::Input::KI_LEFT: ChangeSetting(sel_, -1); break;
  case Rml::Input::KI_RIGHT:
  case Rml::Input::KI_RETURN: ChangeSetting(sel_, 1); break;
  case Rml::Input::KI_ESCAPE:
    config_.Save(dir_);
    screen_ = Screen::Home;
    sel_ = 0;
    break;
  }
}

void App::KeyWatch(int key) {
  Session::State st = session_.state();
  if (key == Rml::Input::KI_ESCAPE) {
    session_.Stop();
    restart_at_ = 0;
    config_.Save(dir_);
    screen_ = Screen::Home;
    sel_ = 0;
    return;
  }
  if (st == Session::State::Failed) {
    if (key == Rml::Input::KI_RETURN) {
      session_.Start(config_.stream, dir_);
      return;
    }
    if (key == Rml::Input::KI_TAB) {
      int idx = config_.FindHeadset(active_serial_, active_service_,
                                    config_.stream.host, config_.stream.port);
      OpenIpEditor(config_.stream.host, config_.stream.port, idx);
      return;
    }
  }
  if (st != Session::State::Streaming) return;
  if (key == Rml::Input::KI_APPS || key == Rml::Input::KI_INSERT) {
    show_stats_ = !show_stats_;
    return;
  }

  // Enquadramento ao vivo: o recorte e feito no headset, entao cada mudanca
  // reinicia a transmissao. O atraso junta varios toques num reinicio so.
  StreamSettings& s = config_.stream;
  if (s.eye == 2) return;
  StreamSettings before = s;
  switch (key) {
  case Rml::Input::KI_LEFT: ChangeSetting(7, -1); break;
  case Rml::Input::KI_RIGHT: ChangeSetting(7, 1); break;
  case Rml::Input::KI_UP: ChangeSetting(8, -1); break;
  case Rml::Input::KI_DOWN: ChangeSetting(8, 1); break;
  case Rml::Input::KI_PRIOR: ChangeSetting(6, -1); break;
  case Rml::Input::KI_NEXT: ChangeSetting(6, 1); break;
  }
  if (s.offset_x != before.offset_x || s.offset_y != before.offset_y ||
      s.zoom != before.zoom)
    restart_at_ = SDL_GetTicks() / 1000.0 + 0.5;
}
