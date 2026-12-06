/* visor.elf: o payload que o usuario manda para o PS5. Fica residente e
 *   1. extrai o app e os arquivos dele (embutidos aqui) em /data/visor;
 *   2. registra o titulo "Visor" na tela inicial, como um jogo;
 *   3. quando o sistema inicia esse titulo, troca o processo pelo app.
 *
 * O titulo e o "fake app" do loader do websrv (third_party/websrv): uma pasta
 * em /system_ex/app com um eboot da Sony. O que aparece na tela inicial e o
 * registro dele em /user/app, no mesmo formato que o Shadow Mount usa. */

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <ps5/kernel.h>

#include "hbldr.h"

#define DIR "/data/visor"
#define PORT 8744
#define TITLE_ID "VISR00002" /* o mesmo de third_party/websrv/hbldr.c */
#define TILE_DIR "/user/app/" TITLE_ID
#define OLD_TILE "VISR00001" /* atalho web das versoes 0.2.x */

int sceUserServiceInitialize(void*);
int sceAppInstUtilInitialize(void);
int sceAppInstUtilTerminate(void);
int sceAppInstUtilAppInstallAll(void*);
int sceAppInstUtilAppUnInstall(const char* title_id);
int sceKernelSendNotificationRequest(int, void*, size_t, int);

/* Os caminhos sao relativos a raiz do repo e a pasta de build (-I no CMake). */
#define EMBED(sym, file)                                         \
  __asm__(".section .rodata\n" #sym ":\n.incbin \"" file "\"\n"  \
          #sym "_end:\n.previous\n");                            \
  extern const uint8_t sym[], sym##_end[]

EMBED(e_app, "visor-app.elf");
EMBED(e_rml, "assets/main.rml");
EMBED(e_rcss, "assets/visor.rcss");
EMBED(e_logo, "assets/logo.png");
EMBED(e_scrcpy, "assets/scrcpy-server");
EMBED(e_font, "fonts/LatoLatin-Regular.ttf");
EMBED(e_fontb, "fonts/LatoLatin-Bold.ttf");
EMBED(e_icon, "sce_sys/icon0.png");

static int write_file(const char* path, const uint8_t* from, const uint8_t* to) {
  int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0755);
  int ok = fd >= 0 && write(fd, from, to - from) == to - from;
  if (fd >= 0) close(fd);
  if (!ok) printf("[visor] nao consegui gravar %s\n", path);
  return ok ? 0 : -1;
}

/* Usada tambem pelo loader do websrv. */
uint8_t* fs_readfile(const char* path, size_t* size) {
  struct stat st;
  uint8_t* buf = 0;
  int fd = open(path, O_RDONLY);
  if (fd >= 0 && !fstat(fd, &st) && (buf = malloc(st.st_size)) &&
      read(fd, buf, st.st_size) != st.st_size) {
    free(buf);
    buf = 0;
  }
  if (fd >= 0) close(fd);
  if (buf && size) *size = st.st_size;
  return buf;
}

static void notify(const char* msg) {
  struct {
    char unused[45];
    char message[3075];
  } req = {0};
  strncpy(req.message, msg, sizeof(req.message) - 1);
  sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static int extract(void) {
  mkdir(DIR, 0755);
  mkdir(DIR "/assets", 0755);
  mkdir(DIR "/fonts", 0755);
  return write_file(DIR "/visor-app.elf", e_app, e_app_end) |
         write_file(DIR "/assets/main.rml", e_rml, e_rml_end) |
         write_file(DIR "/assets/visor.rcss", e_rcss, e_rcss_end) |
         write_file(DIR "/assets/logo.png", e_logo, e_logo_end) |
         write_file(DIR "/assets/scrcpy-server", e_scrcpy, e_scrcpy_end) |
         write_file(DIR "/fonts/LatoLatin-Regular.ttf", e_font, e_font_end) |
         write_file(DIR "/fonts/LatoLatin-Bold.ttf", e_fontb, e_fontb_end);
}

/* Registra o titulo na tela inicial: /user/app/<TITLE>/sce_sys com o mesmo
 * param.json do fake app. applicationDrmType "standard" e o que evita o
 * cadeado no icone. */
static void install_tile(void) {
  size_t size = 0, had = 0;
  uint8_t* want = fs_readfile("/system_ex/app/" TITLE_ID "/sce_sys/param.json", &size);
  uint8_t* have = fs_readfile(TILE_DIR "/sce_sys/param.json", &had);
  int same = want && have && size == had && !memcmp(want, have, size);
  struct stat st;
  int old = !stat("/user/app/" OLD_TILE, &st), err;

  free(have);
  if (!want || (same && !old)) return free(want); /* nada a fazer */

  if ((err = sceAppInstUtilInitialize())) {
    printf("[visor] sceAppInstUtilInitialize: 0x%08x\n", err);
    return free(want);
  }
  if (old)
    printf("[visor] atalho antigo removido: 0x%08x\n",
           sceAppInstUtilAppUnInstall(OLD_TILE));
  if (!same) {
    /* Sem isto um registro anterior fica com os dados velhos. */
    if (had) sceAppInstUtilAppUnInstall(TITLE_ID);
    mkdir(TILE_DIR, 0755);
    mkdir(TILE_DIR "/sce_sys", 0755);
    if (!write_file(TILE_DIR "/sce_sys/icon0.png", e_icon, e_icon_end) &&
        !write_file(TILE_DIR "/sce_sys/param.json", want, want + size))
      printf("[visor] icone registrado: 0x%08x\n", sceAppInstUtilAppInstallAll(0));
  }
  sceAppInstUtilTerminate();
  free(want);
}

/* ---- Registro remoto de headset (usado pelo script tools/visor-prep) --- */

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void url_decode(const char* src, size_t slen, char* dst, size_t dcap) {
  size_t i = 0, o = 0;
  while (i < slen && o + 1 < dcap) {
    char c = src[i++];
    if (c == '+') {
      c = ' ';
    } else if (c == '%' && i + 1 < slen) {
      int hi = hex_val(src[i]), lo = hex_val(src[i + 1]);
      if (hi >= 0 && lo >= 0) {
        c = (char)((hi << 4) | lo);
        i += 2;
      }
    }
    if (c == '|' || c == '\r' || c == '\n') continue;
    dst[o++] = c;
  }
  dst[o] = 0;
}

static int query_param(const char* query, const char* key, char* out, size_t cap) {
  size_t klen = strlen(key);
  const char* p = query;
  out[0] = 0;
  while (p && *p) {
    const char* amp = strchr(p, '&');
    size_t seg = amp ? (size_t)(amp - p) : strlen(p);
    if (seg > klen && !strncmp(p, key, klen) && p[klen] == '=') {
      url_decode(p + klen + 1, seg - klen - 1, out, cap);
      return 1;
    }
    p = amp ? amp + 1 : 0;
  }
  return 0;
}

static int valid_ipv4(const char* host) {
  struct in_addr ia;
  return host && host[0] && inet_pton(AF_INET, host, &ia) == 1;
}

/* Grava/atualiza o headset no topo de /data/visor/headsets.conf. */
static int register_headset(const char* query) {
  char host[64], port_s[16], tls_s[8], name[96], serial[96];
  if (!query_param(query, "host", host, sizeof(host)) || !valid_ipv4(host))
    return -1;
  int port = 5555;
  if (query_param(query, "port", port_s, sizeof(port_s))) {
    int p = atoi(port_s);
    if (p >= 1 && p <= 65535) port = p;
  }
  int tls = 0;
  if (query_param(query, "tls", tls_s, sizeof(tls_s))) tls = atoi(tls_s) != 0;
  if (!query_param(query, "name", name, sizeof(name)) || !name[0])
    strncpy(name, "Quest", sizeof(name) - 1);
  query_param(query, "serial", serial, sizeof(serial));

  char kept[7][512];
  int kept_n = 0;
  FILE* in = fopen(DIR "/headsets.conf", "r");
  if (in) {
    char line[512];
    while (kept_n < 7 && fgets(line, sizeof(line), in)) {
      size_t len = strlen(line);
      while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        line[--len] = 0;
      if (!len || line[0] == '#') continue;
      /* Remove duplicata pelo mesmo IP ou mesmo serial. */
      char* bar = strchr(line, '|');
      int same_host = bar && (size_t)(bar - line) == strlen(host) &&
                      !strncmp(line, host, (size_t)(bar - line));
      int same_serial = serial[0] && strstr(line, serial) != 0;
      if (same_host || same_serial) continue;
      strncpy(kept[kept_n], line, sizeof(kept[kept_n]) - 1);
      kept[kept_n][sizeof(kept[kept_n]) - 1] = 0;
      kept_n++;
    }
    fclose(in);
  }

  FILE* out = fopen(DIR "/headsets.conf", "w");
  if (!out) return -1;
  fprintf(out, "%s|%d|%d|%s|%s|\n", host, port, tls, name, serial);
  for (int i = 0; i < kept_n; i++) fprintf(out, "%s\n", kept[i]);
  fclose(out);

  char msg[256];
  snprintf(msg, sizeof(msg), "Visor: %s pronto em %s:%d", name, host, port);
  notify(msg);
  printf("[visor] headset registrado via HTTP: %s (%s:%d)\n", name, host, port);
  return 0;
}

/* Servidor HTTP minimo:
 *   /quit        encerra esta copia (a proxima manda isso ao subir)
 *   /status      responde "visor-ok" (usado pelo visor-prep para achar o PS5)
 *   /register?.. salva um headset vinculado em /data/visor/headsets.conf
 *   /            abre o app na TV */
static void* serve(void* arg) {
  int srv = (int)(intptr_t)arg, fd, n;
  char req[1024];
  while ((fd = accept(srv, 0, 0)) >= 0) {
    n = recv(fd, req, sizeof(req) - 1, 0);
    req[n > 0 ? n : 0] = 0;
    if (!strncmp(req, "GET /quit ", 10)) exit(0);
    if (!strncmp(req, "GET /status ", 12)) {
      const char* resp = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nvisor-ok\n";
      send(fd, resp, strlen(resp), 0);
      close(fd);
      continue;
    }
    if (!strncmp(req, "GET /register?", 14)) {
      char* q = req + 14;
      char* sp = strchr(q, ' ');
      if (sp) *sp = 0;
      if (register_headset(q) == 0) {
        const char* resp = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nregistered\n";
        send(fd, resp, strlen(resp), 0);
      } else {
        const char* resp = "HTTP/1.0 400 Bad Request\r\nContent-Type: text/plain\r\n\r\ninvalid\n";
        send(fd, resp, strlen(resp), 0);
      }
      close(fd);
      continue;
    }
    send(fd, "HTTP/1.0 200 OK\r\n\r\n", 19, 0);
    close(fd);
    if (!strncmp(req, "GET / ", 6)) hbldr_start();
  }
  return 0;
}

static int local_socket(struct sockaddr_in* sa) {
  int on = 1, fd = socket(AF_INET, SOCK_STREAM, 0);
  memset(sa, 0, sizeof(*sa));
  sa->sin_family = AF_INET;
  sa->sin_port = htons(PORT);
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  return fd;
}

int main(void) {
  struct sockaddr_in sa;
  pthread_t thread;
  char req[16];
  int srv, fd, n;

  signal(SIGPIPE, SIG_IGN);

  /* Uma copia antiga ainda rodando? Manda sair para liberar a porta. */
  fd = local_socket(&sa);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (!connect(fd, (struct sockaddr*)&sa, sizeof(sa))) {
    send(fd, "GET /quit \r\n\r\n", 14, 0);
    recv(fd, req, sizeof(req), 0); /* espera ela fechar */
  }
  close(fd);

  mkdir(DIR, 0755);
  if ((fd = open(DIR "/visor.log", O_CREAT | O_WRONLY | O_TRUNC, 0644)) >= 0) {
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
  }
  setvbuf(stdout, 0, _IONBF, 0);

  sceUserServiceInitialize(0);
  /* Credencial de sistema, a mesma que o websrv usa para lancar apps. */
  kernel_set_ucred_authid(-1, 0x4801000000000013L);

  if (extract()) {
    notify("Visor: could not write to " DIR);
    return 1;
  }
  if (hbldr_prepare()) {
    notify("Visor: could not set up the app title");
    return 1;
  }
  install_tile();

  srv = local_socket(&sa);
  for (n = 0; bind(srv, (struct sockaddr*)&sa, sizeof(sa)); n++) {
    if (n == 20) {
      notify("Visor: port 8744 is busy");
      return 1;
    }
    usleep(250000);
  }
  listen(srv, 4);
  notify("Visor is ready.\nOpen it from the home screen.");

  pthread_create(&thread, 0, serve, (void*)(intptr_t)srv);

  hbldr_watch(DIR, DIR "/visor-app.elf", STDOUT_FILENO, 0);
  notify("Visor stopped watching for its icon.\nSend visor.elf again.");
  return 1;
}
