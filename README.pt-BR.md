<p align="center"><img src="docs/banner.png" alt="Visor: seu Quest 2 na TV, direto pelo PS5"></p>

<p align="center"><strong>Seu Meta Quest 2 na TV, direto por um PS5 desbloqueado.</strong><br>Sem PC no meio e sem instalar nada no headset.</p>

<p align="center">
  <a href="https://github.com/bps2414/visor-ps5/releases/latest"><strong>Baixar</strong></a> ·
  <a href="#instalação">Instalação</a> ·
  <a href="#controles">Controles</a> ·
  <a href="#limites">Limites</a> ·
  <a href="README.md">English</a>
</p>

<p align="center">
  <a href="https://github.com/bps2414/visor-ps5/releases/latest"><img src="https://img.shields.io/github/v/release/bps2414/visor-ps5?label=release&color=24292f" alt="Última versão"></a>
  <img src="https://img.shields.io/badge/console-PS5-24292f" alt="PS5">
  <img src="https://img.shields.io/badge/headset-Quest%202-24292f" alt="Quest 2">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-24292f" alt="Licença GPL-3.0"></a>
</p>

![Tela inicial do Visor](docs/home.png)

O Visor é um homebrew de PS5 que espelha o Quest 2 na TV. O PS5 fala com o
headset direto pelo Wi-Fi: sem PC no meio e sem instalar nada no Quest.

- Acha headsets na rede sozinho (porta 5555, portas customizadas e mDNS / Auto-ADB com TLS)
- Vincula e salva seus headsets com nome e status (e opção de conexão automática ao abrir)
- Permite digitar IP e porta livremente pelo controle
- Script de PC (`tools/visor-prep.bat` / `.ps1` / `.sh`) para preparar o Quest via USB em 1 clique e já cadastrá-lo no PS5
- Um olho só, recortado em 16:9, em vez da imagem dupla crua
- Presets de qualidade (resolução, bitrate, fps) ou valores manuais, H.264 ou H.265
- Enquadramento ao vivo pelo direcional enquanto assiste
- Atalho na tela inicial do PS5
- Português e inglês

## Requisitos

- PS5 desbloqueado com um carregador de ELF na porta 9021 (todo jailbreak atual
  tem). Mais nada: sem websrv, sem Homebrew Launcher.
- Quest 2 em modo desenvolvedor com ADB por Wi-Fi ligado. Você pode usar:
  - **Um app de Auto-ADB / Depuração sem fio** no headset (o Visor encontra via mDNS ou pela porta escolhida), **ou**
  - **O script pronto de PC** (`tools/visor-prep.bat` no Windows ou `bash tools/visor-prep.sh` no Linux/macOS): conecte o Quest via USB e rode o script — ele acha o `adb` (ou baixa se faltar), ativa a porta `5555`, testa na rede e já cadastra o headset no Visor do PS5.
  - Ou manualmente: `adb tcpip 5555`.

- PS5 e headset na mesma rede.

## Instalação

1. Baixe o `visor.elf` nas [releases](../../releases).
2. Envie para o PS5 como qualquer outro payload, por exemplo:

   ```
   socat -t 99999999 - TCP:<ip-do-ps5>:9021 < visor.elf
   ```

3. Uma notificação avisa que o Visor está pronto e o ícone **Visor** aparece
   na tela inicial. Abra por ali.

O `visor.elf` é um arquivo só: ele se extrai em `/data/visor`, cria o ícone e
fica em segundo plano para abrir o app quando o ícone é apertado. Como todo
payload, ele some quando o console reinicia: envie de novo depois do jailbreak
(ou coloque na lista de autoload do seu carregador). O ícone e os ajustes ficam.

Na primeira conexão, coloque o headset: ele pergunta se permite a depuração
USB. Marque "Sempre permitir".

## Controles

| Tela | Botão | Ação |
| --- | --- | --- |
| Menus | Direcional / X / Círculo | Mover / selecionar / voltar |
| Início | Quadrado (em headset salvo) | Editar IP/porta ou esquecer vínculo |
| IP e porta | Triângulo | Voltar porta para 5555 |
| Assistindo | Options | Mostra ou esconde os números e as dicas |
| Assistindo | Direcional | Reenquadra a imagem |
| Assistindo | L1 / R1 | Afasta / aproxima o zoom |
| Assistindo | Círculo | Para |

Reenquadrar reinicia a transmissão (cerca de um segundo), porque o recorte é
feito no headset.

## Limites

- **Sem áudio.** Capturar o som deixaria mudo quem está com o headset.
- **Só Quest 2 por enquanto.** Outros headsets têm telas diferentes e o recorte
  do olho sairia errado. "Os dois" olhos, nos ajustes, funciona em qualquer um.
- O headset precisa estar acordado (na cabeça) para transmitir.
- O ícone da tela inicial é um atalho web, então o console abre a janela do
  navegador primeiro e a deixa na frente do Visor. Aperte Círculo uma vez para
  dispensá-la.

## Como funciona

O Visor leva um cliente ADB próprio (TCP plano e TLS 1.3 via `A_STLS`) com
descoberta híbrida (mDNS + porta salva + varredura 5555). Ele conecta no
headset, envia o servidor do [scrcpy](https://github.com/Genymobile/scrcpy),
inicia com o recorte e a qualidade escolhidos e decodifica o vídeo com FFmpeg
numa textura SDL2. A interface é RmlUi.

O app é aberto como um aplicativo normal do PS5 pelo carregador de homebrew do
[websrv](https://github.com/ps5-payload-dev/websrv), embutido no `visor.elf`.

## Compilando

No Ubuntu 24.04 (WSL serve), `sudo bash tools/setup-wsl.sh` instala os
compiladores e o toolchain do
[ps5-payload-dev](https://github.com/ps5-payload-dev/pacbrew-repo). Depois:

```
bash tools/build-ps5.sh                             # dist/visor.elf
bash tools/send-elf.sh <ip-do-ps5> dist/visor.elf   # envia para o console
```

O log da última execução fica em `/data/visor/visor.log` no console.
`curl http://<ip-do-ps5>:8744/` abre o app sem pegar no controle.


Também há um build de PC para trabalhar sem o console:

```
bash tools/run-coretest.sh <ip-do-quest>   # ADB + stream + decode, salva um frame
bash tools/uishot.sh saida.bmp "down ok"   # renderiza uma tela sem monitor
```

## Licença

GPL-3.0. Componentes de terceiros estão em [NOTICE.md](NOTICE.md).

---

<p align="center">
  <a href="https://star-history.com/#bps2414/visor-ps5&Date"><img src="https://api.star-history.com/svg?repos=bps2414/visor-ps5&type=Date" alt="Histórico de estrelas" width="560"></a>
</p>

<p align="center">Se o Visor colocou o seu Quest na TV, uma ★ no repositório ajuda outras pessoas a achá-lo.</p>
