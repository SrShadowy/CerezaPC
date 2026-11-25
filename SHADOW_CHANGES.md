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

