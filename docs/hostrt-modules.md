# `hostrt`: mapa de módulos

O runtime de host era um único `src/runtime/core/hostrt.c` de **911 linhas**, catalogado como
dívida no `ROADMAP.md` §3 e no `KNOWN_DEBT` do `tools/qa/audit.sh`. Ele misturava nove domínios
que o `AGENTS.md` §5 manda isolar (orquestrador ≤ 300, motores ≤ 450, hooks por domínio ≤ 350,
contratos ≤ 120).

Em 2026-11-29 o arquivo foi fatiado. **A lógica foi movida verbatim** — não houve reescrita de
comportamento, apenas realocação, remoção de `static` no estado genuinely compartilhado e um
orquestrador fino. A suíte `audit.sh`, o `sdk_test.sh` e o link real do `cereza-game` passam.

## Módulos (todos em `src/runtime/core/`)

| Arquivo | Linhas | Responsabilidade |
|---|---|---|
| `hostrt.c` | 18 | **Orquestrador.** Só `runtime_init()`, que chama os `*_init*`/`*_install*`/`*_load*` na mesma ordem do arquivo antigo. |
| `hostrt.h` | 52 | **Interface pública.** Inalterada em comportamento; +5 protótipos que antes eram declarados ad-hoc em `boot.c`, `boot_diag.c`, `watch.c`, `nncxxrt.c` e `cvk_drawtrace.c`. |
| `hostrt_internal.h` | 75 | **Contrato comum.** Só POD (`HostFn`), constantes (`MAX_HOSTFN`), `extern` do estado compartilhado e protótipos. Sem lógica, sem leitura de memória guest, sem offsets. |
| `hostrt_report.c` | 90 | `trace_printf`, buffering `rpt_*`, `report_and_exit`, `guest_trap`/`guest_unimpl`/`guest_svc`, `current_guest_ctx`, dump de registradores. |
| `hostrt_dispatch.c` | 238 | Hash/busca guest→host, `guest_function_of`, `call_indirect`, `call_guest`, `bad_icall`, tabela de host functions (`hostfn_*`), diagnóstico `icall_*`/`WT_ICALLS`/`WT_EXPERIMENT_POKE`, `stx_diag`. |
| `hostrt_import.c` | 198 | `register_imports`, `import_lookup*`, `import_set_address`/`import_data`/`import_address`, `host_import` (+ `WT_IMPORT_WATCH`), contagens, `print_import_summary`, `g_guest_frozen`. |
| `hostrt_image.c` | 100 | `plat_map_fixed` do ELF, leitura, relocações, proteção R-X/R-- (`WT_NO_PROTECT`) e `code_prefetch` (`WT_CODE_PREFETCH`). |
| `hostrt_crash_posix.c` | 101 | Inteiro sob `#ifndef _WIN32`: `crash_signal`, `stack_signal`/`stacks_signal` (`SIGUSR1`, só Linux) e `hostrt_crash_install` (sinais). |
| `hostrt_crash_win.c` | 41 | Inteiro sob `#ifdef _WIN32`: `crash_filter` (`RtlVirtualUnwind`) e `hostrt_crash_install` (`SetUnhandledExceptionFilter`). |
| `hostrt_audit.c` | 192 | Fake audit / `WT_STRICT`, `WT_AUDIT_DUMP`, `WT_AUDIT_COUNTS`, `audit_trivial`, listas geradas `fake_whitelist.h` / `fake_openlist.h`. |

Todos ficaram abaixo até da **meta ideal de 350 linhas** (nenhum acima de 450).

## Contrato e isolamento (AGENTS.md §5.2 / §5.3)

- **Unidirecional:** nenhum `hostrt_*.c` inclui outro módulo; todos incluem apenas `hostrt.h`
  (público) + `hostrt_internal.h` (contrato) + headers POD de plataforma/runtime. O orquestrador
  conhece os módulos apenas pelos protótipos do contrato.
- **Estado por domínio:** tudo que é usado por um único domínio ficou `static` no `.c` dele
  (`g_fn_hash`, `g_icall*`, `g_spare*`, `g_watch_sym`, `g_import_count_all`, `g_strict`,
  `g_audit_*`, `RPT_CAP`/`t_rpt*`, `g_stack_done`, a pilha alternativa de sinal, etc.).
- **Estado compartilhado** (declarado `extern` no contrato, definido uma vez no domínio dono):

  | Símbolo | Definido em | Também usado por |
  |---|---|---|
  | `g_handlers`, `g_import_calls`, `g_import_addr`, `g_guest_frozen` | `hostrt_import.c` | `hostrt_audit.c`, `hostrt_image.c`, `pcmenu.c` |
  | `g_import_open` | `hostrt_audit.c` | `hostrt_import.c` |
  | `g_by_host`, `g_hostfn`, `g_hostfn_count` | `hostrt_dispatch.c` | `hostrt_image.c`, `hostrt_audit.c` |
  | `t_cur_ctx` (`_Thread_local`) | `hostrt_report.c` | `hostrt_dispatch.c`, `hostrt_crash_posix.c` |

- Funções de fronteira explicitadas no contrato: `hostrt_*_init/install/load/start`,
  `audit_hostfn`/`audit_path_hostfn`/`audit_path_hit`/`audit_strict_on`/`audit_exit_counts`,
  `dump_guest_registers`, `import_address`, `guest_freeze_wait`, `icall_*` e os relatórios de
  outros subsistemas (`print_devinfo_summary`, `display_report`, `audio_report`, `hid_report`,
  `os_thread_report`, `guest_thread_name_of`, `nvn_front_frame_next`).

## Ordem de inicialização (preservada)

`runtime_init()` chama, na mesma sequência do `hostrt.c` antigo:

1. `hostrt_import_init()` — `calloc` de handlers/contagens/ordem + leitura de `WT_IMPORT_COUNTS`/`WT_AUDIT_COUNTS`.
2. `hostrt_dispatch_init()` — `g_by_host` (cópia + `qsort`), `fn_hash_build()`, sanity do intervalo de endereços.
3. `hostrt_report_init(trace_path)` — `fopen` do trace.
4. `hostrt_crash_install()` — filtro de exceção / sinais.
5. `hostrt_image_load(elf)` — mapeamentos, `FILE_OFF`, relocações, proteção.
6. `hostrt_prefetch_start()` — thread de prefetch (depois da leitura da imagem, como antes).

`import_set_address()` continua podendo ser chamado **antes** de `runtime_init()` (boot.c aloca
`g_import_addr` preguiçosamente); `register_imports()` e `audit_startup()` continuam **depois**.

## Build

`tools/build/build_game.py` (`step_runtime`) já compila todos os `*.c` de `src/runtime/core/`;
**nenhuma alteração no build foi necessária**. A compilação é incremental por unidade: mudar
`hostrt_audit.c` recompila só ele e relinka.

## Verificação

- `python3 tools/build/build_game.py --runtime-only` → 7 unidades compiladas, `cereza-game` linkado.
- Comparação de símbolos globais (`nm -g --defined-only`) entre o `hostrt.o` original (via `git show HEAD`)
  e a união dos novos objetos: **nenhum símbolo consumido externamente perdido**; as adições são
  apenas o estado que deixou de ser `static` e as funções de init.
- `tools/qa/audit.sh`: **8/8 etapas, 0 erros** (incluindo a etapa 6, `sdk_test.sh`, que passou depois
  que a refatoração paralela em `src/sdk/` foi concluída pelo usuário). Limites modulares, sala limpa,
  compactação e paridade de opções OK; o novo contrato `hostrt_internal.h` (75 linhas) respeita o
  teto de 120. Nenhum arquivo de `src/sdk/` foi tocado por este trabalho.
- Verificado em runtime (2026-11-29): smoke de boot de 3 s e replay da rota gravada `fps`
  (exit 0, 1.101.092 draws, 0 falhas de pipeline, nenhum `GUEST TRAP`/`HOST SIGNAL`), além de
  `WT_SDK_SELFTEST=1`, `WT_PAD_SELFTEST=1` (63/63), `shader_warmup_check.sh`, `perf_monitor.sh`
  e `leak_check.sh` contra jogo vivo. A validação de compilação/link/símbolos/auditoria está
  descrita acima; não há dump/asset proprietário versionado no repositório.
