// Teste de ponta a ponta do nucleo, sem UI: conecta no headset, espera a
// transmissao e salva um frame.   coretest <ip[:porta]> <saida.bmp> [olho] [segundos]
#include <cstdio>
#include <cstdlib>
#include <string>

#include <SDL.h>

#include "../src/discovery.h"
#include "../src/session.h"

int main(int argc, char** argv) {
  if (argc < 3) {
    auto found = DiscoverHeadsets();
    if (found.empty()) {
      printf("nenhum headset encontrado\n");
    }
    for (auto& d : found) {
      printf("achei %s:%d (%s%s%s)\n", d.host.c_str(), d.port, d.source.c_str(),
             d.service.empty() ? "" : " ", d.service.c_str());
    }
    return 2;
  }
  StreamSettings settings;
  std::string target = argv[1];
  size_t colon = target.rfind(':');
  if (colon != std::string::npos) {
    settings.host = target.substr(0, colon);
    settings.port = atoi(target.c_str() + colon + 1);
  } else {
    settings.host = target;
  }
  if (argc > 3) settings.eye = atoi(argv[3]);
  int seconds = argc > 4 ? atoi(argv[4]) : 3;

  Session session;
  session.Start(settings, ".");

  Uint32 start = SDL_GetTicks(), streaming_at = 0;
  Session::State last = Session::State::Idle;
  for (;;) {
    Session::State st = session.state();
    if (st != last) printf("estado %d (%u ms)\n", int(st), SDL_GetTicks() - start);
    last = st;
    if (st == Session::State::Failed) {
      printf("FALHOU (%d): %s\n", int(session.error_code()), session.error().c_str());
      return 1;
    }
    if (st == Session::State::Streaming && !streaming_at) streaming_at = SDL_GetTicks();
    if (streaming_at && SDL_GetTicks() - streaming_at > Uint32(seconds) * 1000) break;
    if (SDL_GetTicks() - start > 60000) { printf("FALHOU: tempo esgotado\n"); return 1; }
    SDL_Delay(50);
  }

  Session::DeviceInfo info = session.device_info();
  Session::Stats stats = session.stats();
  printf("modelo=%s serial=%s tls=%d\n", info.model.c_str(), info.serial.c_str(),
         int(info.tls));
  printf("%dx%d %.1f fps %.1f Mbps\n", stats.width, stats.height, stats.fps, stats.mbps);

  SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, 1920, 1080, 32, SDL_PIXELFORMAT_ARGB8888);
  SDL_Renderer* renderer = SDL_CreateSoftwareRenderer(surface);
  bool drawn = session.Render(renderer, 1920, 1080);
  SDL_RenderPresent(renderer);
  SDL_SaveBMP(surface, argv[2]);
  session.Stop();
  printf(drawn && stats.fps > 10 ? "OK\n" : "FALHOU: sem imagem\n");
  return drawn && stats.fps > 10 ? 0 : 1;
}
