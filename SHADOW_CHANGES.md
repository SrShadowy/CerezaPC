# SHADOW_CHANGES.md — Registro de Modificações Estruturais (CerezaPC)

Este documento registra as implementações estruturais, otimizações e correções efetuadas no projeto **CerezaPC** (Linux First / Vulkan 1.3 / SDL3).

---

## 1. Lifter AArch64 SIMD & Resolução de Crashes de Execução
- **Causa Raiz do Crash**: O jogo crashava ao sair da primeira tela de loading (`0x710017b774`) devido a instruções SIMD não implementadas invocando `guest_unimpl`.
- **Instruções Traduzidas em `tools/lifter/recomp.py` e `src/runtime/rt_ext.h`**:
  - `simd-misc`: `SQXTUN` / `SQXTUN2` (saturating extract narrow assinado/não assinado), `SHLL` / `SHLL2` (shift left long).
  - `simd-i3`: `SABD` / `UABD` (absolute difference), `SHADD` / `UHADD` (halving add), `SRHADD` / `URHADD` (rounding halving add), `SQDMULH` / `SQRDMULH` (saturating doubling multiply high).
  - `simd-shift`: `SQSHRUN` / `SQSHRUN2` / `SQRSHRUN` / `SQRSHRUN2` (signed shift right unsigned saturate), `UQSHRN` / `UQSHRN2` / `UQRSHRN` / `UQRSHRN2` (unsigned shift right saturate), `SRSRA` / `URSRA` (rounding shift right and accumulate).
- **Resultado**: 100% das instruções SIMD traduzidas (cobertura total de 99,91% de todo o binário `main.elf`). Execução contínua sem crashes após o load inicial.

---

## 2. Engenharia Reversa do Decodificador Oodle Kraken (`main.elf`)
- Desmontagem e verificação exata dos ponteiros da API de streaming do Oodle Kraken embutidos no binário de Bayonetta Origins:
  - `OO_SIZE_NEEDED`: `GUEST_BASE + 0x14d730` (`OodleLZDecoder_MemorySizeNeeded`)
  - `OO_CREATE`: `GUEST_BASE + 0x14d870` (`OodleLZDecoder_Create`)
  - `OO_DESTROY`: `GUEST_BASE + 0x14da20` (`OodleLZDecoder_Destroy`)
  - `OO_DECODE_SOME`: `GUEST_BASE + 0x14da40` (`OodleLZDecoder_DecodeSome`)
- Atualizado `src/runtime/pkz_dump.c` para descompactar os 39 pacotes DAT de shaders (89 MB) em 0.1s diretamente em `cache/vk_containers2`.

---

## 3. Pré-compilação de Shaders & Eliminação de Stutter / 15 FPS
- **Resolução de Arquivo**: Configurado `src/runtime/nvn_vk_m4.c` e `boot.c` para detectar `shader_000.pkz` e o diretório de containers local `cache/vk_containers2`.
- **Startup Hold**: O primeiro boot retém no primeiro frame para compilar 8.071 módulos de shaders em paralelo utilizando todos os núcleos da CPU.
- **Cache de Pipelines**: Shaders compilados são gravados no cache Vulkan (`cache/vk/`), permitindo boots subsequentes instantâneos a 60 FPS fixos.

---

## 4. Tela de Loading / Splash com Thumbnail do Jogo (`pcmenu.c`)
- Implementada rotina `load_bmp_background` em `src/runtime/pcmenu.c` para carregar a arte oficial em alta resolução (`src/resources/thumbnail.bmp`, 1200x675) e dimensionar de forma bilinear/proporcional para qualquer resolução nativa da janela.
- Substituída a engrenagem e textos legados do jogo anterior por:
  - Banner superior estilizado: "BAYONETTA ORIGINS: CEREZA AND THE LOST DEMON".
  - Overlay de vinheta translúcida escura no terço inferior para máximo contraste e legibilidade.
  - Indicador numérico de progresso em tempo real (`%`, contagem de stages concluídos de ~8.000, tempo estimado restante ETA).
  - Barra de progresso contínua com gradiente lilás/violeta.
  - Desativação do relógio mecânico de B3 quando a thumbnail do jogo está ativa.

---

## 5. Modularização do Launcher Qt6 (`launcher/`)
- Desacoplamento da arquitetura do launcher em módulos coesos e classes especializadas:
  - `launcher/core/config.py`: Gerenciamento unificado de configurações (`ConfigManager`, `GraphicsConfig`, `ControlsConfig`).
  - `launcher/core/logger.py`: Sessão persistente de log com anotação em tempo real e buffer circular.
  - `launcher/core/runner.py`: Subprocesso do executável nativo SDL3/Vulkan com telemetria e pipes de log.
  - `launcher/ui/theme.py`: Paleta de cores, tipografia e estilização QSS Linux First.
  - `launcher/ui/components.py`: Widgets reutilizáveis (cards, sliders, botões de ação).
  - `launcher/ui/tabs.py`: Abas organizadas de Dashboard, Gráficos, Controles e Logs.
  - `launcher/ui/window.py`: Janela principal Qt6 com hot-reload de status e inicialização do jogo.

---

## 6. Mini-SDK C++20 (`SDK/` e `src/sdk/`)
- Módulos POD limpos com alinhamento SIMD garantido (`Vec2`, `Vec3`, `Vec4`, `Quat`, `Mat4`).
- Suíte de validação empírica em `tools/qa/sdk_test.sh` aprovada com 100% de sucesso.
- Auditoria de engenharia `./tools/qa/audit.sh` validada com 0 erros e 0 avisos em todos os 6 estágios.

---

## 7. Recompressão ASTC Correto e Vinheta sem Blocos

### 7.1 Causa raiz
O sintoma de "grade/blocos" sobre a vinheta escura da tela de título vinha de duas falhas independentes, ambas fora do decodificador ASTC (que já reportava `0 invalid blocks`):

1. **`astc_recompression = bc1 | bc7` nunca funcionava** (`src/runtime/nvn_vk_tex.c`, `src/runtime/nvn_vk_fmt.c`).
   `nvn_front_tex_read()` escolhe o *payload* a partir de `vt->bc7` e `vt->bw`:
   `vt->bc7 ? 3 : (decode && bw == 4 ? 2 : decode)`. O `vt->bc7` só era ligado pelo pacote offline
   (`nvn_front_tex_bc7`), nunca pelo modo `bc7` do `graphics.ini`. O resultado era o pior possível:
   - `bc7` criava uma imagem `VK_FORMAT_BC7_*` (16 B/bloco) e enviava **RGBA8** (4 B/txel) para dentro dela —
     bytes de tamanho errado virando blocos: grade visível sobre toda a textura;
   - `bc1` criava uma imagem BC1 (8 B/bloco) mas o caminho de leitura não existe (não há encoder BC1) e caía no
     mesmo descompasso de payload.
   Só o modo `bc3` estava correto. O padrão (`uncompressed` → RGBA8) sempre esteve correto, o que explica por que
   trocar a configuração não mudava nada.

2. **`heal_video_plane()` reescrevia texturas R8 do jogo inteiro** (`src/runtime/nvn_vk_copy.c`).
   A função, criada para remendar o plano Y de vídeo, testava apenas
   `format == 0x1 && size == w*h && w >= 640 && h >= 360`. Esse teste **não distingue** o plano Y de um filme de
   qualquer outra textura R8 do jogo (máscaras, LUTs, mapas de efeito, as próprias camadas da tela de título).
   Toda textura R8 ≥ 640×360 tinha os valores de luminância `< 20` substituídos por interpolação dos vizinhos e do
   frame anterior, o que aparece exatamente como uma grade de blocos sobre gradientes escuros.

### 7.2 Correções
- `src/runtime/nvn_vk_tex.c`: `vt->bc7` passa a ser derivado do próprio formato da imagem
  (`VK_FORMAT_BC7_*`), de modo que imagem e payload sempre concordam; `bpb/bw/bh` consideram BC3 **e** BC7.
- `src/runtime/nvn_vk_fmt.c`: modo `bc1` removido do mapeamento (não existe encoder BC1 no projeto); permanecem
  `uncompressed` (padrão), `bc3` e `bc7`.
- `src/runtime/gfx_options.c/.h`: `astc_recompression` aceita `uncompressed | bc3 | bc7`; `bc1` é resolvido para
  `bc3` com aviso (`WARNING`) e o modo efetivo é registrado em log (`INFO`) na inicialização.
- `src/runtime/nvn_vk_copy.c`: `heal_video_plane()` agora é **opt-in** (`WT_VK_HEAL_VIDEO=1`) e nunca roda por
  padrão; o teste de formato continua documentado como incapaz de separar vídeo de outras texturas R8.
  `realloc` sem checagem de falha corrigido nos dois pontos da função.
- `config/graphics.ini` e `config/graphics.ini.example`: chave documentada com os modos reais e o custo de cada um.

### 7.3 Validação empírica
- **BC7 vs BC3 (gradiente escuro com ruído, o caso da vinheta):** BC7 **50,7 dB** contra BC3 **40,0 dB** — BC7 é a
  escolha correta quando se quer economizar VRAM sem blocos visíveis.
- **Execução real (RX 9070 XT / RADV):** `uncompressed` usa **1216 MB** de imagens; `bc7` usa **512 MB**
  (−704 MB), com **0 falhas de chamada Vulkan** e **0 mensagens de validação** nos dois casos.
- **`WT_SDK_SELFTEST=1`:** novo teste `astc_payload_selftest` roda os encoders reais e valida 16 B por bloco 4×4 e
  o round-trip de cada modo (BC3 44,5 dB / BC7 99,0 dB). O teste foi verificado nos dois sentidos: passa com o
  payload correto e **falha** (10,6 dB) quando os bytes de BC3 são lidos como BC7.
- `tests/runtime_selftests.c` era **código morto** (não era compilado por nenhum alvo); passou a ser compilado em
  `tools/build/build_game.py`, então a suíte roda de fato com `WT_SDK_SELFTEST=1`.


---

## 8. Integração do Motor Gráfico Vulkan do Eden (`eden_vk` / `libeden_vulkan.so`)
- **Motivação**: O backend gráfico anterior apresentava incompatibilidades severas de renderização, shaders stubados (`c_nop`) e falta de um recompilador de shaders Maxwell para Vulkan. O emulador Eden corrigiu esses problemas mesmo nas versões iniciais do jogo.
- **Implementação "Linux First" (Modo Integrado Direto)**:
  - Compilação dos componentes de GPU do Eden (`video_core`, `shader_recompiler`, `sirit`, `bc_decoder`, `common`, etc.) em biblioteca compartilhada autocontida `build/libeden_vulkan.so` (22 MB).
  - Implementação da camada de ponte em `src/runtime/eden_vk/`:
    - `eden_vk_bridge.h` (38 linhas $\le 120$): Interface pública C11 para o runtime (`eden_vk_init`, `eden_vk_shutdown`, `eden_vk_present_texture`, `eden_vk_pick`).
    - `eden_vk_host.hpp` (75 linhas $\le 120$): Abstração de host (`VideoCore::Host`) e acesso à memória guest (`GuestMemoryAccess`), conectando o espaço virtual do processo (`0x7100000000`) diretamente ao motor do Eden.
    - `eden_vk_window.hpp` (60 linhas $\le 120$): Janela `EmuWindowSDL3` extraindo superfícies Wayland/X11 nativas do SDL3.
    - `eden_vk_state.hpp` (50 linhas $\le 120$): Estado global sincronizado (`GPU`, `MemoryManager`, `ChannelState`).
    - `eden_vk_cmd.h` (35 linhas) / `eden_vk_cmd.cpp` (290 linhas $\le 300$): Gravação e despacho de comandos NVN (`SetRenderTargets`, `ClearColor`, `SetViewport`, `SetScissor`, `BindProgram`, `BindVertexBuffer`, `BindUniformBuffer`, `DrawArrays`, `DrawElements`) mapeando para registradores e métodos do Maxwell3D.
    - `eden_vk_dispatch.cpp` (234 linhas $\le 300$): Tabela de despacho NVN interligada com `nvn_stub.c`.
    - `tools/build/build_eden.sh`: Script de build automatizado e incremental da biblioteca gráfica.
    - `tools/build/build_game.py`: Vinculação de `build/cereza-game` com `-leden_vulkan`.
- **Resultados de QA**:
  - `tools/qa/audit.sh`: 100% verde (0 erros, 0 avisos).
  - `tools/qa/sdk_test.sh`: 100% dos testes empíricos aprovados.
  - Binário final gerado e linkado com suporte nativo ao Vulkan 1.3 do Eden.

### 8.1 Diagnóstico e Resolução de Execução Estável
1. **Falha de MMU / Null Base Pointer em `DeviceMemoryManager`**:
   - `DeviceMemoryBase()` no `VideoHost` retornava `nullptr`. Foi atualizado para retornar `reinterpret_cast<const u8*>(0x7100000000ULL)`, permitindo que o `MaxwellDeviceMemoryManager` compute ponteiros físicos relativos ao base guest com aritmética de ponteiros direta.
2. **SMMU & Limite de Endereçamento de 34 Bits**:
   - `compressed_device_addr` indexa até 8 GB de memória de dispositivo física (`physical_max_bits = 33`).
   - Pré-mapeada a faixa de 6 GB guest (`[0x7100000000, 0x7280000000)`) em tempo de boot no `Host1x.MemoryManager()` e no `Tegra::MemoryManager`.
   - Adicionado hint de alocação fixa em `src/runtime/r2_imports.c` para o heap do jogo (`0x7120000000ull`), garantindo que todos os 3.2 GB do heap e pools do NVN permaneçam na faixa guest pré-mapeada.
3. **Conflito de Swapchain Wayland (`wp_fifo_manager_v1`)**:
   - `nvn_vk_start` em `src/runtime/nvn_vk/nvn_vk_device.c` estava inicializando simultaneamente o backend legado e a janela SDL3 do Eden, gerando superfícies FIFO concorrentes na mesma `wl_surface`.
   - Refatorado para condicionar a inicialização: se `eden_vk_init` for bem-sucedido, o Eden assume o controle total do ciclo de vida gráfico, sem duplicidade de instâncias Vulkan.
4. **Verificação em Tempo Real**:
   - O binário `./build/cereza-game` agora executa de ponta a ponta sem qualquer crash, abrindo a janela gráfica no Wayland, configurando 3 texturas de swapchain no Eden, inicializando áudio/Opus e mantendo a renderização estável.

### 8.2 Resolução de Crash em `cmd_viewport` e Ciclo Completo de Apresentação (60 FPS)
1. **Diferenciação de ABI em Viewport & Scissor (`nvnCommandBufferSetViewport` vs `SetViewports`)**:
   - `nvnCommandBufferSetViewport(cmd, x, y, w, h)` passa coordenadas escalares inteiras nos registradores `x1..x4`, enquanto `nvnCommandBufferSetViewports(cmd, first, count, ptr)` passa um ponteiro para vetor nos argumentos.
   - O dispatcher anterior tratava incorretamente `x1` como ponteiro em ambas as funções, causando SIGSEGV ao tentar desreferenciar inteiros como endereços de memória.
   - Implementadas rotinas dedicadas (`cmd_viewport`, `cmd_viewports`, `cmd_scissor`, `cmd_scissors`) com validação estrita de limites (`< 0x1000`).
2. **Resolução de Handles de Textura em `CmdSetRenderTargets`**:
   - Corrigida a extração de propriedades de textura: em vez de leitura direta de memória guest bruta, as texturas são resolvidas via `hobj(tex, K_NVN_TEX)` recuperando o objeto `BridgeTexture*` com endereço GPU real, formato e dimensões.
3. **Alinhamento de Espaço de Endereçamento de Dispositivo (`DAddr` vs `GPUVAddr`) na Apresentação**:
   - O `DeviceMemoryManager` do Eden indexa endereços de dispositivo (`DAddr`) no intervalo `[0, 0x180000000)`, baseados no `physical_base = 0x7100000000ULL`.
   - Ao apresentar o framebuffer em `eden_vk_present_texture`, o endereço guest (`0x71cb610000`) foi normalizado para `d_addr = gpu_addr - 0x7100000000ULL` (`0xcb610000`), eliminando o estouro de índice de página em `Vulkan::Layer::UpdateRawImage`.
4. **Validação e Rendimento**:
   - Execução contínua e sem falhas a **60 FPS** cravados com triple-buffering de swapchain (`1600x900`).
   - Mais de 145 frames apresentados consecutivamente com 113+ `DrawElements` e áudio PulseAudio 48 kHz sincronizado.
   - Auditoria (`tools/qa/audit.sh`) e suíte de testes (`tools/qa/sdk_test.sh`) mantidos em **100% verde**.

---

## 9. Blocos 8×8 no vídeo da tela de título: `XTN2` traduzido como `XTN` pelo lifter
- **Sintoma**: blocos escuros 8×8 sobre o fundo do título, alinhados à grade da tela, presentes no backend antigo e no
  Eden. O fundo do título é vídeo **Bink 2** (`romfs/movie/title/*.bk2`, 1600×900, 30 fps), decodificado pelo código
  ARM64 recompilado (biblioteca RAD estática em `main`, região `0x7100160000..0x7100190000`); a GPU só recebe a imagem
  pronta, por isso nenhuma mudança no motor gráfico afetava o defeito.
- **Causa**: `tools/lifter/recomp.py` ignorava o bit `Q` de `XTN`; `XTN2` (Q=1) zerava a metade alta e escrevia na
  baixa, em vez de manter a baixa e escrever na alta. O jogo inteiro tem 5 `XTN2`; 2 estão em `f_71001744c0`, a
  função mais quente do decoder Bink (perfil `WT_LPROF` da thread `MainDraw` durante o título).
- **Correção**: `src/runtime/neon.h` `v_xtn(d, n, sz, q)` grava na metade alta e preserva a baixa quando `q = 1`;
  `recomp.py` passa `q`. Exige re-lift (`build_game.py --lift`); as 1649 chamadas `v_xtn` de `build/gen` mudam só
  no argumento novo.
- **Validação**:
  - Teste diferencial (fora do repositório): 1466 instruções SIMD/FP distintas da região Bink, 48 entradas aleatórias
    cada, código do lifter contra `qemu-aarch64`. Antes: 3 divergências (`xtn2` ×2 em 48/48 entradas, `fnmul` só com
    NaN na entrada). Depois: só `fnmul` com NaN.
  - Jogo real, captura `CEREZA_SHOT_FRAME`: antes, 103–185 células 8×8 escuras em 9 execuções; depois, título limpo
    em 3 capturas (frames 900 e 1100).
- **Pendente**: divergência de sinal de NaN em `fnmul` (`0x710018bdfc`), sem efeito visível conhecido.

---

## 10. Gameplay e cutscenes pretos (só a UI aparecia): `PTEKind::INVALID` anulava todos os storage buffers
- **Sintoma**: no gameplay só o prompt "Move" era visível; a cutscene de New Game mostrava só o texto sobre preto.
- **Diagnóstico** (trace de um frame + visualização dos render targets + instrumentação temporária do Eden):
  - a cena 3D era renderizada (pré-passe, shadow map, G-buffer, iluminação); o passo de tonemap escrevia **preto**
    (um pré-clear magenta era sobrescrito);
  - o tonemap lê a exposição de um storage buffer (`fragment SSBO 5`), escrito pelo compute de auto-exposição
    (histograma `13×7` → redução `1×1`);
  - no Eden, **todo** storage buffer resolvia para `NULL_BINDING`: `StorageBufferBinding` calcula o tamanho com
    `MemoryManager::GetMemoryLayoutSize` → `kind_map`, cujo valor "vazio" é `PTEKind::INVALID`. A ponte mapeava a
    memória do jogo justamente com `INVALID`, então o tamanho dava 0. O compute escrevia em lugar nenhum e o
    tonemap lia exposição 0.
- **Correção**: `src/runtime/eden_vk/eden_vk_bridge.cpp`, as duas chamadas `memory_manager->Map` usam
  `Tegra::PTEKind::GENERIC_16BX2`. No Eden o kind só é consultado por esse cálculo de tamanho e pelo motor de DMA
  (pitch vs. block-linear), que a ponte não usa.
- **Ferramentas de teste** (mesmo arquivo): `CEREZA_SHOT_EVERY=N` salva um frame a cada N (`<CEREZA_SHOT_PATH>.<frame>.ppm`);
  `CEREZA_EXIT_FRAME=N` encerra após o frame N. Com `WT_SEQ="300:AS 50:AS 50:Z 50:Z"` o gameplay começa por volta
  do frame 750 (New Game: `"300:AS 50:AS 50:uI 50:Z"`), ~50 s por execução.
- **Validação**: gameplay e cutscene de New Game renderizados nas capturas (frames 900 e 1500), build limpo, sem
  diagnósticos no código.
- **Pendente (resolvido na seção 11)**: listras horizontais na névoa e nas paredes.

---

## 11. Launcher: tema "livro de histórias", Crônica do Jogo e Preparativos
- **Tema** (`launcher/ui/theme.py`, `paper.py`, `book_tabs.py`, `components.py`): segue os menus do jogo — pergaminho
  quente com grão de papel, névoa e folhagem verde-água aquarelada nos cantos (desenhadas em código), tinta marrom-acinzentada,
  títulos em azul-ardósia e menu vertical à esquerda com bolinhas e **pincelada irregular** na seleção. Fonte Marcellus
  (`src/runtime/third_party/Marcellus-pcmenu.ttf`, OFL, a mesma do jogo), letras espaçadas. Logs: erro em vermelho, aviso em
  azul-ardósia, debug apagado. A capa usa `launcher/resources/thumbnail.jpg`, se existir (fora do git).
- **Controle** (`core/gamepad.py`, `ui/gamepad_nav.py`): SDL3 via `ctypes` (sem dependência Python nova), hotplug. A confirma,
  B volta ao menu, LB/RB trocam de seção, Start joga. Direcionais e analógico esquerdo usam **navegação espacial** (vão ao
  controle mais próximo naquele sentido, na mesma linha/coluna primeiro); sem vizinho, esquerda/direita num combo troca o valor
  e esquerda volta ao menu. O **analógico direito rola** consoles/logs (↑/↓ nunca ficam presos num campo rolável).
  Ignora o controle quando o launcher não está em foco (jogo rodando).
- **Aba Crônica do Jogo** (`ui/tab_game_log.py`): acompanha `logs/game.log` em tempo real (leitura incremental a cada 300 ms,
  no máximo 256 KB por ciclo, 5000 linhas em memória), com filtro de nível, busca, pausar/acompanhar e estado do processo.
- **Aba Preparativos** (`ui/tab_launch.py`, `core/launch_options.py`): MangoHud (3 predefinições), GameMode, Gamescope,
  PRIME offload NVIDIA, driver de vídeo SDL, prefixo de comando e variáveis de ambiente. Ferramentas ausentes ficam
  desabilitadas. Persistido em `config/launcher.ini` (ignorado pelo git). Ordem: prefixo → gamescope → gamemoderun → mangohud → jogo.
- **Textos legados**: removidas menções ao projeto anterior em comentários do `graphics.ini`/`controllers.ini` gerados
  (`gfx_options.c`, `nnpad_sdl.c`) e na documentação. Créditos de terceiros em `README.md`/`NOTICE.md` foram mantidos.

---

## 11. Listras horizontais na névoa e nas paredes: view de stencil lida como profundidade
- **Sintoma**: faixas horizontais de 2 linhas sobre a névoa, as paredes e o portão do primeiro nível.
- **Diagnóstico**:
  - dump dos render targets pela própria GPU (`FlushRegion` + `UnswizzleTexture`): as listras nascem no alvo R8 de
    meia resolução `71d1de1000` (máscara de névoa); profundidade linear e G-buffer estão limpos;
  - pular o draw desse passe (`ps defd3e30`) eliminava as listras e nenhum outro passe da cena tinha esse efeito;
  - o SPIR-V do shader (extraído do Eden e lido com `spirv-cross`) testa
    `floatBitsToUint(texelFetch(depth_stencil, ...).x) & 16u`, ou seja, o **bit 4 do stencil**;
  - `FillTicEntry` ignorava o `DepthStencilMode` do NVN (`nvnTextureViewSetDepthStencilMode` /
    `nvnTextureBuilderSetDepthStencilMode`): o descritor amostrava a **profundidade**, e o bit 4 da representação float
    da profundidade alterna ao longo de Y num chão inclinado.
- **Correção**: `src/runtime/eden_vk/eden_vk_tex.cpp` (`FillTicEntry`): com modo STENCIL (1) em D24S8 (`0x35`) ou
  D32FS8 (`0x36`), as fontes `R` do swizzle passam a `G`. O Eden cria a view com o aspecto stencil quando nenhum
  componente é `R` (`ImageViewAspectMask`: R = depth, G = stencil).
- **Validação**: zigue-zague entre pares de linhas no quadro final de **6,08 para 0,19**, brilho da cena preservado
  (212 contra 215); campo de névoa, portão, pilares e a cena das criaturas de sombra limpos; cutscene de New Game
  inalterada. Instrumentação temporária da ponte e do Eden removida.

---

## 12. PC menu (`pcmenu.c`): arte do projeto anterior removida
- Removidos a roda de engrenagens (claro/escuro), os ponteiros de relógio e o texto rúnico da faixa, com os 17 BMPs de
  `src/runtime/art/` (4 MB, embutidos por `#embed`), o carregador de arte (`Art`, `art_load`, `art_blit`, `art_sample`),
  o layer dos "hubs" e a animação por tempo (`anim_t`).
- O painel agora só é redesenhado quando algo muda (antes redesenhava a ~30 fps para girar a roda na CPU).
- A faixa diagonal (gradiente) e as linhas do painel permanecem. O caminho `pcmenu_gpu_scene` perdeu os sprites da roda;
  `pcmenu_art_pixels` e o layer 1 de `pcmenu_layer_read` deixaram de existir (sem chamadores na árvore atual).
- Verificado: `pcmenu.c` 1358 -> ~1130 linhas; `build_game.py` compila e linka. Não verificado visualmente em jogo.

---

## 13. Launcher: refatoração para legibilidade (sem mudança de comportamento)
- `ui/theme.py` virou o pacote `ui/theme/` (`palette.py`: cores/fontes/medidas; `stylesheet.py`: QSS). Importar `from .theme import ...` continua igual.
- `ui/paper.py` ficou só com o fundo (papel, névoa, folhagem); a pincelada (`brush_path`, `spaced_font`, `BrushButton`) foi para `ui/brush.py`.
- `ui/tabs.py` virou o pacote `ui/tabs/`, uma aba por arquivo: `play`, `graphics`, `controls`, `tools`, `diary`, `launch`, `game_log`.
- `core/runner.py` manteve só o `GameRunner`; o `ScriptProcessRunner` foi para `core/script_runner.py`.
- Verificado: capturas das abas iguais, navegação por controle (simulada) igual, `audit.sh` 0 erros.

---

## 14. Tela de primeira execução (shaders) no tema do launcher
- `draw_prep` (`pcmenu.c`) refeito: pergaminho com grão, névoa e folhagem verde-água, textos em Marcellus (tinta/ardósia),
  barra de progresso em pincelada azul-ardósia e a arte do jogo num recorte de bordas suaves (como a tela "Load" do jogo).
  Funciona sem a imagem (só fica a folhagem). Sai o fundo índigo/roxo e o erro de grafia "CERESA".
- A arte vem de `launcher/resources/thumbnail.bmp` (ignorado pelo git; gerar a partir do `.jpg`, 1200 px de largura, 24 bits).
- Verificado com um harness que inclui `pcmenu.c` e grava o frame em PPM (1280x720, 1920x1080, 900x520; 0%, 43%, 100%).

---

## 15. Painel "PC Settings" e dica de pausa no mesmo tema
- `pcmenu.c`: fundo e painel refeitos como as telas do jogo. O painel é uma folha de papel clara com borda ondulada em
  diagonal (22°) e sombra suave sobre o pergaminho com folhagem; a linha selecionada é uma pincelada azul-ardósia com
  bolinha branca; as outras têm bolinha cinza e filete; valores em azul-ardósia com setas; faixa de mensagem e rodapé
  viraram um lavado suave e uma linha; botões de dica em disco ardósia. Fonte Marcellus em todo o painel.
- A dica de pausa (canto inferior direito) virou uma pincelada azul-ardósia sobre papel.
- Os helpers de papel/folhagem/pincelada (`paper_ground`, `paper_grain`, `vine`, `brush_bar`) são compartilhados com a tela
  de shaders. Removidos `para`, `hgrad`, `slant_line` e as cores índigo/lilás. Layout, hit-boxes e lógica das linhas intactos.
- Verificado com o harness (inclui `pcmenu.c`, grava o frame): painel com 21 e 9 linhas, dica de pausa, 1280x720 e 1920x1080.

---

## 16. Motor gráfico próprio `cvk` — M0 (estrutura e seleção), M1 (device, swapchain, clear, apresentação), M2 (texturas), M3 (shaders), M4 (draws gráficos), M5 (compute e coerência), M6 (cópias, consultas, nenhum MISSING), M7 (escala, upscaler, vsync) e M8 (Eden removido)
Plano: reescrever o motor NVN → Vulkan como código nosso, independente do Eden, aplicando desde o início as lições das
seções 9–11 (storage buffers dimensionados pelo descritor, coerência do compute, views de stencil, orientação
viewport/face, layout único de textura, write-watch). O Eden fica como referência até o `cvk` empatar (etapas M1–M8).
- `src/runtime/cvk/cvk.h` (contrato) e `cvk_entry.c` (`cvk_start`, `cvk_pick`, `cvk_report`); tabela de entradas
  vazia nesta etapa.
- `renderer = cereza` no `graphics.ini` (ou `WT_RENDERER=cereza`, agora implementado) seleciona o `cvk`;
  `renderer = vulkan` continua sendo o Eden (padrão). Com `cereza`, nenhuma função vem do Eden (`nvn_stub.c` `pick`).
- `gfx_options`: `GFX_RENDERER_CEREZA` (2); o aviso "resolution_scale ignorado" passa a valer só para OpenGL.
- `nvn_vk_start` / `nvn_vk_report` delegam ao `cvk` quando selecionado; `build_game.py` compila `cvk/*.c`.
- **Validação**: com `cereza`, 137 entradas NVN distintas faltam (lista de trabalho das etapas seguintes) e o jogo para
  na primeira chamada, como esperado; com `vulkan` o gameplay segue idêntico. `audit.sh` 0 erros/0 avisos.
- **M1**: `cvk_device.c` (instance SDL, GPU discreta Vulkan 1.3 + `gpu` do `graphics.ini`, dynamic rendering +
  synchronization2), `cvk_swap.c` (surface, swapchain FIFO, blit linear da textura da janela), `cvk_obj.c` (device,
  pools, fila, janela, sync, programas), `cvk_tex.c`/`cvk_fmt.c` (texturas com `tex_layout`, imagens sob demanda),
  `cvk_cmd.c` (gravação: render targets, clears, Call/Copy), `cvk_exec.c` (replay no submit), `cvk_diag.c`
  (`CEREZA_SHOT_*`, `CEREZA_EXIT_FRAME`, mesmos nomes da ponte Eden).
- Entradas ainda não implementadas (binds, draws, cópias, WriteTexels…) ficam "pendentes": aceitas, contadas por nome
  e listadas no `cvk_report`. Dicas só-Maxwell (tiled cache, color reduction, ZCull) são no-op definitivo.
- O tamanho de cada textura é conferido com o código real do SDK NVN (`nvn_sdk_texture_storage_size`); o SDK arredonda
  algumas para páginas de 64 KiB, o que não é divergência.
- **Validação**: `WT_RENDERER=cereza` roda até o quadro 900 sem nenhuma função MISSING chamada; o jogo limpa a janela
  com preto (0,0,0,1) a cada quadro e a captura sai preta; com a cor de clear forçada (teste temporário, removido) a
  captura saiu 100% magenta, confirmando clear → apresentação. Eden (padrão) continua renderizando; `audit.sh` 0/0.
- **M2 (texturas)**:
  - `cvk_up.c`: upload no uso (alvos de render antes do passe; amostragem na M4). Cada nível de cada camada é
    desembaralhado direto num ring de staging de 64 MiB (reaproveitado após cada submit esperado); ASTC decodificado na
    CPU para RGBA8. Não enviados (contados por formato): depth/stencil, multisample, RGB de 3 componentes.
  - `cvk_watch.c`: o heap já é `MEM_WRITE_WATCH`; o `cvk` pergunta ao kernel por faixa e guarda uma época por página de
    4 KiB, assim duas texturas na mesma página veem a escrita (o reset do kernel é global).
  - `cvk_texels.c`: `WriteTexels(Strided)` grava (com swizzle) na memória do jogo e marca as páginas;
    `Flush/InvalidateTexels` só marcam.
  - `cvk_tex.c`: views amostradas em cache por textura (formato compatível, tipo, níveis, camadas, swizzle; STENCIL →
    aspecto stencil, lição 3); imagens 1D; `MUTABLE_FORMAT` nas de cor. O tamanho vem do SDK; a conferência usa o
    `data_size` do `tex_layout` (uma camada não é preenchida até um bloco inteiro do nível 0): 0 divergências em 2260.
  - `cvk_smp.c`: `VkSampler` por conjunto de parâmetros, criado no registro do pool; mirror-clamp, min/max e borda
    customizada quando o device tem (ativados em `cvk_device.c`); `aniso` e `texture_lod_bias` do `graphics.ini`.
  - `cvk_res.h`: contrato dos recursos (o `cvk_internal.h` ficaria acima de 120 linhas).
  - `CVK_DUMP_TEX=<dir>`: sobe cada textura registrada, lê o nível 0 de volta da GPU e compara com a decodificação da
    CPU da memória do jogo.
- **Correção no layout compartilhado (`tex_swizzle.c`)**: a largura de bloco do layout empacotado (`layout[1]`) só
  arredonda a linha para blocos inteiros; os GOBs **não** são intercalados dentro do bloco (como a TIC do Maxwell e o
  Eden leem). A intercalação embaralhava em faixas de 32 texels os atlas BC1 da UI (ex.: 512x512 fmt 0x46). Tamanhos e
  offsets não mudam (o self-test de layout continua passando).
- **Correção em `tex_png.c`**: o Adler-32 do zlib não contava o byte de filtro de cada linha; nenhum PNG gravado abria.
- `build_game.py`: um `.c` de `cvk/` recompila quando um header de `cvk/` muda (antes ficava objeto velho com layout
  antigo do `CvkTex` e o driver caía no blit da apresentação).
- **Validação M2**: 400 texturas despejadas, as 400 iguais byte a byte à decodificação da CPU; arte reconhecível
  (fontes, normal maps, atlas de UI, folhagem). Métrica de descontinuidade nas bordas de GOB: antes 4,7–41,5 nos atlas
  BC1, depois ≈1,0 (o único alto é o padrão de cores de teste, que é assim). `WT_RENDERER=cereza` até o quadro 900:
  0 MISSING, 666 WriteTexels, 94 samplers, 0 falhas de imagem/view. Eden igual; `audit.sh` 0/0.
- **M3 (shaders)**:
  - `cvk_shader.c`: Maxwell → GLSL (`mx_translate`, alvo Vulkan) → SPIR-V (`wt_glsl_to_spirv`) → `VkShaderModule`, um
    por chave (hash do código, das constantes, das entradas da tradução e do tradutor). Bindings fixos por estágio s
    (`cvk_sh.h`): set 0 cbuf n em 40s+n, SSBO k em 40s+20+k; set 1 textura u em 40s+u, imagem k em 40s+32+k.
  - Cache em disco `cache/cvk_spirv/<chave>.spv` (MxOut + SPIR-V; falhas também ficam gravadas). O `build_game.py`
    compila no `cvk_shader.c` o hash das fontes do tradutor e do shim (`CVK_MX_STAMP`): mudar o tradutor invalida o
    cache sozinho. `CVK_SHADER_CACHE=0` ignora o cache; `CVK_DUMP_GLSL=<dir>` grava o GLSL dos estágios que falham.
  - `cvk_shq.c`: `nvnProgramSetShaders` copia os estágios e retorna; metade dos threads da CPU (máx. 8, `nice`)
    traduz e compila. Programa reaproveitado ganha nova geração; `cvk_shq_wait` (para a M4) espera a geração atual.
    `SetShaders` agora limpa todos os estágios do programa antes de ler os novos.
  - `cvk_prep.c`: com ≥ 200 estágios na fila, a apresentação mostra a tela de preparação do `pcmenu.c` (a do usuário,
    sem alteração: `pcmenu_prep_show/hide`, `pcmenu_panel_size/read`) com o progresso do lote; some quando a fila esvazia.
    `CVK_PREP_SHOT=<arquivo>` grava a tela na metade do lote (teste).
- **Validação M3**: execução fria: 6894 estágios distintos (2174 vértice, 4646 fragmento, 74 compute; o jogo usa um
  estágio por programa) de 11 836 `SetShaders`; **0 falhas** de tradução, de GLSL e de módulo; tela de preparação
  mostrada (2056 na fila) e terminada em 38 s (compilar o GLSL é quase todo o custo: 218 s de CPU em 8 workers;
  traduzir, 1,7 s). Execução quente: os 6894 vieram do cache, 0 traduzidos, sem tela. Eden igual; `audit.sh` 0/0.
- Limites conhecidos: o cache ocupa 827 MB (o SPIR-V do tradutor é grande; zlib só reduziria 2,2×: um otimizador de
  SPIR-V fica para depois). Como cada programa tem um estágio, as saídas do vértice que o fragmento lê (`force_out`)
  só se conhecem no draw: variante do vértice por par na M4.
- **M4 (draws gráficos)**:
  - `cvk_rec.c`: os binds viram `CVK_OP_SET` (bytes num deslocamento do `CvkDrawState`) e os *Deferred* viram
    `CVK_OP_DEFER` (lidos da memória do jogo na execução); draws, `UpdateUniformBuffer` (aplicado na execução) e
    `Barrier`. Ordem dos argumentos conferida com o despachante da ponte Eden.
  - `cvk_buf.c`: ring de chunks host-visible (device-local com ReBAR) reiniciado após cada submit; cada faixa (UBO,
    SSBO, vértices, índices, c1) é copiada uma vez por submit. Medido: até 4 MiB por submit no gameplay.
  - `cvk_pipe.c`: layout por par (vértice, fragmento) a partir do `MxOut`; chave do pipeline com módulos, entrada de
    vértices, topologia, polígono, depth clamp, formatos, amostras, blend, máscaras, logic op, alpha-to-coverage e o
    `-1..1` do NVN (`VK_EXT_depth_clip_control`, ativado no device). Depth/stencil, cull, face, viewport, scissor,
    bias, stencil e depth bounds são estado dinâmico do Vulkan 1.3.
  - `cvk_draw.c`: variantes de shader no draw (atributos inteiros, texturas inteiras/stencil, `force_out` com as
    entradas do fragmento do par), texturas preparadas fora do passe, c2 com a tabela de tamanhos do TXQ, índices de
    8 bits → 16, quads → triângulos, line loop fechado, viewport invertido em todo alvo (lição 4) e face do NVN.
  - `cvk_exec.c`: passe com as views do jogo (nível e camada: `cvk_tex_attach`); alvos e estado continuam ligados
    entre submits, como no NVN. `cvk_dummy.c`: texturas 1x1 para slots vazios (o jogo amostra a unidade 15 sem ligar).
- **Validação M4**: título (vídeo Bink, logo, prompt) e menus iguais ao Eden: diferença média 0,04–1,25 nos quadros
  150–600 (≤ 1,9 % dos pixels acima de 16). 98 952 draws até o quadro 1200, 58 pipelines, 9 variantes, 0 falhas. O
  gameplay fica preto com só o "Move", como o Eden antes da correção do PTEKind: o compute (`DispatchCompute`, 1956
  chamadas, exposição) é a M5. O jogo usa depth mode 1 (0..1) e origin mode 1. Eden igual; `audit.sh` 0/0.
- **M5 (compute e coerência)**:
  - `cvk_comp.c`: `DispatchCompute` fora de passe, recursos do estágio 5, barreira completa depois de cada dispatch.
  - `cvk_bind.c` (separado de `cvk_draw.c`): texturas, imagens de storage (GENERAL, contam como desenhadas),
    buffers e descriptor sets, os mesmos para draws e dispatches. c0 do compute = zeros (como o motor antigo).
  - Lição 2 (`cvk_buf.c`): faixa de SSBO escrita por um shader é registrada; leitores posteriores do mesmo submit que
    caem dentro dela usam o mesmo span; depois da espera do submit (com barreira para o host no fim do command buffer)
    as faixas escritas voltam para a memória do jogo, na ordem em que foram ligadas.
  - `cvk_pipe.c`: layouts por estágio (vértice, fragmento ou compute) e pipelines de compute por módulo.
- **Dois defeitos achados na comparação com o Eden**:
  - Uploads de texturas perdidos: no surto de carregamento um submit chega a ~880 MiB de texels; o anel de staging e
    os 32 buffers extras esgotavam (52 níveis sem espaço) e a textura ficava marcada como cheia. Resultado: chão,
    caminho e névoa em zero (névoa cobrindo o caminho, sem sombra). Agora até 1024 buffers extras (liberados após o
    submit) e uma textura com nível perdido continua não cheia (tenta de novo no próximo uso).
  - Manchas verde-água nas bordas claras: o `aniso = 16` do `graphics.ini` era aplicado também a samplers NEAREST
    (a leitura da cena no tonemap), e a AMD filtrava um footprint onde o jogo lê um texel. Agora só em samplers
    trilineares (LINEAR_MIPMAP_LINEAR com mag LINEAR): diferença para o Eden caiu de 2,3 para 0,37.
  - Atributo de vértice não ligado lê (0, 0, 0, 1), como a constante do Maxwell (nenhum uso visto no trecho).
- **Validação M5**: rota até o portão com as criaturas (andando): quadros 900–1800 com diferença média 0,5–2,9 para o
  Eden (névoa, caminho, ruínas, círculo de pedra, portão, sombras, diálogo); 239 615 draws, 3164 dispatches, 4746
  faixas escritas devolvidas, 0 falhas. Sem avisos com `-Wall -Wextra`; Eden igual; `audit.sh` 0/0.
- **M6 (cópias, consultas, nenhum MISSING)**:
  - `cvk_xfer.c` (`CVK_OP_XFER`, executado fora de passe na ordem dos comandos): buffer→buffer e ClearBuffer na GPU
    entre spans (o destino conta como escrito e volta à memória do jogo); buffer→textura na memória do jogo pela CPU
    (`cvk_texels_copy`, marcada: o próximo uso sobe, em qualquer formato); textura→buffer na GPU quando a imagem tem os
    bytes do jogo, senão da memória do jogo; textura→textura, Downsample e DrawTexture por cópia/blit (destino conta
    como desenhado); ClearTexture de nível inteiro; ReportCounter/ReportValue e eventos escritos na memória quando os
    comandos rodam (o submit espera a GPU). Os strides de cópia são estado do command buffer.
  - `cvk_rec.c`: desenhos e dispatch indiretos (argumentos lidos da memória na execução), SetPointSize (constante de
    push), SetSampleMask (chave do pipeline), SetRasterizerDiscard (estado dinâmico), SetRenderEnable,
    BindImagesDeferred. `cvk_texels.c`: ReadTexels(Strided) a partir da memória do jogo.
  - `cvk_get.c`: consultas de objetos de estado, views, pools, builders; eventos; timestamps; entradas sem efeito
    (rótulos e marcadores de depuração, checkpoints, dicas do Maxwell, FenceSync/WaitSync de uma fila síncrona).
  - Pendentes contados (aparecem no `cvk_report` se chamados): texturas/samplers separados, transform feedback,
    tesselação, subrotinas, conservative raster, swizzle de viewport, ResolveDepthBuffer, render condicional,
    MultiDraw*IndirectCount, MapVirtual.
- **Validação M6**: nomes buscados pelo jogo sem implementação: 178 → **0**; nenhuma função MISSING chamada; nenhum
  pendente chamado na rota até o portão; quadros iguais aos da M5 (diferença para o Eden 1,25–2,62). As cópias,
  limpezas, contadores e eventos **não são usados pelo jogo nesta rota** (todos os contadores em 0): implementados,
  ainda não exercitados. Sem avisos com `-Wall -Wextra`; Eden igual; `audit.sh` 0/0.
- **M7 (escala de resolução, upscaler, vsync)**:
  - `cvk_scale.c`: `resolution_scale` do `graphics.ini` (`WT_VK_SCALE` vence, 0,25–3,0). Escala os alvos de render
    do tamanho da tela do jogo (as texturas da janela) ou de uma potência de dois abaixo (1600x900 … 100x56); o que a
    CPU preenche e alvos de outros tamanhos ficam no tamanho do jogo. Imagem escalada não recebe texels da CPU.
  - Passe escalado: viewport e scissor multiplicados (`cvk_pass_scale`); fragmentos traduzidos com
    `MxIn.screen_scale` (gl_FragCoord volta a pixels do jogo pela constante `mx_fcs`; texelFetch mapeado da grade do
    jogo, tabela de tamanhos do c2, para a da imagem). Cópias, blits e DrawTexture endereçam a imagem escalada.
  - c2 (tamanhos do TXQ / texelFetch) passa a dar o nível base da view, não o nível 0 da textura.
  - Upscaler plugável na apresentação (`cvk_scale_present`): bilinear agora; os modos FSR/DLSS do `graphics.ini`
    caem nele com aviso até existirem aqui. `aspect = keep` mantém a forma com barras pretas; `stretch` preenche.
  - `cvk_swap.c`: `vsync` do `graphics.ini` → modo de apresentação (on FIFO, off IMMEDIATE, mailbox MAILBOX,
    clock/auto MAILBOX ou IMMEDIATE com o relógio do `display.c`, display FIFO; FIFO quando falta o modo).
- **Validação M7**: rota até o portão em 1.0 / 1.5 / 2.0 (`WT_VK_SCALE`): 0 falhas; 1.0 idêntico à M6; capturas de
  1.5 (2400x1350) e 2.0 (3200x1800) reduzidas a 1600x900 ficam a 1,4–2,8 do Eden (fora o quadro do vídeo do título,
  3,7 / 7,9 por tempo de quadro); grade do portão e bordas visivelmente mais nítidas, texto e UI sem artefato. Com o
  `graphics.ini` do usuário (1.2): 23 alvos escalados. `vsync = clock` escolheu MAILBOX. Eden igual; `audit.sh` 0/0.
- Limites: shaders de compute leem alvos escalados com coordenadas do jogo (sem mapeamento; nenhum defeito visto);
  imagens de storage em alvos escalados não são mapeadas.
- **Bordas em blocos (página rasgada, destaque do menu, ícone de carregamento)**: o decodificador ASTC da CPU
  (`tex_astc_parts.c`, `astc_hash52`) tinha `p += p << 6` onde a referência da ARM (e o Eden) têm `p ^= p << 6`.
  O hash escolhe a partição de cada texel; com ele errado, blocos de 2–4 partições trocavam de lado. No interior de uma
  forma isso não aparece (tudo igual), só nas bordas de alfa: degraus quadrados e manchas. Comparado com o decodificador
  do Eden num harness (blocos reais do jogo): antes 1594 de 65 536 blocos diferentes numa textura 8x8; depois **0
  diferenças** em 12 texturas (≈1,08 milhão de blocos 4x4, 6x6 e 8x8). Quadros 370–460 (menu e virada de página):
  diferença para o Eden 0,03–0,05 (antes 1,25). Vale para todo uso de `tex_decode_rgba8` com ASTC.
- **M8 (Eden removido; o `cvk` é o motor)**:
  - Removidos `src/runtime/eden_vk/` (ponte), `tools/build/build_eden.sh` e o `-leden_vulkan` do `build_game.py`
    (e o passo que construía a biblioteca). O executável não depende mais de `libeden_vulkan.so`.
  - `nvn_vk_start` / `nvn_vk_report` sempre o `cvk`; `nvn_stub.c` `pick`: `cvk`, depois só os helpers de structs do
    `nvn_vk`; nome sem implementação → relatório MISSING (o fallback do esqueleto antigo `nvn_vk_pick` saiu).
    `nvn_vk_memory_written` não faz nada: o `cvk` vê as escritas da CPU pelo write-watch.
  - `graphics.ini`: `renderer` continua aceito (arquivos antigos dizem `vulkan`, `cereza` ou `opengl`) e todo valor
    significa o `cvk`; `WT_RENDERER` saiu. O `graphics.ini` do usuário não foi alterado.
  - Validação: rota até o portão com o `graphics.ini` do usuário, sem variável de ambiente: `cvk` ativo, 0 MISSING,
    nenhum pendente chamado, quadros iguais às últimas capturas do Eden (0,07 na virada de página; 1,6–2,6 no
    gameplay). Compilação sem declaração implícita; `audit.sh` 0/0.
  - O esqueleto antigo do `nvn_vk` (device/swapchain/cmd/pipeline próprios, sem uso agora) continua compilado: só os
    helpers de structs (`nvn_vk_state.c`, `nvn_vk_builder.c`) e a entrada `nvn_vk_start` são usados.

---

## 16. F1 / Start+Select: o PC menu voltou a aparecer
- **Causa**: ao abrir o menu o jogo é congelado (`g_guest_frozen`), então nenhum `present` do jogo acontece; o apresentador do
  painel (`nvn_vk_pcmenu.c`) e o pedido da `menu_thread` (`nvn_front_post_pcmenu`) foram removidos/viraram stub no commit
  `45f069a`. O painel era desenhado, mas nunca chegava à janela.
- **Correção**: `src/runtime/pcmenu_vk.c/.h` (novo) copia o painel (menu, dica ou tela de shaders) para a imagem do swapchain,
  só no retângulo do painel. `cvk_swap.c`: `cvk_swap_present_menu()` apresenta só o painel com o jogo parado (chamada a
  ~60 Hz por `nvn_front_post_pcmenu`, agora ligada ao cvk em `nvn_vk_bridge.c`) e a dica de pausa é sobreposta ao frame
  do jogo no caminho de blit normal.
- **Limite**: com o pós-processamento do `cvk_post` ligado a dica de pausa (não o menu) ainda não é sobreposta; o menu
  aberto funciona nos dois casos porque apresenta sozinho.

---

## 17. Filtros de escala, anti-aliasing e FSR 1 no `cvk`
- `graphics.ini` ganhou duas chaves (lidas a cada apresentação, então o painel PC Settings aplica na hora; `WT_SCALE_FILTER`
  e `WT_AA` para testes):
  - `scaling_filter = bilinear | nearest | bicubic | zero_tangent | bspline | mitchell | gaussian | lanczos | area | fsr1`
  - `antialiasing = off | fxaa | smaa`; `sharpness` (já existente) controla o RCAS do FSR 1.
- `cvk_post.c` (cadeia na apresentação): anti-aliasing na resolução interna (FXAA em um passe; SMAA 1x em três: bordas,
  pesos, mistura) → filtro de escala para o retângulo da janela (barras pretas com `aspect = keep`), ou FSR 1: EASU
  para uma imagem do tamanho do retângulo e RCAS para a janela. Bilinear sem anti-aliasing continua no blit antigo.
- Shaders em `src/runtime/cvk/post/` (GLSL, embutidos com `#embed`, compilados pelo glslang do executável), com
  `cvk_post_src.c` resolvendo os `#include` e criando os pipelines. `scale.frag`: todos os filtros num shader (família
  cúbica de Mitchell-Netravali, Gaussiano σ = 0,5, Lanczos 3, área exata); ao reduzir (escala > 1) o núcleo alarga
  pela razão, virando supersampling. `fxaa.frag`: FXAA clássico direcional, escrito aqui.
- Terceiros (licença MIT, sem código do Eden): `third_party/smaa/` (biblioteca SMAA de Jimenez et al. + tabelas de área
  e busca em binário, `LICENSE.txt`) e `third_party/ffx_fsr1/` (`ffx_a.h`, `ffx_fsr1.h` da AMD; as constantes do
  EASU/RCAS vêm do próprio código de CPU do cabeçalho, `cvk_fsr.c`).
- `cvk_swap.c`: views das imagens da swapchain; a espera do semáforo de aquisição cobre todos os estágios (os passes
  escrevem como color attachment). `CEREZA_SHOT_WINDOW=1` captura a imagem da janela (depois dos filtros) em vez da
  textura do jogo.
- Validação: todos os 11 shaders compilam (glslangValidator e em tempo de execução); quadro 750 com cada filtro na
  escala 0,5 (800x450 → 1280x720) e cada anti-aliasing na 1,0: nearest em blocos, bilinear suave, bicúbico/Lanczos
  mais nítidos, área nítida, FSR 1 com bordas limpas; FXAA mudou 0,35 % dos pixels (bordas), SMAA 0,16 %. Sem avisos
  com `-Wall -Wextra` (fora o cabeçalho da AMD); `audit.sh` 0/0.
- O `gfx_ini_refresh` do próprio projeto acrescenta as duas chaves novas (com comentários) ao `graphics.ini` do
  usuário na próxima execução, mantendo os valores dele.
- **Verificado**: harness headless com Vulkan real (RADV, RX 9070 XT) que desenha o painel de `pcmenu.c`, passa por
  `pcmenu_vk_record` para uma imagem 1280x720 e lê de volta: o menu cobre a janela; a dica (1920x1080) aparece no canto
  sobre o "frame do jogo", e 3 apresentações seguidas reaproveitam a imagem de staging. **Não verificado**: o fluxo completo
  com o jogo aberto (a janela do jogo aberta pelo teste foi mexida em paralelo e as capturas só pegaram o boot).
- **Reabertura (2ª correção)**: o menu aparecia só na 1ª vez. O `menu_thread` só pede um novo present quando `g_job == 0`, e quem
  zerava `g_job` era `pcmenu_take_work()`, que o apresentador novo não chamava: depois do 1º pedido o job ficava pendente
  para sempre (o painel nunca atualizava e, nas reaberturas, nunca mais aparecia, com o jogo pausado). `cvk_swap_present_menu()`
  agora chama `pcmenu_take_work()` em todo pedido (mostrado ou não) e, com o bit 2 (vsync alterado no menu), recria o swapchain.
  O bit 4 (escala de resolução) não é aplicado ao vivo: o `cvk` lê a escala uma vez, vale no próximo start.
- **Verificado**: harness com o `menu_thread` real e um "present" que só conta: antes 1 / 0 / 0 pedidos nas 3 aberturas, depois 25 / 25 / 25.

---

## 17. Menu F1 em páginas (como as Opções do jogo) e opções alinhadas com o que o motor tem
- **Levantamento** (o que o `cvk` faz hoje): `antialiasing` (off/FXAA/SMAA 1x), `scaling_filter` (10 filtros, incluindo FSR 1 com RCAS)
  e `sharpness` aplicam ao vivo; janela, vsync, `frame_rate`, `cutscene_fps`, `aspect*`, `hud_area`, `model_lod` funcionam;
  `resolution_scale` vale no próximo start. **Não existem no cvk**: `upscaler` (FSR 3 / DLSS / FSR 4), `frame_generation*`, `hdr*` e
  `film_grain`. Essas linhas deixaram de aparecer no menu (ficam na tabela, sem página: `k_tabs` em `pcmenu.c`).
- **Menu** (`pcmenu.c`): três páginas em lista à esquerda (Display, Graphics, Input) e as linhas da página alinhadas à direita; o
  foco tem duas zonas, a lista (↑/↓ trocam de página, A ou → entram) e as linhas (↑/↓ escolhem, ←/→ mudam, B/Esc voltam à lista,
  e da lista fecham). F1 e Start+Select fecham de qualquer lugar. A página Controls rola. Linhas novas: Scaling filter e
  Anti-aliasing. O mouse escolhe páginas e linhas. Linhas pálidas enquanto o foco está na lista, como na tela do jogo.
- **Fundo semi-transparente**: ao abrir, o `cvk` lê o último quadro do jogo (`cvk_diag_read_window`, `pcmenu_set_backdrop`) e o
  menu o mostra à esquerda sob um véu de pergaminho que engrossa até a folha; sem o quadro, mostra o pergaminho com folhagem.
- **Launcher**: `launcher/core/options_schema.py` é a lista única (chaves, valores, páginas); a aba Gráficos é montada dela
  (seções Tela e Imagem, com rolagem). Ao salvar, grava só as chaves do esquema, tira as chaves que o launcher antigo deixava no
  fim do arquivo (`window_mode`, `target_fps`, `vram_profile`) e desliga `upscaler` / `frame_generation`, que o motor ainda não tem.
- **Paridade**: `tools/qa/options_sync.py` (passo 6 do `audit.sh`) compara páginas e valores do `pcmenu.c` com o esquema do launcher.
- **Não alterado**: `options_row.c` (linhas "PC" na tela de Opções do **Bayonetta 3**, por endereços daquele jogo) não se aplica às
  Opções do Cereza; levar as opções para a tela de Opções do próprio Cereza pede engenharia reversa dessa UI.
- **Verificado**: harness com o `menu_thread` real e teclas simuladas (17 passos de navegação, incluindo ida e volta pela página
  Controls e reabertura), renderização das páginas com e sem o fundo, launcher (leitura/gravação sobre uma cópia do `graphics.ini`,
  navegação por controle na aba) e `audit.sh` 0/0.

---

## 18. Opções de controle: só as que têm efeito no Cereza
- **Menu F1**: saem `button_prompts`, `swap_confirm` e a página Controls (rebind por personagem). Os dois primeiros repintam o atlas
  de botões e reescrevem variáveis do **Bayonetta 3** (`prompts.c`, endereços de `options_row.c`) e o rebind usa os endereços e as
  ações daquele jogo (Bayonetta/Viola, Demon Slave, Weapon Switch: `hooks_input.c`). A página Input fica só com **Face buttons**
  (`layout`), que decide o mapeamento real do controle em `dev_state` (`nnpad_sdl.c`). As linhas continuam na tabela `k_rows`, sem
  página em `k_tabs`.
- **Launcher, aba Controles**: a antiga gravava `[gamepad]` / `[keyboard_mouse]` / `cereza_*`, seções que o jogo não lê, e reescrevia
  o arquivo inteiro (apagava comentários, `[general]` e `[device <GUID>]`). Agora edita **no lugar** só chaves reais do `[general]`
  (`input`, `layout`, `rumble`, `deadzone`: `CONTROLLER_OPTIONS` em `options_schema.py`), preservando o resto e a quebra de linha.
  O launcher não copia mais `controllers.ini.example` para `controllers.ini`: sem o arquivo, o jogo escreve o seu, completo e
  comentado, ao iniciar. O exemplo foi reescrito no formato real.
- **Verificado**: navegação do menu com o `menu_thread` real (18 passos, incluindo "linhas ocultas não aparecem"), paridade
  menu x launcher (14 x 14), edição do `controllers.ini` sobre um arquivo no formato do jogo (CRLF, comentários e `[device]`
  intactos) e sobre um no formato antigo, aba Controles com navegação por controle.

---

## 18. Rotas gravadas pelo jogador e medição de engasgos
- `tools/qa/route.sh record <nome>`: copia o save atual (`../userdata`) para `build/routes/<nome>/userdata`, abre o
  jogo sobre uma cópia dele (o save real não é escrito) e grava o controle em `build/routes/<nome>/input.rec`.
  `tools/qa/route.sh play <nome> [VAR=valor ...]` repete com uma cópia nova do mesmo save (`WT_PLAY`), com o limite de
  memória dos testes, e mostra os quadros lentos.
- `nnhid_replay.c` (gravação já existente, `WT_REC`/`WT_PLAY`): agora grava e repete também o analógico direito e a
  câmera do mouse (linhas `a <âncora> <polls> <botões> <lx> <ly> <rx> <ry>`; as de 5 campos continuam válidas).
  Execuções com roteiro (`WT_SEQ`, `WT_SCRIPT`, `WT_PRESS`) não sobrescrevem mais o `input_last.rec` do jogador, a
  menos que `WT_REC` seja dado.
- As âncoras tinham parado de andar desde a saída do Eden (ninguém mais informava os draws por quadro, e o filme de
  abertura não aparece ao carregar um save): a âncora 0 é o primeiro poll, e `cvk_stall.c` informa os draws de cada
  quadro (`input_frame_draws`). Ida e volta verificada: gravação e repetição passam pelas mesmas 7 âncoras (4 polls de
  diferença) e terminam no mesmo ponto, com a mesma câmera.
- `cvk_stall.c`: mede o tempo que a thread de submissão passa criando o que um draw precisa pela primeira vez (espera
  pelos workers de shader, variantes, pipelines gráficos e de compute, upload de textura com deswizzle/ASTC). Só os
  caminhos lentos são medidos; um quadro com mais de 20 ms disso vira um `WARN` com a divisão, e o total entra no
  relatório.
- **Causa dos engasgos (rota `ponte`, gravada pelo usuário):** não eram shaders (pipelines 54 ms e variantes 9 ms no
  total), e sim **upload de texturas**: 1.825 ms na thread de submissão, até 517 ms num quadro, quase tudo decodificando
  ASTC na CPU (1.585 ms). Acontece no começo da fase, quando o jogo carrega as texturas da fase na memória que antes
  era dos menus (1.278 reenvios, 877 MiB).
- **Correção (`cvk_up.c`):** cada nível ASTC de 128x128 ou mais é dividido em faixas de 4 linhas de blocos,
  decodificadas por metade das threads da CPU (até 16) junto com a thread de submissão. Na mesma rota: decodificação
  1.585 → 207 ms; uploads 1.825 → 442 ms; pior quadro 517 → 77 ms; quadros acima de 20 ms 13 → 3. `CVK_DUMP_TEX`:
  2.000 texturas iguais à decodificação de uma thread (1.394 ASTC, 1.287 delas pelo caminho com threads), 0 diferentes.
  O relatório ganhou `uploads again after a CPU write` e o tempo de deswizzle/decodificação.
- **ASTC na GPU (`cvk_astc.c`, `cvk/comp/astc*.comp|glsl`):** port linha a linha do decodificador da CPU
  (`tex_astc.c`, `tex_astc_parts.c`, que continua como referência) para um compute shader, uma invocação por bloco.
  A CPU só faz o deswizzle dos blocos para o staging (16 bytes por bloco); o shader escreve RGBA8 no staging ao lado
  e a cópia para a imagem segue como antes (uma barreira compute → transfer por nível). Conjuntos de descritores de
  um pool esvaziado junto com o ring (`cvk_up_reset`). `CVK_ASTC_CPU=1` volta para a CPU (com as threads); se faltar
  descritor ou o shader falhar, o nível é decodificado na CPU. O staging ganhou `STORAGE_BUFFER`. O build agora
  recompila `cvk_post_src.c`/`cvk_astc.c` quando um shader embutido muda.
- Verificação: `CVK_DUMP_TEX` 2.000 texturas idênticas à CPU (1.394 ASTC), 0 diferentes. Rota `ponte`: uploads
  442 → 265 ms; nenhum quadro de jogo acima de 20 ms (antes: 3, com pior de 77 ms; no começo: 13, pior de 517 ms).
  Sobra um quadro no boot (tela de preparação de shaders) que às vezes espera pelos workers (2 esperas, 324 ms, numa
  execução; 0 nas outras).
- **A causa real dos 2 FPS no diálogo ("Here, use this!"):** não era o upload de texturas (aquela correção vale para os
  engasgos do começo da fase, mas a medição anterior só cobria o estado de draw). Medindo o intervalo real entre
  apresentações (`cvk_stall.c` agora loga todo quadro ≥ 100 ms, com a divisão do submit: gravação, espera pela GPU e
  cópia de volta): ~430 ms por quadro, dos quais ~420 ms **copiando de volta** os storage buffers que a GPU escreveu
  (`cvk_buf_reset`). Os chunks de `cvk_buf.c` ficavam na VRAM via resizable BAR, e a CPU lê VRAM sem cache.
- **Correção (`cvk_buf.c`):** os chunks vão para memória do sistema *host-cached* (a de leitura de volta), com a
  visível+coerente como reserva. Rota `ponte` até o quadro 1440: cópia de volta 2.535 → 44 ms, espera pela GPU
  2.588 → 2.619 ms (a GPU lendo vértices/uniforms da RAM não custou nada mensurável), gravação 2.863 → 2.938 ms.
  No diálogo (quadros 1443–1650): nenhum quadro acima de 100 ms (antes ~430 ms cada).
- **VRAM (`cvk_tex.c`, relatório `cvk: image memory`):** memória de imagem por tipo. Rota `ponte` (scale 1.2, FXAA,
  até o diálogo do 1º nível), medido também no kernel (`/proc/<pid>/fdinfo`, `drm-memory-vram`): pico de 764 MiB de VRAM
  do processo e 137 MiB de GTT (os chunks e o staging, agora na RAM). Imagens: 715 MiB, dos quais ASTC descomprimido
  em RGBA8 466 MiB (em BC7 seriam 116 MiB), alvos e texturas sem compressão 212 MiB, BC 14 MiB, depth/stencil 22 MiB.
  As imagens nunca são liberadas (uma por endereço de textura, 242 nesta rota): o crescimento em sessões longas não foi
  medido.
- **Correção de tamanho em `nvnVertexAttribStateSetDefaults` (`src/runtime/nvn_vk/nvn_vk_state.c`):** o `cvk` reutiliza os
  helpers de estado em `nvn_vk_state.c` via `nvn_stub.c`, mas `vattr_defaults` zerava 8 bytes (`wr64(A0, 0)`) enquanto
  `NVNvertexAttribState` ocupa 4 bytes (`cvk_rec.c` lê `n * 4` bytes para `uint32_t vattr[16]`), invadindo 4 bytes além de
  cada estado inicializado. Corrigido para `wr32(A0, 0)`. Verificação pós-correção na rota `ponte` até o quadro 2000:
  `587.432` draws (`0` skipped), `3.870` dispatches (`0` skipped), `153` pipelines gráficos e `10` de compute (`0` failed),
  `6.917` shaders do cache (`0` failed), ASTC na GPU (`1.037` níveis), nenhuma chamada `pending` e apenas 3 quadros
  acima do limite de alerta (`8`, `51` no boot e `787` na entrada da fase).

---

## 19. 60 fps no gameplay
- Medido com a rota `ponte` (`frame_time_overlay = on` numa cópia do `graphics.ini` via `WT_GRAPHICS_CONFIG`): o jogo
  usa o próprio modo de 30 fps (`present_interval = 2`, bit 23 das flags de estado) no título, nos menus, no gameplay e
  nas cenas; carregamentos a 15 (`present_interval = 4`).
- O caminho que já existe resolve: `cutscene_fps = 60` (nome herdado do Bayonetta 3, onde só valia para cenas) faz o
  `display.c` apresentar com intervalo 1 e o `h_frame_clock` recalcular o passo de quadro pelo tempo real. Resultado:
  16,67 ms por quadro, 60 quadros por segundo no gameplay. `RECOMPS_UNCAP` sozinho não muda o intervalo de
  apresentação (`eff_interval`), por isso ficava em 30.
- Velocidade conferida: a rota gravada a 30 fps repetida a 60 (`WT_PLAY_POLLS=2`, novo em `nnhid_replay.c`: um poll
  gravado vale k polls) chega ao mesmo ponto no mesmo instante. Capturas 20 s depois do início da fase, a 30 e a 60:
  mesmo diálogo ("Here, use this!"), mesmo quadro do efeito de vento, mesma câmera.
- Texto do `cutscene_fps` e do `model_lod` no modelo do `graphics.ini` corrigidos para este jogo (o `model_lod` não está
  ligado: `h_model_lod` era do Bayonetta 3).
- `display.c`: `display_probe_frame()` de volta (as sondas `WT_TIMING_PROBE` em `os_threads.c` chamam e o link falhava).

---

## 20. `model_lod = highest` neste jogo
- O seletor de LOD de modelos foi encontrado por rastreio dinâmico (detalhes em `docs/re_notes.md`, "LOD de modelos"):
  `f_710142c8d8` decide o nível por vista e liga o bit dele na máscara de níveis da vista; o argumento `w6` força um
  nível (`>= 0`) ou deixa a escolha pela distância (`< 0`).
- `tools/lifter/recomp_eh.py`: `MODEL_LOD_SIG` (as 8 primeiras instruções, únicas no `.text`) aponta as 4 chamadas do
  seletor para `h_model_lod`; `src/hooks/hooks_resolve.c` acha o original pela mesma assinatura
  (`hooks_resolve_model_lod`). Sem endereço fixo no código.
- `src/hooks/hooks_gfx.c` `h_model_lod`: com `highest`, troca `w6 < 0` por `0` e chama o seletor original, ou seja, usa o
  caminho de nível forçado do próprio jogo (estado, cross-fade e máscara coerentes). `game` não muda nada. O menu do PC
  continua mudando `game_model_lod` ao vivo.
- Medido na rota `ponte` (1.400 quadros, `profile = custom`, scale 1.2): índices desenhados 491 M -> 1.030 M (2,1x), o
  mesmo número de draws (~303 mil), espera pela GPU 2.086 -> 2.145 ms (+3 %, RX 9070 XT). Capturas no mesmo instante:
  sem buracos, cintilação ou geometria quebrada; a diferença visível neste trecho é pequena (o estilo do jogo esconde
  a geometria). Objetos que o jogo esconderia além da última distância passam a ser desenhados.
- `src/runtime/cvk/cvk_drawtrace.c` (ferramenta de engenharia reversa, desligada sem a variável): `CVK_DRAW_TRACE=1`
  agrupa os draws pela cadeia de chamadas do guest; `=2` acompanha os objetos de desenho `P`; `=3`/`=4` armam um
  breakpoint de escrita por hardware (`perf_event_open` com `sigtrap`) em `P+104` / na máscara de LOD e dizem que
  função do guest escreveu.

---

## 21. LOD de modelos e 60 fps pelo mini-SDK
- O SDK passa a ser dono do conhecimento e da lógica; os hooks só são o ponto de entrada no quadro do jogo:
  - `SDK/graphics/model_lod.hpp` + `src/sdk/model_lod.cpp`: `model_lod_forced_level` (regra pura: `highest` troca
    "pela distância" por nível 0; um nível que o jogo força continua valendo), `find_model_lod_selector` (pela
    assinatura, tenta primeiro o offset conhecido), `get_model_manager_vaddr` / `read_model_manager_forced_level`.
  - `SDK/core/time.hpp` + `src/sdk/time.cpp`: `compute_real_time_frame_step` / `apply_real_time_frame_step` (o passo pelo
    tempo medido, preso em [1/16, 2], zera o passo devido e o acumulado), `game_in_30fps_mode` (bit 23 das flags de
    estado), `read_game_clock_override`.
  - `src/sdk/offsets.hpp`: seletor `0x142c8d8` e sua assinatura, gerente `0x50be1a0`, nível forçado `+0x350`, flags
    `0x1db5260`, limites do passo.
  - `SDK/cereza_sdk_c.h` + `src/sdk/c_api.cpp`: entradas em C para os hooks. `libcereza_sdk.a` agora é ligada ao
    `libgame.so` (`build_game.py` roda `build_sdk.sh` antes e liga com `-lstdc++`).
- Hooks finos: `h_model_lod` (`hooks_gfx.c`) pede ao SDK o seletor e o nível; `h_frame_clock` (`hooks_timing.c`) usa o SDK
  para o modo 30 fps, o `clock_override` e o passo (saíram os `TM_OFF_*` e as contas). `hooks_resolve.c` fica só com a
  busca da função original do frame clock e `hooks_find_lifted_fn`.
- Uma fonte só para os dados: `tools/qa/extract_symbols.py` acha o seletor (assinatura), o gerente (pelo reset do laço
  principal: `adrp/ldr` + `mov w, #-1` + `str w, [x, #0x350]`) e as flags do modo 30 fps (logo após a chamada do frame
  clock), e grava em `SDK/symbols.toml`; o lifter (`recomp_eh.py`) lê a assinatura de lá.
- Por que não só dados: o laço principal (`f_7100fe37e4`, `0x7100fe55c0`) põe `-1` no nível forçado do gerente a cada
  quadro; uma escrita de fora do quadro não se mantém. O hook no seletor é o ponto dentro do quadro.
- Verificado: `sdk_test.sh` (bloco 11 novo: regra de nível, seletor achado num `.text` simulado, gerente, passo por tempo
  real com teto e sem medida, modo 30 fps); rota `ponte`: `game` 494 M / `highest` 1.024 M índices (igual ao hook
  anterior); 60 fps (`cutscene_fps = 60`): 16,67 ms por quadro no gameplay e o mesmo instante da rota a 30 fps
  (captura 20 s após o início da fase).

---

## 19. Overlay de informações no jogo (`info_overlay = off | fps | full`)
- **Opção**: `info_overlay` no `graphics.ini` (lida a cada quadro, aplica ao vivo), linha "Info overlay" na página Graphics do menu F1 e no
  esquema do launcher (paridade checada pelo `audit.sh`). `fps`: só a taxa de quadros. `full`: também tempo de quadro, resolução
  (a do jogo > a da janela), anti-aliasing + filtro de escala em uso ("SMAA 1x + FSR 1 (sharpness 40 %)"), frame generation, sync e GPU.
  Com frame generation ligado e mais imagens na tela que quadros do jogo, o título vira "60 > 120 fps".
- **Mostra o valor efetivo**, não o do arquivo: com `profile = low` o runtime força `resolution_scale = 0.5`, vsync `clock` e sem
  anisotropia, e é isso que o overlay mostra (as linhas do menu F1 ficam travadas).
- **Peças**: `src/runtime/overlay_draw.c/.h` (a caixa, desenhada na CPU com a Source Sans do menu, só ASCII), `cvk/cvk_stats.c`
  (contadores e texto; a caixa só é redesenhada quando o texto muda, ~2 vezes por segundo), `pcmenu_vk.c` (agora com dois slots de
  staging: painel do menu e overlay; `pcmenu_vk_overlay`), `cvk_swap.c` (`record_extras`: dica de pausa e overlay sobre o quadro).
- **Pós-processamento**: o overlay e a dica de pausa agora também aparecem com `cvk_post` ligado (AA e filtros), que termina com a imagem
  em `PRESENT_SRC`: `record_extras` leva a imagem a `TRANSFER_DST` e de volta. Isso fecha a limitação da dica de pausa registrada na seção 16.
- **Para o frame generation**: o contador "exibidas" (`cvk_stats_shown_frame`) é chamado em `record_blit`, ou seja, só para o quadro do
  jogo. Quando o quadro gerado for apresentado por outro caminho, esse caminho deve chamar `cvk_stats_shown_frame()` uma vez por
  imagem exibida; o resto (título "A > B fps") sai sozinho.
- **Verificado**: harness com Vulkan real (RADV, RX 9070 XT) que passa por `cvk_stats` + `overlay_draw` + `pcmenu_vk_overlay` e lê de volta
  (4 combinações: FG + FSR 1 + SMAA, só FPS, sem FG, FXAA + Lanczos) e o jogo real com SMAA + FSR 1 + `full` num `.ini` temporário
  (`WT_GRAPHICS_CONFIG`), capturando a janela: caixa no canto superior esquerdo, números batendo com o log do motor.

---

## 20. Frame generation no menu F1 e no launcher
- **Uma linha Off / On** ("Frame generation", página Graphics, logo depois de Anti-aliasing) no menu F1 e no esquema do launcher
  (`frame_generation`; a paridade é checada pelo `audit.sh`). O texto de ajuda descreve o framegen do próprio motor (profundidade +
  fluxo óptico, `cvk_fg.c`); o antigo falava das DLLs da AMD/NVIDIA e do `witch-time.exe`, da versão de Windows. O `graphics.ini` gerado
  (`gfx_options.c`) ganhou a documentação nova da chave.
- **Não expostos**: `frame_generator` (fsr | dlss) e `frame_generation_hud` não se aplicam ao framegen do motor (não há DLL de fabricante nem quadro sem HUD).
  Continuam no arquivo, marcados como "mantidos para arquivos antigos", e ocultos no menu e no launcher.
- **Launcher**: `frame_generation` saiu de `UNSUPPORTED_OFF` (o launcher o desligava ao salvar); agora preserva o que está no arquivo.
- **Estado do motor**: `cvk_fg_active()` (`frame_gen != 0`) ainda não é chamado pelo present; ligar a opção só tem efeito visível
  quando o `cvk_fg_step` for ligado ao `cvk_swap.c` (e o quadro gerado chamar `cvk_stats_shown_frame()`, ver seção 19).
- **Verificado**: harness do menu (a página Graphics com 7 linhas na ordem certa, navegação, F1), renderização da página, launcher
  (leitura e gravação sobre uma cópia do `graphics.ini`, diff mínimo), `options_sync` 16 x 16 e `audit.sh`.

---

## 22. Geração de quadros (`cvk_fg.c`) ligada à apresentação
- O `cvk_fg` (fluxo óptico hierárquico + interpolação em compute) não era chamado por nada: com `frame_generation = on`
  o overlay dizia "on", mas a tela recebia só os quadros do jogo.
- `cvk_swap.c` `cvk_swap_present`: com `frame_generation = on`, swapchain FIFO (vsync `on`/`display`) e o jogo
  apresentando a cada 2 refreshes ou mais (o modo 30 fps; `display_interval_effective()` novo em `display.c`), a imagem
  intermediária (`cvk_fg_step`) é apresentada antes do quadro real; na FIFO a segunda espera o refresh seguinte. A 60 fps
  num monitor de 60 Hz não há refresh para ela, e no MAILBOX ela seria trocada na hora: nos dois casos nada é gerado.
  Só fluxo óptico: os vetores de câmera (`cvk_fg_track_camera`, matrizes adivinhadas do UBO) continuam desligados até
  serem verificados neste jogo. `cvk_fg_report` entrou no relatório.
- `fg/fg_interp.comp`: onde as duas amostras deslocadas discordam (o fluxo errou: membros, personagens com fade,
  partículas), mostra o pixel do quadro atual em vez de misturar os dois (a mistura era uma imagem dupla/fantasma).
- `cvk_diag.c`: com `CEREZA_SHOT_WINDOW=1`, a imagem gerada vai para `<nome>.mid.ppm`, ao lado do quadro real.
- `build_game.py`: `cvk_fg_src.c` recompila quando um shader de `fg/` muda.
- Medido na rota `ponte` (modo 30 fps, vsync display): 1.277 imagens geradas, uma por quadro do jogo; overlay
  "30 > 60 fps". Quadros 1249 / gerado / 1250: cenário igual aos reais; Jeanne dançando deixou de virar fantasma
  (sobram pixels soltos na borda dos membros); as partículas aparecem em vez de piscar.
- Limites: o fluxo é casamento de blocos 3x3 com busca gulosa a partir de zero, fraco em membros finos e fundo liso;
  o HUD também é interpolado; a imagem gerada atrasa o quadro real em um refresh (latência).

---

## 21. Frame rate: uma linha 30 / 60 / 90 / 120 (o 30 é o original)
- **Medido no jogo real** (FPS que o overlay mostra na jogabilidade, `WT_SEQ` até o gameplay): `cutscene_fps=30, frame_rate=60` → **30 fps**
  (o jogo como foi feito; o log diz `cena=30fps`); `cutscene_fps=60, frame_rate=60` → **60**; `cutscene_fps=30, frame_rate=120` → **30**
  (`frame_rate` sozinho não faz nada); `cutscene_fps=60, frame_rate=120` → **120**. No Cereza tudo roda no modo de 30 fps do jogo, que só
  `cutscene_fps = 60` deixa. O texto antigo ("frame_rate = 60: the game as made") era do Bayonetta 3. O jogador também observa que algumas
  cenas, as telas de carregamento e os menus atualizam a 15 fps no jogo original; nenhuma opção muda isso.
- **Menu F1 e launcher**: as linhas "Cutscene frame rate" (30/60) e "Frame rate (experimental)" (60/90/120), que isoladas enganavam, viraram
  **uma linha "Frame rate" com 30 (original), 60, 90 e 120** (`fps` no menu e no esquema; `A_FPS`). Escolher um valor grava os dois valores
  certos: 30 → `cutscene_fps=30, frame_rate=60`; 60 → `60, 60`; 90 e 120 → `cutscene_fps=60, frame_rate=N`. A linha é lida dos dois
  (sem `cutscene_fps = 60` mostra 30). 30 <-> 60 aplica na hora (`game_cutscene_fps`); ir para 90/120 ou sair deles pede reinício.
  Os dois campos antigos continuam na tabela, sem página. O runtime não mudou: só a camada de opções.
- **graphics.ini**: documentação de `frame_rate` e `cutscene_fps` reescrita (a relação entre as duas e os 15 fps do original).
- **Verificado**: 14 verificações do mapeamento do menu (leitura dos dois campos, gravação, reinício) com um ini falso; launcher
  (tabela de conversão, leitura e gravação sobre cópia do `graphics.ini`, ida e volta 60 -> 120 -> 30 sem deixar diferença); `options_sync` 15 x 15.

---

## 22. Overlay: o estado real do frame generation
- **Sintoma**: Frame rate 60 + frame generation ligado mostrava "60 fps" e "Frame gen: on", sem "> 120".
- **Causa (não é bug do framegen)**: o present só gera quando o jogo apresenta a cada 2 ou mais batidas do relógio e com swapchain FIFO
  (`fg_wanted` em `cvk_swap.c`). No Linux o runtime não tem fonte de vblank e cadencia num relógio próprio de **60 Hz** (mesmo com
  monitor de 144 Hz): a 30 fps sobra uma batida (30 -> 60), a 60 fps não sobra nenhuma (`present_interval=2 -> eff=1`). E o FIFO
  só é usado com vsync **On** ou **Display**; com Auto (o padrão), Clock, Off ou Mailbox o framegen também fica parado.
- **Correção**: `cvk_swap_fg_state()` (os mesmos testes de `fg_wanted`, um a um) e a linha "Frame gen" do overlay passa a dizer:
  `on, generating` / `on, idle: no free refresh (30 fps only)` / `on, idle: needs vsync On or Display` / `on, paused` / `off`.
  Textos de ajuda do menu F1, do launcher e do `graphics.ini` dizem do que ele precisa (Frame rate 30 e vsync On ou Display).
- **Não alterado**: a lógica do framegen. Gerar 60 -> 120 num monitor de 120/144 Hz pediria um relógio de cadência de 120 Hz com o jogo
  liberado a cada 2 batidas, ou uma fonte de vblank real no Linux.

## 23. Frame generation 60 → 120 (Frame rate 60 + framegen)

- `src/runtime/gfx_options.c`: `g_fg_clock` / `gfx_fg_clock()`. Decidido uma vez no início: framegen ligado,
  `cutscene_fps = 60` e `frame_rate = 60` → o relógio passa a 120 (como `frame_rate = 120`) e o log diz
  "frame rate 60 + frame generation: a 120 Hz clock". `WT_FG_CLOCK=0` desliga. O protótipo `WT_FG_DOUBLE` saiu.
- `src/runtime/display.c` `eff_interval`: com `gfx_fg_clock()`, o jogo a 60 recebe 2 batidas de 120; a do meio é do quadro gerado.
  Desligar o framegen com o jogo rodando mantém o jogo a 60 (o relógio só muda no próximo início).
- Textos: ajuda do framegen no menu F1 (`pcmenu.c`), no launcher (`options_schema.py`) e no `graphics.ini` padrão.
- Medido no jogo real: Frame rate 60 + framegen → overlay "60 > 120 fps", "on, generating", `eff=2 pace_hz=120`;
  Frame rate 60 sem framegen → `eff=1 pace_hz=60` (como antes). Lisura a 144 Hz sem VRR não medida.
- Estudo, opções e riscos: `docs/framegen_120hz.md`.

---

## 24. Auditoria: `src/runtime/` entra na varredura de limites

- `tools/qa/audit.sh`: nova etapa 4/8 varre `src/runtime/` com allowlist para código gerado/vendored
  (`third_party/`, `gen/`, `gen_static/`, `split/`, `posix/`, `macos/`), aplica o teto de 450 aos motores e mantém
  o teto de 300 dos orquestradores na etapa 2. `cvk/cvk_internal.h` entrou na lista de contratos (≤ 120).
- **Baseline de dívida conhecida**: os 12 arquivos acima de 450 e `cvk_internal.h` emitem `⚠️ AVISO` em vez de erro,
  mantendo a auditoria 100% verde. Qualquer arquivo **novo** acima do teto é `❌ ERRO` (anti-regressão).
- **Verificado**: `bash -n`, `audit.sh` (0 erros / 14 avisos), `sdk_test.sh` 6/6, `options_sync` 16/16;
  arquivo-probe de 451 linhas em `src/runtime/` resultou em `Erros: 1` / auditoria reprovada, removido em seguida.
- `ROADMAP.md` §3: números desatualizados corrigidos (4 refatorações já concluídas, 12 arquivos > 450 com as
  contagens atuais, 20 na faixa 351–450), matriz de progresso atualizada e pendências de sala limpa registradas.
- **Não alterado**: nenhum arquivo de runtime, nenhum teto do `AGENTS.md`, nenhuma regra preexistente do `audit.sh`.

---

## 25. Mini-SDK: módulo de runtime, memória tipada e biblioteca de saves

Análise de viabilidade em `docs/sdk_game_state_analysis.md`; espelhos no `ROADMAP.md` (Fase 7) e em
`docs/roadmap-cereza-sdk.md` (Fase 6).

- **F0 — compilação incremental**: `tools/build/build_sdk.sh` passou a gerar um `.d` por objeto (`-MMD -MF`) e
  compara cada dependência com o `.o`. `src/sdk/offsets.hpp` ficou só com `GUEST_MAIN_MODULE_BASE`,
  `GUEST_SDK_MODULE_BASE` e `MAIN_TEXT_SIZE`; `offsets_time.hpp` isola o `FrameClock`, os offsets de LOD foram
  para `model_lod.cpp` e 5 `.cpp` sintéticos deixaram de incluir `offsets.hpp`. Medido: tocar `offsets_time.hpp`
  recompila **1** unidade; `game_anchors.hpp` → **1**; `SDK/core/runtime.hpp` → **2** (Regra 3 atendida).
- **F1 — memória**: `SDK/core/memory.hpp` ganhou `read_guest_u8/u16/i32/f64`, `read_guest_ptr`,
  `read_guest_bytes`, `read_guest_cstring` e `write_guest_u32/u64`. `memory_scan.cpp` extraiu o AOB genérico
  (`find_signature_in_text`) que antes era local a `model_lod.cpp`; a API pública do LOD não mudou.
- **Módulo de runtime (novo)**: `SDK/core/runtime.hpp` + `src/sdk/runtime.cpp`. `GameAddress` (12 slots),
  `AddressSource` (`STATIC_LAYOUT`/`SIGNATURE`/`POINTER_CHAIN`/`CAPTURED`), `GameAnchor` (15 âncoras) e
  `GameSignature`. `runtime_initialize` resolve layout/AOB/cadeias com o jogo aberto; **`runtime_capture`**
  registra endereços descobertos empiricamente (vida, itens, mapa, play time); `runtime_read_pointer`,
  `runtime_probe`, `runtime_anchor` e `runtime_find_signature` são as primitivas de descoberta. Estado em
  `std::atomic`, sem alocação no frame, offsets exclusivamente em `src/sdk/`.
- **Ponte C**: `SDK/cereza_sdk_c.h` + `src/sdk/c_api.cpp` expõem 12 entry points `cereza_sdk_runtime_*` e
  `cereza_sdk_save_*` para hooks, menu F1 e launcher.
- **F2 parcial**: `src/sdk/save_library.cpp` enumera `SlotData_*.dat` e lê o nome da área em `0x8DC`.
  Horas/capítulo ficam em `0` até descoberta empírica (`// shortcut:` documentado, a ligar a
  `runtime_capture(GameAddress::PLAY_TIME, ...)`).
- **Builds e QA**: `SDK/CMakeLists.txt` e `build_sdk.sh` atualizados; `sdk_test_runtime.cpp` e
  `sdk_test_saves.cpp` (saves sintéticos em diretório temporário, `static_assert` de POD) integrados ao
  `sdk_test.sh`. `git diff --check`, `audit.sh` (0 erros) e `sdk_test.sh` (100%) verdes.
- **Não alterado**: nenhum arquivo de `src/runtime/`, nenhum hook, nenhum offset de entidade descoberto
  (F4 segue pendente). As âncoras novas são metadados locais, catalogados pelo gerador em #26.

---

## 26. F3: catálogo de âncoras, xrefs e mundo ao vivo

- **`tools/qa/extract_symbols.py` + `tools/qa/state_anchors.py` (novo)**: as 20 âncoras de estado
  (capítulo, mapa, itens, vida/magia, save) passaram a ser **geradas** do `main.elf` local e escritas em
  `SDK/symbols.toml` (`[sdk.state_anchors]`). O gerador faz **um único passe** sobre o `.text` (~1 s) e
  reutiliza o mapa de xrefs para as buscas antigas e novas; saída determinística, todos os valores
  pré-existentes do catálogo preservados. `extract_symbols.py` caiu de 398 para 329 linhas com a separação.
- **Xrefs e candidatos**: `[sdk.state_anchors.xrefs]` registra os call sites de `CORE_CHAPTER_NAME_%02d` (2),
  `CORE_CHAPTER_%02d` (2), `CORE_MAP_NAME_%04d` (3) e `CORE_MAP_NAME_%02d%02d` (6);
  `[sdk.state_anchors.candidates]` lista 7 globais próximos, marcados como **candidatos não confirmados**
  (ponto de partida para watchpoints na F4). Metadados também em `docs/re_notes.md` §7.
- **Paridade anti-regressão**: `tools/qa/anchors_sync.py` (novo) compara `symbols.toml` com
  `src/sdk/game_anchors.hpp` e roda na etapa 7/8 do `audit.sh`. Medido: alterar 1 offset no header
  resulta em `exit=1` com a divergência apontada; restaurado em seguida.
- **API de mundo ao vivo**: `SDK/gameplay/world.hpp` + `src/sdk/world_state.cpp` — `WorldSnapshot`
  (capítulo, `map_id`, chaves `CORE_CHAPTER_%02d` / `CORE_MAP_NAME_%04d`, nome lido da guest),
  `format_chapter_key`, `format_map_key`, `read_world_state`. `GameAddress` ganhou `MAP_ID` (13 slots):
  cada campo vem de um endereço **capturado isoladamente**, sem inventar layout de struct da engine.
- **Ponte C**: `CerezaWorldSnapshot`, `cereza_sdk_world_read`, `cereza_sdk_world_map_key` e
  `cereza_sdk_world_chapter_key`, com `static_assert` de ABI entre o POD C e o C++.
- **QA**: `sdk_test_world.cpp` (memória guest sintética, `static_assert` de POD/ABI, chaves e ponte C)
  integrado ao `sdk_test.sh`; `git diff --check`, `audit.sh` (0 erros) e `sdk_test.sh` (100%) verdes.
- **Não alterado**: nenhum arquivo de `src/runtime/`, nenhum hook; nenhum offset de entidade confirmado.
  O texto localizado do mapa continua vindo das tabelas de mensagem do RomFS (fora do escopo).

---

## 27. F4: descoberta empírica de estado e leitura de vida/itens/condições

- **`tools/qa/state_probe.py` (novo, 297 linhas)**: snapshots numéricos `CZSP1` da memória guest via
  `/proc/<pid>/mem` (Linux First) ou de um dump do SDK. `diff` compara dois momentos com heap limitado
  (varre o `.bss` de 51 MiB sem explosão de memória), interpreta cada palavra como `u32` e `f32` e
  ranqueia por `damage` / `item` / `time` / `area` / `all`. `candidates` cruza os 7 globais estáticos
  de `symbols.toml`; `--emit-capture` imprime linhas `runtime_capture(GameAddress::…, 0x…)`.
  `--selftest` (dano u32/f32, item +1, tempo +1, roundtrip do snapshot) integrado ao `audit.sh` 7/8.
- **Caminho alternativo no SDK**: `SDK/core/probe.hpp` + `src/sdk/state_probe.cpp` —
  `probe_dump_region(path, vaddr, size)` com buffer estático de 4 KiB (zero alocação no frame, Regra 5.4),
  exportado em C por `cereza_sdk_probe_dump`. Cobre o caso de `ptrace_scope` bloquear `/proc/<pid>/mem`.
- **Slots e consumidor**: `GameAddress` ganhou `CEREZA_HEALTH`, `CEREZA_MAGIC`, `CEREZA_CONDITION`,
  `CHESHIRE_STAMINA`, `CHESHIRE_CONDITION` e `ITEM_COUNT` (19 slots). `SDK/gameplay/state.hpp` +
  `src/sdk/game_state.cpp` expõem `GameStateSnapshot` (vida, magia, stamina, condições, itens,
  segundos de jogo), `format_play_time` (`HH:MM:SS`) e `read_game_state()`, com um flag `valid` por
  campo. Ponte C: `CerezaGameStateSnapshot` + 2 entry points, `static_assert` de ABI.
- **Integração ponta a ponta verificada**: um dump produzido por `probe_dump_region` sobre memória
  sintética foi lido por `state_probe.py`; `candidates` apontou `main+0x5039eb0` mudando `100 → 87`,
  `diff --kind damage` ranqueou `0x7105039eb0` e `--emit-capture` gerou a linha de captura.
  Artefatos ficaram em `/tmp/opencode` e foram removidos.
- **QA / builds**: `sdk_test_game_state.cpp` (estado vivo, formatador de horas, formato CZSP1, ABI C)
  integrado ao `sdk_test.sh`; `build_sdk.sh` e `SDK/CMakeLists.txt` atualizados; `static_assert`s de
  contagem de `GameAddress` ajustados para 19. `audit.sh` 0 erros, `sdk_test.sh` 100%.
- **Não alterado**: nenhum arquivo de `src/runtime/`, nenhum hook, nenhum offset confirmado. A
  confirmação dos 7 candidatos com o jogo aberto segue pendente (runbook em
  `docs/sdk_game_state_analysis.md`); um `+1` é ambíguo entre tempo e item e exige decisão humana.

---

## 28. F5: página "Infos" em arquivo próprio + telemetria do SDK

- **`launcher/ui/tabs/infos.py` (novo)**: aba **"Infos"** à parte, registrada em
  `launcher/ui/tabs/__init__.py` e `launcher/ui/window.py` ao lado de "Game Chronicle". Somente
  leitura, `QTimer` de 1 s, quatro seções: *Live state*, *Saves*, *Runtime and discovery* e
  *Source*. Campos sem endereço capturado ou com o jogo fechado mostram `—` (nunca inventa valores).
- **`launcher/core/infos_data.py` (novo)**: lógica de dados **separada da UI**, stdlib puro (sem
  PyQt6), testável por `--selftest` no `audit.sh`. Lê a telemetria `key=value`, os
  `SlotData_*.dat` de `userdata/save` (nome da área em `0x8DC`) e conta âncoras/xrefs/candidatos
  de `SDK/symbols.toml`.
- **Produtor**: `src/sdk/infos_export.cpp` + `infos_export.hpp` — `cereza_sdk_infos_write` serializa
  `read_game_state()`, `read_world_state()`, `storage_read_library()`, `runtime_ready_count()` e os
  19 `GameAddress` em `logs/infos.txt`; `cereza_sdk_infos_tick` é chamado por `h_frame_clock` a cada
  `WT_INFOS_EVERY` quadros (padrão 600) e é **opt-in** por `CEREZA_INFOS_FILE`, definido por
  `launcher/core/runner.py`. `getenv` em cache, zero alocação, sem I/O no quadro comum.
- **Ponte C**: dois novos entry points em `SDK/cereza_sdk_c.h` / `c_api.cpp`; um include e **1 linha**
  com marcador `// [extra]` em `src/hooks/hooks_timing.c`.
- **QA / i18n / docs**: `sdk_test_infos.cpp` integrado ao `sdk_test.sh`; `infos_data.py --selftest`
  na etapa 7/8 do `audit.sh`; novos textos em `en.json` / `pt_BR.json`; `CEREZA_INFOS_FILE` e
  `WT_INFOS_EVERY` em `docs/env_vars.md`; `ROADMAP.md` (Fase 7), `docs/sdk_game_state_analysis.md`
  (§6/F5) e `docs/roadmap-cereza-sdk.md` atualizados.
- **Verificado**: `MainWindow` em Qt offscreen com a aba Infos registrada, selecionada e renderizada;
  integração ponta a ponta SDK → `infos.txt` → `infos_data.py` (vida `87.5`, itens `12`,
  horas `12:34:56`, capítulo `7`, mapa `TO_FOREST`); `audit.sh` 0 erros, `sdk_test.sh` 100%.
- **Não alterado**: nenhum offset de entidade confirmado; os valores ao vivo dependem de
  `runtime_capture` (F4 com o jogo aberto). A escrita da telemetria é síncrona a cada N quadros
  (`// shortcut:` documentado) e pode passar para uma thread própria se a página exigir < 1 s.

---

## 29. Confirmação empírica com o jogo aberto: candidatos refutados

- **`tools/qa/state_confirm.py` (novo)**: lança `build/cereza-game` como **processo filho**
  (exigido por `ptrace_scope=1` para ler `/proc/<pid>/mem`), espera `WT_FRAMELOG=60`
  chegar a 20 marcas (~1200 quadros, dentro do gameplay) e tira dois snapshots de 240
  páginas (983.040 bytes) em `main+0x5000000..0x50F0000`. `WT_USERDATA` aponta para uma
  cópia em `/tmp/opencode`: o save real nunca é escrito.
- **Duas execuções independentes** (rota `fps`, frame-marks 20→48 e 21→33) mostraram os
  **7 candidatos estáticos inalterados**: `0x5039eb0`, `0x5039eb8`, `0x503a0a0`,
  `0x50419e0`, `0x5041d10`, `0x5041d48`, `0x5079734` contêm ponteiros/tabelas
  (`0x1D50000`, `0x1D5F000`, `0xFFFFFFFF`, `0`), não estado de jogo. Foram **refutados**.
- **Catálogo atualizado**: `extract_symbols.py` agora escreve a seção
  `[sdk.state_anchors.candidates]` com aviso explícito de refutação; `symbols.toml`
  foi regenerado (paridade `anchors_sync.py` mantida em 20/20).
- **Correção do heurístico por evidência real**: ponteiros como `main+0x50cd1b0`
  (`896856144 → 896856112`) entravam em `damage` porque lidos como `f32` viram denormais
  que "caem". `state_probe.py` passou a exigir `f32 >= 1.0` no ramo float e `u32 <= 1e6`
  em `item`/`time`; `--selftest` ganhou o caso do ponteiro e continua verde. O re-diff
  sobre os snapshots reais agora lista apenas contadores pequenos plausíveis.
- **Endereços observados mudando** (semântica **não** confirmada) e o método ficam em
  `docs/re_notes.md` §9 e `docs/sdk_game_state_analysis.md` §6. `ROADMAP.md` (Fase 7) e
  `docs/roadmap-cereza-sdk.md` (Fase 6) registram o resultado e a pendência.
- **Não alterado**: nenhum `runtime_capture` com endereço real foi executado — a página
  Infos continua mostrando `—` em vida/itens/condições, como desenhado. Próximo passo é
  uma rota com **dano determinístico** e dois snapshots antes/depois.

---

## 30. Validação da telemetria no jogo real (e correção do bootstrap)

- **Build incremental**: `tools/build/build_game.py` recompilou 1 unidade
  (`hooks_timing.c`), relinkou `libgame.so` (176 MB) com o `libcereza_sdk.a` novo e
  relinkou `cereza-game`. O código liftado (446 `c_*.c`) não foi recompilado.
- **Execução real**: jogo como processo filho, `WT_SHOW=0`, rota `fps`,
  `CEREZA_INFOS_FILE=logs/infos.txt` (o caminho exato que `runner.py` define),
  `WT_INFOS_EVERY=120`, `WT_USERDATA` em cópia temporária. `logs/infos.txt` foi
  produzido pelo próprio jogo com 48 chaves, lido por `infos_data.py` e renderizado
  pela aba Infos em `MainWindow` offscreen (HTML de 10.981 bytes).
- **Resultado**: `runtime_ready_count=4`, `addr_time_manager=7101db5750`,
  `addr_clock_override=7101d5bbd8`, `addr_tick_frequency=71050ccae8` e
  **`addr_model_lod_selector=710142c8d8`** — a assinatura AOB do seletor de LOD foi
  confirmada no binário real. Os 15 endereços ainda não capturados saem `0`, como desenhado.
- **Bug encontrado pela validação e corrigido**: na primeira execução todos os `addr_*`
  eram `0` porque nada inicializava o registry dentro do jogo. `src/sdk/infos_export.cpp`
  passou a fazer um **bootstrap único** de `runtime_initialize()` no primeiro
  `infos_tick()` (`std::atomic<bool>::exchange`, sem custo por quadro).
  `sdk_test_infos.cpp` agora asserta que `addr_time_manager` deixa de ser zero após o tick.
- **Reprodutibilidade**: `tools/qa/state_confirm.py` passou a definir `CEREZA_INFOS_FILE` /
  `WT_INFOS_EVERY` e a imprimir o resumo da telemetria ao final, validando descoberta
  de endereços e telemetria com um único comando. `logs/` é ignorado pelo git
  (`.gitignore:80`); nenhuma telemetria é versionada.
- **Verificado**: `build_sdk.sh` + `sdk_test.sh` (11 suítes, 100%), `build_game.py` OK,
  `state_probe` / `anchors_sync` / `infos_data --selftest` OK, `audit.sh` 0 erros,
  `MainWindow` Qt offscreen lendo o arquivo real, `git diff --check`.
- **Não alterado**: nenhum endereço de entidade (vida/itens/condições) confirmado;
  a aba Infos continua mostrando `—` nesses campos.

---

## 31. Consolidação final (revisão do diff das seis frentes)

Revisão completa do diff acumulado (entradas #24 a #30) e acerto dos estados finais.

- **ROADMAP.md**: título da Fase 7 atualizado para "F0–F5 + validação real entregues"; item de QA
  passou a listar as seis suítes novas; bloco "Diagnóstico" corrigido (a leitura real da guest
  agora envolve dez `.cpp`, não quatro); acrescentada a tabela **Estado final da Fase 7** com as
  oito frentes e a única pendência; nova linha na Matriz de Progresso para o Mini-SDK de Estado
  de Jogo.
- **`docs/sdk_game_state_analysis.md`**: a tabela de fases (§5) foi marcada como plano histórico,
  com nota de que as seis frentes foram entregues e validadas; intro, §6 e §7 já refletiam o estado real.
- **`tools/qa/audit.sh`**: comentário no `KNOWN_DEBT` explicando que o baseline é um superconjunto
  deliberado (tolerada a refatoração concorrente de `hostrt.c` / `nncxxrt.c` ou um eventual revert).
- **Revisão do diff**: 37 arquivos rastreados modificados + 44 novos. Além das seis frentes, o diff
  contém uma **refatoração concorrente de outra sessão** (`hostrt.c` 911→18 linhas em `hostrt_*.c`,
  `nncxxrt.c` 947→41 linhas em `cxxrt_*.c`, `docs/hostrt-modules.md`, `docs/cxxrt-modules.md`,
  `UPSTREAM.md`, `hostrt.h`) — **não foi tocada por esta revisão** e foi preservada.
- **Verificação final**: `sdk_test.sh` 100% (11 suítes), `audit.sh` 0 erros / 12 avisos,
  `build_sdk.sh` e `build_game.py` incrementais OK, `MainWindow` Qt offscreen, `git diff --check`
  limpo, 0 headers `SDK/` >120, 0 `.cpp` `src/sdk/` >300, 0 arquivo `launcher/`/`tools/qa/` >350.
  Nenhum dump, save, chave, telemetria ou artefato de build foi versionado.
- **Onde retomar**: ver entrada #32 — `tools/qa/state_damage.py --interactive` substitui
  a necessidade de gravar uma rota com dano. A infraestrutura inteira já está pronta;
  falta apenas esse passo empírico para a aba Infos deixar de mostrar `—` em vida/itens.

---

## 32. Detector de dano por rajada de snapshots (2026-11-30)

Problema: não há hook/cheat de dano no runtime e gravar uma rota com dano exige alguém
jogando. A confirmação semântica foi transformada em **detecção automática de forma**.

- **`tools/qa/state_damage.py` (novo)**: amostra a memória guest em rajada
  (`--samples N --interval S`) durante o jogo real, monta a série temporal de cada palavra
  (`u32` e `f32`) e pontua campos com **forma de HP** (platô → queda discreta → platô).
  Descarta timers (só sobem), posições (mudam sempre), ponteiros (u32 grande / f32 denormal),
  flags 0/1, estáticos e contadores de quadro. Suporta `--route` (automatizado),
  **`--interactive`** (janela aberta, sem replay, para o jogador levar dano), `--pid` e
  `--emit-capture`; séries ficam em `/tmp/opencode/cereza_damage` (fora do git).
- **Evidência real**: rota `fps`, 14 amostras a 1 s → 10 candidatos, todos **contadores
  regressivos em pares idênticos** (`0x50cd1f4`/`0x50cd1ac` = `11→10→9`;
  `0x50cce14`/`0x50ccdcc` = `4→3→2`) — contagem de quadro/animação, não vida. Filtro
  endurecido com `--min-value 20` / `--min-drop 2`; re-análise offline das séries e nova
  execução de 8 amostras deram **0 candidatos**. Conclusão: a rota `fps` **não provoca dano**
  e o detector não gera falsos positivos.
- **QA**: `--selftest` (vida u32/f32 + 6 casos de descarte) integrado à etapa 7/8 do
  `audit.sh`. `ROADMAP.md` (Fase 7 + Estado final), `docs/sdk_game_state_analysis.md` (§6),
  `docs/re_notes.md` (§9) e `docs/roadmap-cereza-sdk.md` atualizados.
- **Comando que resta**:
  `python3 tools/qa/state_damage.py --interactive --samples 40 --interval 0.5` — jogar,
  levar dano e usar o endereço ranqueado em `runtime_capture(GameAddress::CEREZA_HEALTH, ...)`.
- **Não alterado**: nenhum endereço de entidade confirmado; nenhum `runtime_capture` real
  executado. A aba Infos continua mostrando `—` em vida/itens/condições, como desenhado.

---

## 33. Rota de dano gravada: campos reproduzíveis e captura configurável

O usuário gravou `build/routes/Demage/input.rec` (790 eventos, ~3500 polls, batalha com o
inimigo vermelho) e enviou a screenshot da cena. `state_damage.py` rodou **3×** sobre ela
(100 amostras a 0,5 s, `--wait-frames 2`, filtro relaxado `--min-value 1 --min-drop 1`).

- **Validação determinística**: as duas últimas execuções foram comparadas amostra a amostra
  (`history/run_*.json`). Campos com queda sustentada e **idênticos nas duas**:

  | Endereço | run2 | run3 | 1ª mudança | Subidas |
  |---|---|---|---|---|
  | `main+0x50c1eb4` | `2702→2584` | `2702→2584` | @44 / @45 | **0 / 0** |
  | `main+0x50c1f2c` | `463→438` | `463→438` | @44 / @45 | 1 / 1 |
  | `main+0x50bd4d4` | `1166→784` | `1168→784` | @0 | 0 / 0 |
  | `main+0x50c20e8` / `0x50c0858` | `3500→3473` / `3449` | idênticos | @58 / @48 | — |

  A amostra 46 reúne 23 campos e a 58 reúne 68 — os eventos de combate. Os contadores
  `0x50cba94`/`0x50cba98` (desde a amostra 0) foram descartados corretamente.
- **Melhorias no `state_damage.py`**: `--wait-frames` (começar cedo em rotas curtas),
  `all_series.json` com **todas** as séries, `report.txt` legível, arquivamento em
  `history/run_*.json` (não apaga a execução anterior) e emissão de `CEREZA_STATE_ADDRS`.
- **`src/sdk/runtime.cpp`**: `capture_from_env()` lê `CEREZA_STATE_ADDRS="slot=0x...;"`
  **uma vez** no boot de `runtime_initialize()`, com nomes de `runtime_address_name()`,
  aviso para slots desconhecidos e `AddressSource::CAPTURED`. Nenhum offset derivado do
  dump é gravado no código: os endereços ficam na máquina do usuário (sala limpa).
- **`src/sdk/game_state.cpp`**: os campos de vitalidade são **u32** (não `f32`) — lidos como
  `u32` e convertidos para o `f32` do snapshot. `0xFFFFFFFF` é o sentinela de "campo não
  inicializado" no boot e agora gera `valid=false` (`—` na UI) em vez de `4294967296`.
  `// shortcut:` documentado caso um campo float seja confirmado depois.
- **Validação no jogo real**: `libgame.so` relinkado; execução com
  `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4` produziu `logs/infos.txt` com
  `addr_cereza_health=71050c1eb4`, `runtime_ready_count=5`, `saves_slot_count=3` e
  `cereza_health` real (`4095` no início da rota; `2702→2584` na batalha). A aba Infos
  lê esse arquivo normalmente.
- **QA**: `sdk_test_runtime.cpp` cobre o parser de `CEREZA_STATE_ADDRS` (incluindo nome
  desconhecido), `sdk_test_game_state.cpp` e `sdk_test_infos.cpp` atualizados para `u32`
  e para o sentinela; `sdk_test.sh` 100%. `docs/env_vars.md` ganhou a nova variável.
- **Confirmado pelo jogador (2026-11-30)**: ele descreveu a cena — chega à batalha, **deixa
  um inimigo bater na Cereza**, depois paralisa outro com magia, **sem chamar o Cheshire para
  atacar e sem bater em ninguém**; só a Cereza toma dano e as **pétalas brancas caem**.
  Conclusão: **não existe vida de inimigo nos dados**, todos os campos que caem são da
  Cereza. `main+0x50c1eb4` = `CEREZA_HEALTH` (golpe: −12 @45, −5 @48, −17 @50, −2 @51,
  **−80 @52**, −2 @90, zero subidas).
- **Interpretação refinada**: `main+0x50bd4d4` (queda rápida −218 @49, −80 @50, −68 @51)
  é candidato a **magia gasta na paralisação**; `main+0x50c1f2c` (**+1 @54**) e
  `main+0x50c20e8` / `0x50c0858` (`3500`, com subidas) são **medidores que regeneram**,
  não vida. Ficam documentados como candidatos, **não** mapeados a slots.
- **Persistência local**: `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4` gravado no
  `extra_env` de `config/launcher.ini` via `load/save_launch_options` (preservou `mangohud`,
  `language=pt_BR` e as demais opções). Arquivo ignorado pelo git (`.gitignore:64`), então
  **nenhum offset de dump foi versionado**. `build_launch()` confirma a injeção da variável
  no env do jogo: vida real na aba Infos em todo lançamento.
- **Não alterado**: `gameplay/*.cpp` seguem maquetes sintéticas; os demais campos da aba
  Infos (magia, itens, condições, horas) continuam `—` por não terem endereço confirmado.
  Próximo passo opcional: uma rodada curta olhando o HUD de magia para cravar `cereza_magic`.

---

## 34. Port Windows (8.5/8.5a): revisão do diff, dois bugs e auditoria verde

- **Bug A — vazamento no Linux (regressão do port)**: `nn/nnsdk2.c` alocava com `plat_alloc`
  (no Linux um `mmap` cru, fora da tabela de regiões do stub) e liberava com
  `VirtualFree(p, 0, MEM_RELEASE)`, que no stub só libera regiões registradas → `EINVAL` e
  vazamento de todo `nn::os::FreeMemoryBlock`. Novo par `plat_free(p, size)` em `plat/plat.h`
  (`munmap` no Linux, `VirtualFree(MEM_RELEASE)` no PE).
- **Bug B — deadlock no Windows no primeiro acesso a arquivo**: o `os_rmutex_t` do PE era uma
  `CRITICAL_SECTION`, mas `fs/nnfs.c:18` usa `OS_RMUTEX_INITIALIZER` (zeros) sem `os_rmutex_init()`.
  `CRITICAL_SECTION` zerada é lida como travada. Reimplementado em `platform/os_sync_win.c` como
  `SRWLOCK` + dono atômico (`InterlockedExchange64`) + profundidade — zero-init válido, mesmo
  algoritmo do Linux. Reproduzido com mingw-w64 + wine: antes **deadlock**, depois 1,6 M travas
  aninhadas em 8 threads com contagem exata.
- **Linux**: `os_rmutex_t` com dono atômico; corpo POSIX de rmutex/rwlock movido para o novo
  `platform/os_lock_posix.h` (só incluível via `os_sync.h`); `os_sync.h` 165 → 110 linhas.
  Teste com ThreadSanitizer: zero corridas.
- **QA**: `build_target_selftest.py` soma `os_lock_posix.h` na paridade com `os_sync_win.h` e
  pula (SKIP) a checagem de toolchain PE quando o host não tem uma. `hid/nnhid.c` voltou a 300
  linhas (linha em branco solta, comentário de include e stub fraco de 1 linha).
- **Verificado**: 14 unidades do port compilam no Linux com `-Wall`; `os_sync_win.c` compila para
  PE com `-Wall -Wextra`; build Linux completo; rota `Demage` até 900 quadros, saída 0;
  `audit.sh` 0 erros / 12 avisos (antes: 4 erros).
- **Não alterado**: build `--windows` completo não executado neste host (`mingw_env.py` só detecta
  cadeias clang); `cvk/*` segue com `pthread_*` (coberto por winpthreads, intencional).

---

## 35. Saída PE em `build-win/` e DLLs ao lado do `.exe`

- **Colisão**: Linux e Windows gravavam `build/wt_glslang.dll`; o build Linux trocou o DLL PE por um
  alias ELF. O alvo `--windows` (`tools/build/build_target.py`) agora usa `<raiz>/build-win/` —
  irmã de `build/` para preservar `<exe>/../config` e `<exe>/../mods`. `.gitignore` ganhou `/build-win/`.
- **`tools/build/pe_deps.py` (novo)**: parser PE32/PE32+ em Python puro (imports normais e
  delay-load) + fecho transitivo dentro de `<toolchain>/bin`, sem diferenciar maiúsculas;
  DLLs do sistema e `vulkan-1.dll` ficam de fora. `step_runtime_dlls` (`build_game.py`) copia o
  fecho de `.exe` + `game.dll` + `wt_glslang.dll` + `libopus-0.dll` para a pasta do `.exe` e avisa
  se SDL3/FFmpeg/glslang/libc++ não estiverem na toolchain. `libunwind.dll` saiu: nenhum PE a importa.
- **Verificado**: parser = `objdump` nos PEs reais; simulação com toolchain falsa; `pe_deps
  --selftest` e 5 novas checagens em `build_target_selftest.py`, ambos no `audit.sh` (0 erros);
  build Linux completo inalterado em `build/`.
- **Não verificado**: build `--windows` real e execução no Windows (fazer lá).

---

## 36. Build + zip Windows em `dist/`

- **`build_windows.bat`** (raiz): acha `py -3`/`python` e chama `tools/build/package_windows.py`.
- **`tools/build/package_windows.py` (novo)**: compila `--windows` (ou `--skip-build`) e gera
  `dist/CerezaPC-windows-<data>.zip` + `.sha256`, com `bin/`, `config/*.ini.example`, `Jogar.bat`,
  `LEIA-ME.txt`, `targets/exefs/`, `targets/romfs/`, `userdata/`. Valida antes de zipar: binários PE,
  fecho de imports coberto (pacote ou DLL do Windows), sala limpa (`.elf/.nso/.pkz/.keys`... recusados).
  Zip atômico (`.tmp` + rename): falha nunca deixa pacote quebrado em `dist/`.
- **`pe_deps.write_minimal_pe`**: gerador de PE mínimo promovido a função de módulo (testes).
- **Verificado**: selftest (layout, DLL faltando, ELF, sha256) no `audit.sh`; execução contra os PEs
  reais de 30/11 recusou com diagnóstico exato (8 DLLs + `wt_glslang.dll` ELF), sem gerar zip.
- **Não verificado**: pacote real (exige o build `--windows` no Windows) e boot pelo `Jogar.bat`.

---

## 37. `plat/plat.h` fatiado por plataforma e por assunto

- **`plat.h`** (465 → 39 linhas): virou só o seletor `#ifdef _WIN32` → `plat_win32.h`, senão os headers POSIX em ordem
  fixa (tipos primeiro). Os ~40 arquivos que incluem `plat.h` (e o stub `posix/windows.h`) não mudaram.
- **Novos headers** (todos ≤ 120 linhas, texto movido verbatim, só reagrupado por assunto):
  `plat_win32.h` (Windows: `<windows.h>` + `plat_*` sobre `VirtualAlloc`), `plat_posix_types.h`,
  `plat_posix_memory.h`, `plat_posix_atomic.h`, `plat_posix_threads.h`, `plat_posix_time.h`,
  `plat_posix_files.h`, `plat_posix_process.h`, `plat_posix_crt.h`.
- **`tools/qa/audit.sh`**: `plat.h` saiu do `KNOWN_DEBT` (agora está abaixo do teto).
- **Verificado**: `clang -E -P -dD` de `posix/windows.h` antes/depois com o mesmo conjunto de linhas (Linux x86-64,
  `-D__APPLE__`, `-D__aarch64__`), sem contar as 8 guards novas; rebuild completo do runtime Linux (162 unidades);
  `plat_win32.h` compilado com `x86_64-w64-mingw32-gcc -Wall -Wextra`; `audit.sh` (0 erros) e `sdk_test.sh` (100%).
- **Não verificado**: build `--windows` completo (`x86_64-w64-mingw32-clang` só existe na máquina Windows) e build
  real em macOS.

---

## 38. Display e crash reporter separados por plataforma

- **`display.c`** (unity build): a inclusão dos submódulos de janela agora é escolhida por `#ifdef _WIN32` em um só
  bloco. `display/display_window.c` ficou só com a parte comum (API da câmera de mouse, `g_title`, 25 linhas).
- **`display/display_win32.c`** (novo, 156): DPI awareness, `wndproc`, captura do mouse por `ClipCursor`
  (`mouse_clip`/`mouse_release`/`fills_monitor`/`mouse_update`) e `window_thread` Win32. Essas quatro funções de mouse
  antes também eram compiladas no Linux, sem uso, contra stubs de `win32_absent.h`; agora entram só no PE.
- **`display/display_sdl_input.c`** (novo, 150): nomes Win32 de janela respondidos pela janela SDL, estado de
  teclas/botões, modo relativo do mouse e `WT_KBM_SCRIPT`. **`display/display_sdl_window.c`** (novo, 160): criação da
  janela SDL, `display_window_apply`, laço de eventos (thread no Linux, thread principal no macOS).
  `display/display_wincompat.c` saiu (o conteúdo foi dividido entre `display_win32.c` e `display_sdl_input.c`).
- **`core/hostrt_crash.c`** → **`hostrt_crash_posix.c`** (inteiro sob `#ifndef _WIN32`) + **`hostrt_crash_win.c`**
  (inteiro sob `#ifdef _WIN32`), cada um com o seu `hostrt_crash_install`. O build já compila todo `core/*.c`.
- Código movido verbatim; docs atualizados (`hostrt-modules.md`, `windows-port-8.5.md`, `env_vars.md`, `ROADMAP.md`,
  `src/runtime/UPSTREAM.md`).
- **Verificado**: build Linux + link (símbolos `hostrt_crash_install`, `crash_signal`, `window_thread`,
  `kbm_script_thread` presentes); `clang -Wall` sem avisos novos (os 3 restantes são de `display_pacing.c`/
  `display_telemetry.c`, já existentes); `x86_64-w64-mingw32-gcc -fsyntax-only` de `display.c` e
  `hostrt_crash_{win,posix}.c` sem erro; `audit.sh` (0 erros) e `sdk_test.sh` (100%).
- **Não verificado**: build `--windows` completo e o jogo rodando (janela, mouse, crash report) em Linux/Windows/macOS.

---

## 39. `plat/plat_posix_mem.c` separado em comum + Linux + macOS

- **`plat_posix_mem.c`** (447 → 118): só o que é igual em todo POSIX: tabela de regiões, `VirtualAlloc`/`VirtualFree`/
  `VirtualProtect`/`IsBadReadPtr`/`GetWriteWatch`/`ResetWriteWatch`, sem nenhum `#ifdef __APPLE__`.
- **`plat_posix_mem_linux.c`** (novo, 123, `#if !_WIN32 && !__APPLE__`): `MAP_FIXED_NOREPLACE`, write watch por
  userfaultfd + `PAGEMAP_SCAN`, `VirtualQuery` por `/proc/self/maps`.
- **`plat_posix_mem_apple.c`** (novo, 246, `#if __APPLE__`): `plat_mprotect` (páginas de 16 KB), espaço do guest por
  Mach, `plat_map_at`, write watch por falha de escrita, `VirtualQuery` por `mach_vm_region`. Código movido verbatim.
- **`plat_posix_mem_internal.h`** (novo, 29): contrato entre os três (`plat_mem_lock`, `plat_mem_ww_of`, `plat_mem_map`,
  `plat_mem_decommit`, `plat_ww_*`). Os pontos que eram `#ifdef` dentro das funções viraram chamadas a esse contrato; os
  ganchos sem efeito no Linux (`plat_ww_stop`/`rearm`/`unprotect`) retornam 0 / nada, como o código antigo.
- **Verificado**: build Linux + link; `clang -Wall -Wextra` limpo nos três (Linux) e, com headers Mach de mentira,
  também com `-D__APPLE__` (o original dava 2 avisos lá); programa de teste (alloc com write watch, 3 escritas,
  `GetWriteWatch`, reset, query, protect, commit/decommit, `IsBadReadPtr`, free) com saída **idêntica** ligado ao código
  antigo e ao novo, pelo caminho userfaultfd/PAGEMAP_SCAN do kernel; `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: build real em macOS; o caminho de fallback sem userfaultfd (kernel sem `UFFD_FEATURE_WP_ASYNC`).

---

## 40. `nn/os_threads.c` fatiado por domínio

- **`os_threads.c`** (785 → 53): orquestrador. `register_thread_imports()` chama o registro de cada módulo; ficaram
  aqui só `ConvertToTimeSpan`, `GenerateRandomBytes` e `host_fixed_random` (`WT_FIXED_SEED`).
- **`os_threads_sync.c`** (310): tabela de objetos guest (`obj`, lock-free opcional), mutex (+ `WT_MUTEXSTAT`),
  eventos, condvars, semáforos, MultiWait. A tabela ficou no mesmo arquivo dos locks de propósito: `obj()` continua
  `static` (inlinável) no caminho de todo lock/unlock; os outros módulos usam `os_obj()`.
- **`os_threads_thread.c`** (273): criação/início de threads, nome, prioridade, core mask, lista de threads para
  relatórios (`dump_guest_threads`, `guest_thread_info`, `os_thread_report`), slots TLS e fibers.
- **`os_threads_sched.c`** (166): `SleepThread`/`YieldThread` (timer de alta resolução, `WT_SHORT_SLEEP_US`,
  `WT_SLEEP_LOG`), prioridades do host e o modelo de núcleos do console (`WT_OS_CONSOLE_CORES`).
- **`os_threads_internal.h`** (67): `Obj`, macros `A0..A4`/`RET`/`L1O` e as funções entre módulos.
- Código movido verbatim; só as chamadas entre arquivos ganharam prefixo `os_` (`os_obj`, `os_apply_sched`,
  `os_host_priority`, `os_console_cores`, `os_ns_to_ms`) e `GetCurrentCoreNumber` pergunta a `os_console_core_now()`.
  `os_threads.c` saiu do `KNOWN_DEBT` do `audit.sh`.
- **Verificado**: build Linux + link; as 74 entradas de import (nome → handler) idênticas às do original; `clang -Wall
  -Wextra` com exatamente os mesmos 5 avisos do original; harness com os handlers reais (mutex com 4 threads ×100000,
  eventos auto/manual/timed, semáforo saturando, condvar entre threads, TLS, core mask, MultiWait, fibers, sleep,
  relatório) com saída **idêntica** ao código antigo em 3 rodadas; `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: o jogo rodando (FPS, travamentos), build `--windows` completo.

---

## 41. `nn/nnfontll.c` fatiado; modo de teste fora do runtime

- **`nnfontll.c`** (832 → 249): o comentário de engenharia reversa (layouts do SDK) e as chamadas do guest
  (`ScalableFontEngine`: tabela de engines, `fe_*`, `WT_FONTLOG`, registro dos imports).
- **`fontll_sfnt.c`** (199): diretório de tabelas (inclusive `.ttc`), cmap, nomes, avanços `hmtx`, lista de arquivos de
  fonte compartilhada (`WT_FONTDUMP`) e `Metrics`. **`fontll_raster.c`** (174): cobertura por área exata, efeito de
  contorno, layout do `GlyphMap`. **`fontll_outline_gdi.c`** (107): contornos via GDI, o lock e o DC.
  **`fontll_internal.h`** (87): tipos, constantes e as funções entre módulos (prefixo `fontll_`).
- **Regra 5.5**: o `#ifdef FONTLL_TEST` (um `main()` dentro de `src/runtime/`) virou **`tests/fontll/fonttest.c`**. Fica
  numa subpasta porque o `build_game.py` liga todo `tests/*.c` no runtime. Os três módulos não precisam do runtime, então
  o teste liga só eles.
- **Achado (não corrigido)**: no Linux os glifos do `nn::fontll` saem em branco (as chamadas GDI são stubs que falham).
  Não afeta Cereza: o jogo não importa `ScalableFontEngine` (só o `sdk.elf` tem esses nomes). Registrado no ROADMAP e
  num `shortcut:` em `fontll_outline_gdi.c`.
- **Verificado**: build Linux + link; 12 imports idênticos; `clang -Wall -Wextra` com os mesmos 5 avisos do original;
  `mingw-gcc` sem erro; ferramenta de teste **original** (mingw, `-DFONTLL_TEST`) e **nova** rodadas no wine com GDI real:
  saída idêntica em 7 casos (Liberation Sans 9–48 px, contorno 0–3, preenchido/vazado; Noto Sans CJK `.ttc`, CFF, cmap
  12, hiragana); `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: as chamadas do guest (`fe_*`, tabela de engines) rodando dentro do jogo no Windows.

---

## 42. `audio/nnaudio.c` fatiado por assunto

- **`nnaudio.c`** (775 → 46): as notas de como o jogo usa AudioOut e o layout do `HardwareOpusDecoder`, e
  `register_audio_imports()`, que inicia o AudioOut e registra os imports de cada módulo, na mesma ordem de antes.
- **`nnaudio_out.c`** (380): fila de buffers, waveOut, modo por relógio, folga do host (`WT_AUDIO_LEAD`), thread de
  áudio, `audio_report`. **`nnaudio_pcm.c`** (90): cópia estéreo (mixagem 6→2, volume), `WT_AUDIO_TONE`, dump
  `WT_WAV`. **`nnaudio_device.c`** (103): nomes das saídas, volume do dispositivo, notificação de troca de saída do
  Windows. **`nncodec_opus.c`** (179): `HardwareOpusDecoder` sobre libopus. **`nnaudio_internal.h`** (66): contrato.
- Mudanças além de mover: `convert`/`add_tone`/`wav_header` recebem canais, volume e taxa por parâmetro em vez de ler
  globais de outro arquivo; o WAV ganhou `nnaudio_wav_open/append/update` (o mesmo código de antes, atrás de funções).
  Comentários das ferramentas de build que citavam `nnaudio.c` foram apontados para o arquivo certo.
- **Verificado**: build Linux + link; 16 imports idênticos; `clang -Wall -Wextra` com os mesmos 3 avisos do original;
  `mingw-gcc` sem erro; harness com os handlers reais (WT_AUDIO_MUTE, 24 buffers, 2 e 6 canais, volume 0,5, tom,
  WT_WAV, nomes, notificação, 30 pacotes Opus codificados pela libopus e decodificados pela vtable, Reset, Finalize):
  WAV byte a byte e saída **idênticos** ao código antigo; `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: som real num dispositivo (SDL/waveOut) e o jogo rodando.

---

## 43. Warnings do compilador: formatos de printf e código morto

O build compila com `-w`. Com `-Wall -Wextra` sobre todo o runtime: Linux (clang) 150 → 125, PE (mingw-gcc) 70 → 64,
nenhum aviso novo em nenhum dos dois; depois da remoção dos handlers abaixo, Linux 123.
- **`-Wformat` (6, bug real no Linux)**: `%lu`/`%ld` recebiam `DWORD`/`LONG` (32 bits) onde `unsigned long`/`long`
  têm 64 bits no Linux; cast explícito em `core/watch.c`, `display/display_telemetry.c`, `nn/os_threads.c`,
  `nn/os_threads_sched.c` (2), `nn/r2_imports.c`. No Windows o cast não muda nada.
- **Tipos**: `socklen_t` em `getpeername`/`getsockname`/`getsockopt` (`nn/nnnet_c4a.inc`); `nnhid.c` deixou de
  comparar um `int` com `NULL`.
- **Código morto, só o que é morto nos DOIS alvos** (cruzado com o mingw; o que só parece morto no Linux porque a
  chamada Win32 vira macro-stub ficou, ex.: `on_exception`, `k_standin`, GUIDs de `nnaudio_device.c`, GDI de
  `fontll_outline_gdi.c`): bloco `g_pe`..`put64` de `fs/nnfs_pkz.c`, `dir_host_path` (`fs/nnfsdir.c`),
  `view_parent_is_dir` (`fs/nnfs_romfs.c`), contadores nunca lidos (`n_long`, `waited`, `l1_ticks`, `zero`), `cidx`
  sombreado em `tex/tex_astc.c`, globais só escritas (`g_audio_out`, `g_touch_ready`, `g_oe_opmode_notify`,
  `g_oe_exit_requested`). A chamada `nnhid_mark_seen("fight")` ficou (tem efeito).
- **Handlers nunca registrados, removidos em cascata**: `fs_CreateDirectory` (`fs/nnfs.c`) e `hid_DisconnectNpad`
  (`hid/nnhid.c`) vieram sem registro desde o primeiro commit e o jogo não importa essas funções (`main.elf`). Com o
  segundo saiu o recurso inteiro que só ele ligava: `nnpad_disconnect` (`nnpad_sdl.c`, `nnpad.h`),
  `nnhid_x_disconnect` (`nnhid_xinput.c`, `nnhid_internal.h`) e o campo `dropped` (sempre 0 sem eles) com as suas
  leituras em `nnpad_present`/`nnpad_get`/`nnhid_x_present`. O histórico do git guarda a implementação. Como
  `nnpad_internal.h` mudou o layout de `Dev`, todo `hid/` foi recompilado (o build incremental não segue esses
  headers). Ruído que não vale mexer: 54 `-Wmissing-field-initializers`, 28 `-Wc23-extensions`
  (`#embed`), helpers `static` de `ui/prompt_art.h`, `nvn_devinfo.h` gerado.
- **Verificado**: build Linux; recontagem nos dois alvos; harness de áudio (WAV e saída idênticos) e de `nn::os`
  (saída idêntica); `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: 63 arquivos não compilam com o mingw desta máquina (faltam headers SDL/Vulkan para Windows);
  para eles, o "morto também no Windows" foi conferido lendo o código.

---

## 44. `nvn/mx_ops.h`: contrato no header, tabelas em `mx_ops.c`, dados em listas X-macro

- **`mx_ops.h`** (854 → 22): só o `enum` (montado a partir da lista), o tipo `MxOpMatch` e os `extern`s
  `mx_op_name`, `mx_op_table`, `mx_op_table_count`. Antes as duas tabelas eram `static const` no header, incluído por 9
  unidades via `mx_internal.h`: cada unidade que as usava levava a sua cópia.
- **`mx_ops.c`** (17): define as tabelas uma vez. **`mx_ops_list.inc`** (`MXOP(id, "nome")`, 281 linhas) e
  **`mx_ops_match.inc`** (`MXOP_MATCH(máscara, valor, id)`, 280 linhas, o mais específico primeiro): os dados, um
  opcode por linha. `mx_emit.c` passa a usar `mx_op_table_count` (o `sizeof` não vale para um `extern`).
- **Gerador**: o `gen_mxops.py` citado no cabeçalho antigo ("Do not edit") não existe no repositório nem no disco; os
  comentários agora dizem isso e que as listas são editáveis mantendo o formato de uma linha.
- `mx_ops.h` saiu do `KNOWN_DEBT` do `audit.sh`. Os arquivos `mx_*` entram no carimbo do tradutor (`CVK_MX_STAMP`),
  então o cache de shaders traduzidos é refeito uma vez na próxima execução.
- **Verificado**: programa que imprime os 282 valores do enum, os 281 nomes, as 280 linhas da tabela e o hash de 2
  milhões de decodificações aleatórias: saída **idêntica** com o header antigo e com a estrutura nova; build Linux
  (todo `nvn/` recompilado); `mx_ops.c` limpo com `clang` e `mingw-gcc -Wall -Wextra`; nenhum aviso em `nvn/mx_*.c`;
  `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: o jogo rodando (tradução real dos shaders).

---

## 45. `ui/gfx_options.c` e `nn/nntime.c` separados

- **`gfx_options.c`** (623 → 271): o leitor das opções (caminho, chaves, ambiente, ritmo de quadros) e
  `gfx_option_set` (aplica as chaves que valem com o jogo rodando). **`gfx_options_default.c`** (242): o texto de um
  `graphics.ini` novo, **idêntico byte a byte** (o `gfx_ini_refresh` compara o arquivo do jogador com ele; qualquer
  mudança, até nos comentários, reescreveria o arquivo de todo jogador). **`gfx_options_ini.c`** (126): `gfx_ini_get`,
  `gfx_ini_refresh` e `gfx_ini_write_key`, a primeira metade do antigo `gfx_option_set`, com as mesmas mensagens.
  **`gfx_options_internal.h`** (19).
- **`nntime.c`** (586 → 61): os imports do `nn::time`. **`nntime_tz.c`** (82): aritmética de calendário, localsub,
  inversa. **`nntime_winzone.c`** (90): a zona do registro do Windows como lista de transições. **`nntime_rule.c`**
  (205): a regra de 0x4000 bytes (TZif do tz database + Windows), a regra da localização, o nome da localização.
  **`nntime_internal.h`** (62).
- **Regra 5.5**: o `nntime_selftest` (130 linhas de teste dentro do runtime, e sem nenhum chamador) virou
  **`tests/nntime/tztest.c`**, ferramenta Windows como a `tests/fontll/fonttest.c`.
- **Verificado**: `gfx_options`: harness com os 5 cenários, struct `GfxOptions` byte a byte, saída, variáveis de ambiente
  exportadas e arquivos gravados (incl. `.bak`) **idênticos** ao original. `nntime`: o próprio selftest compilado com
  mingw contra o código antigo e o novo, rodado no wine (142 zonas, 22.515.520 conversões comparadas com
  `SystemTimeToTzSpecificLocalTimeEx`, zona local, Asia/Tokyo, casos de erro), sem e com `WT_TZDIR`: saída
  **idêntica** (as 4 falhas são do wine e aparecem igual nos dois). 6 imports idênticos; avisos `clang`/`mingw`
  iguais aos do original. `audit.sh` (0 erros), `sdk_test.sh` (100%).
- **Não verificado**: o jogo rodando (menu de PC, fuso horário real no Windows).

---

## 46. Build Windows compilado no Linux, e o renderizador no Windows

- **Toolchain no Linux**: `tools/build/fetch_win_toolchain.py` monta em `~/.cache/cereza-toolchain` o llvm-mingw
  `20261202` (hospedado no Linux) e 113 pacotes MSYS2 clang64 (SDL3, Vulkan, FFmpeg com dependências, glslang, opus),
  conferidos pelo SHA-256 do índice oficial, e junta as bibliotecas ao llvm-mingw. Guia: `docs/windows-toolchain.md`
  (a mensagem de erro do build já citava esse arquivo, que não existia).
- **Ferramental de build**: `mingw_env.py` não achava toolchain hospedada no Linux (procurava o `ar` só como
  `.exe`); `build_target.py` fixa `_WIN32_WINNT=0x0A00` no PE (o llvm-mingw assume Windows 7 e escondia CPU sets,
  `SetProcessInformation`, `PrefetchVirtualMemory`; o MSYS2 já assumia Windows 10); `package_windows.py` conhece 8 DLLs
  do Windows que as dependências do FFmpeg atual importam (msimg32, wldap32, dnsapi, usp10, rpcrt4, dwrite,
  bcryptprimitives, wsock32).
- **`cvk` no Windows**: o renderizador pedia ao SDL as extensões Vulkan, a surface e o tamanho da janela, mas no
  Windows a janela é Win32 (`display_win32.c`) e o vídeo do SDL nunca é iniciado: o primeiro build caía em
  `create_instance` (leitura em 0x210 dentro do `SDL3.dll`). Agora `cvk/cvk_wsi.h` (4 funções): `cvk_wsi_sdl.c`
  (Linux/macOS, as mesmas chamadas de antes) e `cvk_wsi_win32.c` (`VK_KHR_win32_surface`, `vkCreateWin32SurfaceKHR`,
  `GetClientRect`). `g_cvk.window` virou `void *`.
- **Verificado**: build Linux e PE; jogo Linux 60 s (824 frames, 6.895 shaders traduzidos, áudio) — vale também para as
  refatorações §37–§45; pacote `dist/CerezaPC-windows-*.zip` validado (114 PE, dependências presentes) e rodado no wine:
  device Vulkan e swapchain, preparação de shaders (18.505 estágios; 0,9 s com o cache), tela de título capturada pela
  janela (`CEREZA_SHOT_WINDOW`) e conferida, áudio com som, 30 fps.
- **Não verificado**: Windows real (driver de vídeo nativo, entrada, áudio no waveOut real), jogar além da tela de
  título. No wine com a janela escondida a swapchain saiu 1280x728 em vez de 720 (janela fora da tela; a visível não
  foi medida).

---

## 47. O launcher no pacote Windows

- **`launcher/core/runner.py`**: `find_game_binary()` acha o jogo pelo layout e pela plataforma (dist Windows
  `bin/cereza-game.exe`, repositório Windows `build-win/cereza-game.exe`, Linux/macOS `build/cereza-game`); antes era
  fixo `build/cereza-game`, então nem o `launcher.bat` do repositório achava o jogo no Windows. `WT_OPUS_DLL` só fora do
  Windows. `open_with_system()` no lugar de `xdg-open` (Windows `os.startfile`, macOS `open`). Mensagens com `{path}`
  (`locales/en.json`, `pt_BR.json`).
- **`launcher/ui/window.py`**: as abas Ferramentas e Desenvolvimento (scripts `.sh` de QA) só aparecem onde existe
  `tools/qa/`.
- **`tools/build/package_windows.py`**: o zip leva `Launcher.bat` (cria a `.venv`, instala PyQt6 + lz4 na 1ª vez, define
  `WT_USERDATA` como o `Jogar.bat`), os arquivos **versionados** de `launcher/` e `tools/extract/nso2elf.py` (`git
  ls-files`: a capa local `launcher/resources/`, fora do git, nunca entra); LEIA-ME com os dois caminhos. Selftest
  estendido.
- **`launcher.sh` / `launcher.bat`**: conferiam só o PyQt6 antes de instalar as dependências; o `lz4` (conversão de
  NSO) faltava na `.venv` existente. Agora conferem os dois.
- **Verificado**: `find_game_binary` nos 3 layouts (simulando o Windows); janela do launcher aberta (offscreen) no
  repositório (9 abas, status certo) e na pasta extraída do zip (7 abas, sem as de QA); `package_windows --selftest`;
  zip regerado (`dist/CerezaPC-windows-20261203-1042.zip`): 114 PE válidos, launcher presente, nada de `resources/` ou
  `__pycache__`.
- **Não verificado**: o `Launcher.bat` num Windows real (Python do Windows, `pip`, `os.startfile`, conversão de NSO lá).
