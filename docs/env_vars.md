# Variáveis de ambiente do CerezaPC

Referência das chaves que o runtime (`src/runtime/`), o renderer Vulkan (`src/runtime/cvk/`) e os hooks
(`src/hooks/`) leem com `getenv`. Nenhuma é necessária para jogar: o jogo normal usa só `config/graphics.ini` e o
launcher. Elas servem para testes, QA e engenharia reversa.

- **Prefixos:** `CVK_*` = renderer Vulkan; `CEREZA_*` = capturas e log; `WT_*` = runtime (herdado do upstream).
- **Onde passar:** na linha de comando (`VAR=valor ./build/cereza-game targets/exefs/main.elf`), depois do nome da
  rota (`tools/qa/route.sh play <rota> VAR=valor`) ou no campo de ambiente da aba **Desenvolvimento** do launcher.
- **Graphics.ini:** quando uma chave do `graphics.ini` tem uma variável equivalente, a variável vence.
- **Fonte da verdade:** o comentário no topo do arquivo citado. Esta lista resume; detalhes e limites estão lá.

Para achar chaves novas que ainda não estão aqui:

```bash
grep -rhoE 'getenv\("(CVK|WT|CEREZA)_[A-Z0-9_]+"\)' src | sort -u
```

### Variável de build (não é lida pelo runtime)

| Variável | O que faz | Arquivo |
|---|---|---|
| `CEREZA_OPTNONE_ALLOW` | Lista de funções liftadas (nomes `f_…`, separados por vírgula/espaco) que **não** recebem `__attribute__((optnone, noinline))` no build do `game.so`. Soma-se à lista versionada `tools/build/optnone_allow.txt`. Serve para experimentos de otimização sem editar o `OPTNONE_LIMIT` global. | `tools/build/build_game.py` |

> `build_game.py` desliga a otimização de funções geradas com mais de 4000 linhas
> (há uma de 158k). A allowlist é a saída seletiva: o header `.optnone.h` entra no
> critério de staleness, então alterar a lista recompila **só** os arquivos afetados.

---

## 1. Arquivos, caminhos e janela

| Variável | O que faz | Arquivo |
|---|---|---|
| `WT_ROMFS` | Pasta do RomFS do jogo (padrão `../romfs`). | `nnfs.c`, `boot.c` |
| `WT_USERDATA` | Pasta dos saves e dados do usuário (padrão `../userdata`). As rotas usam uma cópia. | `nnfs.c` |
| `WT_CONFIG` | Arquivo de configuração; o `graphics.ini` é procurado ao lado dele. | `gfx_options.c` |
| `WT_GRAPHICS_CONFIG` | Um `graphics.ini` específico (testes com outra configuração). Não é reescrito pelo jogo. | `gfx_options.c` |
| `WT_MODS` | Pasta de mods do RomFS; `none` ou `0` desliga. | `nnfs_romfs.c` |
| `WT_PROMPT_SWAP` | Força (`1`) ou desliga (`0`) a troca de posição dos ícones de botão por letra. | `nnfs_romfs.c` |
| `WT_FONTS` | Pasta das fontes do sistema (padrão `../sysdata/fonts`). | `nnpl.c` |
| `WT_TZDIR` | Pasta do banco de fusos horários (padrão `../sysdata/zoneinfo`). | `nntime_rule.c` |
| `WT_LANGUAGE` | Idioma do jogo (ex.: `en-US`, `pt-BR`); sem ela, o idioma do sistema. | `nnmisc.c` |
| `WT_NICKNAME` | Apelido da conta que o jogo vê. | `nnfs_account.c` |
| `WT_OPUS_DLL` | Biblioteca do decodificador Opus (as rotas usam `libopus.so.0`). | `nncodec_opus.c` |
| `WT_SDK_ELF` | ELF do SDK a carregar (padrão: o mesmo argumento do `main.elf`). | `sdklift_rt.c` |
| `WT_TRACE` | Arquivo do trace de boot (padrão `boot_trace.txt`). | `boot.c` |
| `CEREZA_LOG_LEVEL` | Nível mínimo do log: `DEBUG`, `INFO`, `WARN`, `ERROR`, `FATAL`. | `cereza_log.c` |
| `CEREZA_LOG_FILE` | Também grava o log neste arquivo (modo append). | `cereza_log.c` |
| `CEREZA_INFOS_FILE` | Telemetria `key=value` da página **Infos** do launcher (padrão: desligada; o launcher define `logs/infos.txt`). Sem ela o tick não faz I/O. | `infos_export.cpp` |
| `WT_INFOS_EVERY_MS` | Intervalo de escrita da telemetria em **milissegundos** (padrão `10000`). Cadência por tempo, não por quadros: a 144 fps o antigo `600` quadros disparava a cada 4,2 s. A escrita é assíncrona (thread de telemetria, `tmp` + `rename`) e não bloqueia a thread do jogo. `WT_INFOS_EVERY` é aceito como alias. | `infos_export.cpp` |
| `CEREZA_STATE_ADDRS` | Endereços de estado descobertos empiricamente, **sem recompilar**: `slot=0x...;slot=0x...` (nomes de `runtime_address_name()`, ex.: `cereza_health=0x71050c1eb4`). Lido uma vez no boot; nomes desconhecidos geram aviso. Os endereços são metadados locais do usuário — nenhum fica versionado. | `runtime.cpp` |
| `WT_TITLE` | Título da janela (padrão `CerezaOrigins`). | `display_win32.c`, `display_sdl_window.c` |
| `WT_SHOW` | `0` esconde a janela (testes sem tela); `1` mostra. | `display_win32.c`, `display_sdl_window.c` |
| `WT_WINDOW` | Tamanho da janela `<l>x<a>`; vence `width`/`height` do ini. | `gfx_options.c` |
| `WT_DPI`, `WT_DPI_AWARE` | Teste de escala de monitor (Windows): DPI simulado; `0` volta ao comportamento antigo. | `display_win32.c` |
| `WT_PROGRAM`, `WT_PROGRAM_SWITCH` | Troca de programa do jogo: índice do programa e arquivo de troca. | `cereza_imports.c` |

## 2. Gráficos (equivalentes ao `graphics.ini`)

| Variável | Chave do ini | Arquivo |
|---|---|---|
| `WT_VK_SCALE` | `resolution_scale` (0,25 a 2,0) | `gfx_options.c` |
| `WT_UPSCALER` | `upscaler` | `gfx_options.c` |
| `WT_SHARPNESS` | `sharpness` | `gfx_options.c` |
| `WT_AA` | `antialiasing` (`off`, `fxaa`, `smaa`) | `gfx_options.c` |
| `WT_SCALE_FILTER` | `scaling_filter` | `gfx_options.c` |
| `WT_TEXTURE_LOD_BIAS` | bias de mip (-3 a 3; padrão -1) | `gfx_options.c` |
| `WT_VK_ASTC_BC` | `astc_recompression` (ASTC → RGBA8, BC3 ou BC7) | `gfx_options.c` |
| `WT_MODEL_LOD` | `model_lod` (`game` ou `highest`) | `gfx_options.c`, `hooks_gfx.c` |
| `WT_CUTSCENE_FPS` | `cutscene_fps` (30 ou 60) | `gfx_options.c`, `hooks_timing.c` |
| `WT_FRAMEGEN` | `frame_generation` / `frame_generator` (`off`, `on`, `fsr`, `dlss`) | `gfx_options.c` |
| `WT_FG_CLOCK` | Relógio de 120 Hz com geração de quadros a 60 (ver `docs/framegen_120hz.md`). | `gfx_options.c` |

## 3. Renderer Vulkan (`cvk`)

| Variável | O que faz | Arquivo |
|---|---|---|
| `CVK_GPL` | `0` desliga a pipeline library (`VK_EXT_graphics_pipeline_library`); pipelines inteiras no lugar. | `cvk_device.c`, `cvk_gpl.c` |
| `CVK_ASYNC` | `0` volta aos envios síncronos (cada envio espera a GPU). Padrão: 2 slots em voo (cada envio espera só o slot de 2 envios atrás, ou um `nvnSyncWait`/`nvnQueueFinish`), gravando em paralelo com a GPU. | `cvk_exec.c` |
| `CVK_BUFCACHE` | `0` desliga o cache de buffers: cópias de leitura de 16 KiB ou mais ficam entre envios enquanto o write watch diz que não mudaram (−19 % de tempo de gravação medido). | `cvk_bufcache.c` |
| `CVK_PIPE_ASYNC` | `0` faz as pipelines que faltam no próprio desenho, em vez de num worker (sem desenhos pulados, com engasgo). | `cvk_pipe.c` |
| `CVK_SHADER_CACHE` | `0` ignora o cache de SPIR-V em disco. | `cvk_shader.c` |
| `CVK_ASTC_CPU` | `1` decodifica ASTC na CPU em vez de na GPU. | `cvk_astc.c`, `cvk_up.c` |
| `WT_VK_CLIP` | Inicialização das distâncias de clip no shader traduzido (`0` = como antes). | `mx_translate.c` |
| `WT_VK_INVARIANT` | Posição `invariant` nos shaders: `0` desliga, `2` também `precise`. | `mx_translate.c` |
| `WT_VK_SPVOPT` | Otimiza com spirv-opt módulos a partir de N palavras (`0` = todos, `-1` = nenhum). | `vk_glslang_shim.c` |
| `WT_WW` | `0` desliga o *write watch* (toda página conta como escrita; mais uploads). | `plat_posix.c` |

## 4. Capturas de tela e saída automática

| Variável | O que faz | Arquivo |
|---|---|---|
| `CEREZA_EXIT_FRAME` | Encerra a execução depois do quadro N (imprime o relatório antes). | `cvk_diag.c` |
| `CEREZA_SHOT_FRAME` | Captura o quadro N em `CEREZA_SHOT_PATH`. | `cvk_diag.c` |
| `CEREZA_SHOT_EVERY` | Uma captura a cada N quadros, em `<CEREZA_SHOT_PATH>.<quadro>.ppm`. Cada captura trava ~0,5 s. | `cvk_diag.c` |
| `CEREZA_SHOT_FROM` | Com `CEREZA_SHOT_EVERY`, só começa a capturar a partir do quadro N (ex.: `CEREZA_SHOT_EVERY=1 CEREZA_SHOT_FROM=4490` captura quadros seguidos de um momento). | `cvk_diag.c` |
| `CEREZA_SHOT_PATH` | Caminho das capturas (padrão `/tmp/cereza_shot.ppm`). Um PPM 1080p tem ~6 MB. | `cvk_diag.c` |
| `CEREZA_SHOT_WINDOW` | `1` captura a imagem como aparece na janela (depois do filtro de escala). | `cvk_diag.c`, `cvk_swap.c` |
| `CVK_PREP_SHOT` | Uma captura da tela de preparação de shaders na metade do lote. | `cvk_prep.c` |
| `WT_PCMENU_SHOT` | Pasta para capturas do menu F1. | `pcmenu.c` |
| `WT_PCMENU_OPEN` | Abre o menu F1 N segundos depois do primeiro pad (testes sem tecla). | `pcmenu.c` |
| `WT_PCMENU_HINT` | Segundos da dica do menu F1 (`0` = nunca). | `pcmenu.c` |
| `WT_PCMENU_LOG` | `1` registra cada passo de entrada no menu F1. | `pcmenu.c` |

## 5. Rotas de QA, entrada e controles

| Variável | O que faz | Arquivo |
|---|---|---|
| `WT_REC` | Grava a entrada neste arquivo (rotas: `tools/qa/route.sh record`). Também liga o passo fixo e o gerador aleatório fixo. | `nnhid_replay.c`, `hooks_timing.c` |
| `WT_PLAY` | Repete a entrada deste arquivo (rotas: `tools/qa/route.sh play`). Mesmos efeitos de `WT_REC`. | `nnhid_replay.c`, `hooks_timing.c` |
| `WT_QA_REAL_STEP` | **Só QA.** `1` força o desvio `real_step` mesmo com `WT_REC`/`WT_PLAY`, para uma rota validar o teto de 1 tick do anti-teleporte. O replay **deixa de ser determinístico**; `route.sh` nunca a liga. | `hooks_timing.c` |
| `WT_GAME_FPS` | Quadros por segundo do jogo (publicada pelo `gfx_options.c` acima de 60). O passo fixo das rotas usa ela: a 120 o jogo anda na velocidade certa. | `gfx_options.c`, `hooks_timing.c` |
| `WT_INT_STEP` | `1` entrega ao jogo só passos inteiros (lógica a 60 Hz, apresentação no frame_rate): corrige o flicker da Jeanne e dos degraus acima de 60 fps. Em cena de 30 fps com `cutscene_fps=60` o tick é de 0,5 (o modo 60 fps do próprio jogo), para a cena não cair a 30 Hz. Os botões só mudam nos quadros em que a lógica anda (`nnhid_tick.c`), para não perder toques nos QTEs. Opção do launcher "Animação em ticks inteiros". | `hooks_timing.c`, `nnhid_tick.c` |
| `WT_QA_TICKLOG` | QA: `1` registra `tick=0/1` a cada quadro no modo `WT_INT_STEP` (combine com `WT_FRAMELOG=1`). | `hooks_timing.c` |
| `WT_QA_STEP_JITTER` | QA: em rota (`WT_PLAY`), multiplica o passo fixo por um fator repetível em `[1-amp, 1+amp]` (média 1), imitando a oscilação do passo medido sem perder o determinismo (ex.: `0.6`). | `hooks_timing.c` |
| `WT_QA_STEP_SPIKE` | QA: em rota (`WT_PLAY`), a cada N quadros o passo vira 1,0 (o teto de um quadro longo no jogo real), simulando um engasgo de forma repetível. | `hooks_timing.c` |
| `WT_PLAY_POLLS` | Um poll gravado vale k polls na repetição (rota gravada a 30 repetida a 60: `2`). | `nnhid_replay.c` |
| `WT_SEQ`, `WT_SEQ_HZ`, `WT_SEQ_LOG` | Sequência scriptada de botões, sua taxa e o log a cada N passos. | `nnhid_script.c` |
| `WT_SEQ_KEYBOARD` | Com `WT_SEQ`/`WT_PLAY`, deixa o teclado ativo também. | `nnhid.c` |
| `WT_SCRIPT` | Script de entrada. | `nnhid_script.c` |
| `WT_PRESS` | `<tecla>,<primeiro s>,<período s>`: aperta a tecla periodicamente. | `nnhid_script.c` |
| `WT_AUTOKEY` | `<letra>,<primeiro s>,<a cada n s>`: aperta uma tecla da janela de tempos em tempos. | `display_vsync.c` |
| `WT_KBM_SCRIPT` | `"<s>[+<duração>]:<entrada> ..."`: eventos SDL sintéticos de teclado e mouse. | `display_sdl_input.c` |
| `WT_FIXED_SEED` | Semente fixa para `nn::os::GenerateRandomBytes` e UUIDs. Não cobre o gerador próprio do jogo (esse as rotas fixam sozinhas). | `os_threads.c` |
| `WT_KEYBOARD_PLAYER` | Jogador do teclado (`1` a `8`; `0` = nenhum). | `nnhid.c`, `nnpad_sdl.c` |
| `WT_PAD_BACKEND` | `xinput` usa o backend XInput em vez do SDL3. | `nnhid.c` |
| `WT_PAD_LAYOUT` | `label` = botões pela letra impressa, não pela posição. | `nnpad_sdl.c` |
| `WT_PAD_SELFTEST`, `WT_PAD_TEST` | Autoteste de controles (joysticks virtuais do SDL) e ferramenta de teste de pad. | `nnpad_sdl.c` |
| `WT_XINPUT_SYNTH` | Controle XInput sintético (testes). | `nnhid_xinput.c` |
| `WT_FOCUS_NOTIFY` | `0` desliga o acompanhamento de foco da janela. | `nnmisc.c` |
| `WT_ERROR_DIALOG` | `0` só registra erros, sem caixa de diálogo (já é assim em execuções scriptadas). | `nnmisc.c` |

> **Nota de QA — o hook sob rotas:** `h_frame_clock` está embutido no código liftado
> (`build/gen/c_0154.c`) e roda em **todo quadro**, com ou sem ferramenta de QA. Com
> `WT_REC`/`WT_PLAY` ele cai no desvio **`fixed_step`**: `orig_frame_clock` ainda mede o tempo
> real, mas o hook sobrescreve `frame_step` com `30/game_fps` (ex.: `0.208` a 144 fps) e zera
> `owed_step`/`accum_ms`. O log mostra `mode=fixed_step`, `clamps=0` e `step` constante — o tempo
> **do jogo** fica travado por quadro, não pelo relógio. É intencional (o input gravado cai no mesmo
> quadro em toda repetição), mas o teto de 1 tick do `real_step` **não é exercitado** — use
> `WT_QA_REAL_STEP=1` (`timing_ab.sh <s> <rota> <quadro> 1`), uma corrida sem rota, ou
> `sdk_test_time.cpp`. Janelas de 10 s de parede não são comparáveis entre replays: use
> `CEREZA_EXIT_FRAME=N` e compare o tempo de parede até o mesmo quadro.

## 6. Ritmo de quadros, tempo e display

| Variável | O que faz | Arquivo |
|---|---|---|
| `WT_PACE` | `display` ou `auto` trava o ritmo no refresh do monitor; sem ela, vem do `vsync` do ini. | `display_vsync.c` |
| `WT_PACE_HOLD` | `0`/`1`: segura (ou não) o quadro pronto até o tick (cadência estável). | `display_vsync.c` |
| `WT_PACE_PHASE` | Fase do tick dentro do refresh quando travado no monitor (0,02 a 0,98). | `display_vsync.c` |
| `WT_PACE_120` | `0`: acima de 60 volta ao limitador do jogo em vez do ritmo do runtime. | `gfx_options.c` |
| `WT_PACE_COUNTWAIT` | `1` espera o jogo contar o refresh antes de liberá-lo (desligado por padrão). | `display_pacing.c` |
| `WT_OLD_PACING` | `1` usa o ritmo antigo. | `display_vsync.c` |
| `WT_SPEED` | Modo lockstep: um refresh por quadro, em n x 60 Hz ou sem limite. | `display_pacing.c` |
| `WT_LATENCY`, `WT_LATENCY_MARGIN` | `latency` do ini (`0`/`1`/`2` ou o nome) e a margem em ms. | `display_telemetry.c` |
| `WT_TIMER_PERIOD` | Período do timer do sistema em ms (padrão 1). | `display.c` |
| `WT_SHORT_SLEEP_US` | Limite para sleeps curtos com espera ativa; `0` usa o timer sempre. | `os_threads_sched.c` |
| `WT_PCORES` | `0` não prende as threads do jogo nos núcleos de desempenho. | `os_threads_thread.c`, `display_pacing.c` |
| `WT_OS_CONSOLE_CORES` | `1` imita o agendamento de núcleos do console (opcional). | `os_threads_sched.c` |
| `WT_PACESTAT`, `WT_CLOCKSTAT` | Estatísticas de apresentação e do relógio a cada 600 quadros. | `display_pacing.c`, `display_telemetry.c` |
| `WT_LATELOG` | Uma linha por quadro que não ficou exatamente 2 refreshes na tela. | `display_pacing.c` |
| `WT_FRAMELOG` | `frame-mark: <n>` a cada k quadros, para alinhar eventos do log com quadros. | `display_telemetry.c` |
| `WT_HITCH` | Registra todo quadro acima de N ms, com o que cada thread fazia. | `hitch.c` |
| `WT_L1`, `WT_L1_EARLY`, `WT_L1_TRACE` | Medições de latência (só teste). | `display_telemetry.c`, `os_threads_internal.h` (`L1O`) |
| `WT_VBLANK_DRIFT`, `WT_VBLANK_GAP` | Simulam deriva ou falha de vblank (só teste). | `display_vblank.c` |
| `WT_TICK_CALLERS` | Lista quem do jogo lê o relógio do sistema (`GetSystemTick`, `GetCurrentTime`). | `nnsdk.c`, `nntime.c` |
| `WT_TIMING_PROBE`, `WT_SLEEP_LOG`, `WT_MUTEXSTAT` | Registros de sleeps, yields, eventos e mutexes (medição). | `os_threads_sched.c`, `os_threads_sync.c` |

## 7. Áudio e vídeos

| Variável | O que faz | Arquivo |
|---|---|---|
| `WT_VOLUME` | Volume de 0 a 100. | `nnaudio_out.c` |
| `WT_AUDIO_MUTE` | `1` sem dispositivo de áudio (relógio próprio). | `nnaudio_out.c` |
| `WT_AUDIO_CHANNELS` | `6` concede 5.1 quando o jogo pede (padrão estéreo). | `nnaudio_out.c` |
| `WT_AUDIO_LEAD` | Máximo de buffers de folga do host (padrão 16, `0` = nunca). | `nnaudio_out.c` |
| `WT_AUDIO_LOG` | `1` estatísticas a cada segundo em vez de a cada 10 s. | `nnaudio_out.c` |
| `WT_AUDIO_TONE` | `1` toca um tom de 440 Hz no primeiro segundo (testa a saída). | `nnaudio_out.c`, `nnaudio_pcm.c` |
| `WT_AUDIO_HASH`, `WT_AUDIO_STEP_MS` | Hash por buffer e dispositivo que reporta buffers com atraso (só teste). | `nnaudio_out.c`, `plat_audio_sdl.c` |
| `WT_WAV` | Grava os primeiros 30 s do áudio num WAV. | `nnaudio_pcm.c` |
| `WT_MOVIE` | `0` desliga o decodificador de vídeos. | `nnmovie_mf.c` |
| `WT_SKIP_MOVIES` | `1` pula os vídeos. | `nnmovie_ffmpeg.c` |
| `WT_MOVIE_LOG`, `WT_MOVIE_SAVE`, `WT_MOVIE_FAIL_AT`, `WT_MOVIE_NO_AUDIO_FORMAT_EVENT` | Log, extração, falha simulada e vídeo sem evento de formato de áudio (só teste). | `nnmovie_*.c` |

## 8. Diagnóstico de renderização e engenharia reversa

| Variável | O que faz | Arquivo |
|---|---|---|
| `CVK_DUMP_TEX` | Pasta: cada textura registrada vira um PNG (nome = endereço guest). | `cvk_diag.c` |
| `CVK_DUMP_MAX` | Quantas texturas o `CVK_DUMP_TEX` salva. **Padrão 300**: os primeiros são alvos de renderização, então suba para 10000 ao procurar texturas de uma tela específica. | `cvk_diag.c` |
| `CVK_DUMP_TEXELS` | Pasta: cada escrita de texels pela CPU (glifos, atlas) listada em `index.txt` e salva. | `cvk_texdiag.c` |
| `CVK_DUMP_TEXELS_MAX` | Quantas escritas (padrão 2000). | `cvk_texdiag.c` |
| `CVK_DUMP_GLSL` | Pasta: o GLSL traduzido de cada shader. | `cvk_shader.c` |
| `CVK_UI_TRACE` | Pasta: arma o trace de desenhos; `touch <pasta>/go` com a tela aberta grava `trace_<n>.txt` (texturas, vértices, uniforms de cada desenho). | `cvk_uitrace.c` |
| `CVK_UI_TRACE_EVERY` | Também um trace a cada S segundos, sem precisar do `go`. | `cvk_uitrace.c` |
| `CVK_DRAW_TRACE` | Agrupa desenhos pela cadeia de chamadas do jogo (`1`); `2` e `3` seguem o job de desenho de modelos. | `cvk_drawtrace.c` |
| `WT_DRAWTAG_DUMP`, `WT_SHOT_DIR`, `WT_SHOT_FIGHT` | Bytes brutos de desenhos escolhidos e capturas de quadros marcados (herdado). | `nvn_dt.h` |
| `WT_FONTLOG`, `WT_FONTDUMP` | Log das chamadas de fonte e dump de cada glifo. | `nnfontll.c`, `fontll_sfnt.c` |

## 9. Runtime de baixo nível (depuração do port)

> Os antigos `core/hostrt.c` e `cxx/nncxxrt.c` foram fatiados em `hostrt_*.c` e `cxxrt_*.c`
> (ver `docs/hostrt-modules.md` e `docs/cxxrt-modules.md`); a coluna "Arquivo" aponta ao
> módulo que hoje lê cada variável.

| Variável | O que faz | Arquivo |
|---|---|---|
| `WT_STRICT` | Falha em qualquer import ligado a uma implementação trivial (auditoria). | `hostrt_audit.c` |
| `WT_AUDIT_COUNTS`, `WT_AUDIT_DUMP` | Contagem de chamadas por import e dump dos bindings, ao sair. | `hostrt_audit.c` |
| `WT_IMPORT_COUNTS` | Conta todas as chamadas de imports (`2` lista todos os alcançados). | `hostrt_import.c` |
| `WT_IMPORT_WATCH` | Cronometra as chamadas de um import pelo nome. | `hostrt_import.c` |
| `WT_DUMP_UNREG`, `WT_DUMP_UNREG2`, `WT_DUMP_UNREG_FINAL` | Lista imports sem handler (em momentos diferentes do boot). | `nnmisc.c`, `nnsdk2.c`, `nncxxrt.c` |
| `WT_NVN_MISSING` | `warn`: função NVN ausente avisa e devolve 0, em vez de parar. | `nvn_stub.c` |
| `WT_ICALLS` | `<início s>,<duração s>`: registra chamadas indiretas distintas. | `hostrt_dispatch.c` |
| `WT_CHAIN` | Specs separadas por `;` para rastrear cadeias de chamada no boot. | `boot_diag.c` |
| `WT_PROF` | `<início s>,<duração s>[,modo]`: amostrador de CPU interno. | `boot_diag.c` |
| `WT_EXPERIMENT_POKE` | Altera um byte de dados do jogo (**só experimento**). | `hostrt_dispatch.c` |
| `WT_NO_PROTECT` | `1` não protege código e constantes contra escrita. | `hostrt_image.c`, `nnmisc.c` |
| `WT_NO_FMA3` | `1` usa o caminho de CPUs sem FMA3. | `game_shim.c` |
| `WT_MAIN_STACK` | Tamanho da pilha da thread principal em bytes. | `boot.c` |
| `WT_GUEST_SPACE_TRY` | Tentativa de reservar o espaço de endereços guest (uso interno no reinício). | `plat_posix.c` |
| `WT_CODE_PREFETCH` | `0` desliga a pré-leitura do código ao iniciar. | `hostrt_image.c` |
| `WT_LIFT_INSTALL`, `WT_LIFT_SKIP` | `0` não instala as funções do SDK recompiladas; ou pula as listadas. | `nnsdk2.c` |
| `WT_OBJ_LOCKFREE` | `0` volta a travar a busca de objetos do `nn::os`. | `os_threads_sync.c` |
| `WT_EH_STATE`, `WT_UNWIND_LOG` | Tabela antiga de exceções e log de cada quadro de cada `throw`. | `cxxrt_ehstate.c`, `nnunwind.c` |
| `WT_NO_READABLE_CACHE`, `WT_READABLE_FORGET_ALL` | Comportamentos antigos do cache de memória legível. | `cxxrt_mem.c` |
| `WT_CXXRT_SELFTEST`, `WT_SDK_SELFTEST`, `WT_NVN_GLTEST` | Autotestes do runtime C++, do SDK e do OpenGL. | `nncxxrt.c` (orquestrador + selftest), `nnsdk2.c`, `nvn_c4.c` |
| `WT_TZ_DUMP` | Dump da regra de fuso horário (checagem). | `tests/nntime/tztest.c` |
| `WT_PKZ_JOBS` | Threads do extrator de `.pkz` (padrão 8). | `pkz_dump.c` |
