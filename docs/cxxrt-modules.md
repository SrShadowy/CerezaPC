# `nncxxrt`: mapa de módulos

O runtime C++ ABI era um único `src/runtime/cxx/nncxxrt.c` de **947 linhas**, a maior dívida do
`ROADMAP.md` §3 (2× o teto de 450 do `AGENTS.md` §5). Em 2026-11-29 foi fatiado pelo mesmo método
do `hostrt.c` (ver `docs/hostrt-modules.md`): **lógica movida verbatim**, só realocação e troca de
`static` por `extern` no estado realmente compartilhado.

## Módulos (todos em `src/runtime/cxx/`)

| Arquivo | Linhas | Responsabilidade |
|---|---|---|
| `nncxxrt.c` | 41 | **Orquestrador.** `register_cxxrt_imports()` e o `#include "cxxrt_selftest.h"` no fim. |
| `cxxrt_internal.h` | 110 | **Contrato comum.** Macros `A0..A3`/`RET`/`P64`, `RD_CHANGES`, `EXC_MAGIC`/`UW_CLASS`, enum `TI_*`, POD `ExcHeader`/`EhState`, `extern` do estado compartilhado e protótipos. Sem lógica, sem offsets guest. |
| `cxxrt_mem.c` | 141 | Regiões guest, cache de legibilidade (`cxxrt_readable`), `cxxrt_call`, `cxxrt_guest_delete`, dump de pilha guest, `fatal`. |
| `cxxrt_rtti.c` | 71 | Tabelas `__cxxabiv1`, `ti_kind`/`ti_same`/`ti_upcast`, `cxxrt_type_name`, `__dynamic_cast`. |
| `cxxrt_ehobj.c` | 40 | `__cxa_exception` (`ExcHeader`), alocação/liberação de objetos de exceção, `exception_ptr`, `eh_type_name`. |
| `cxxrt_ehstate.c` | 91 | Estado de throw por `Ctx` (FLS, com a tabela antiga como fallback via `WT_EH_STATE`). |
| `cxxrt_ehimage.c` | 123 | `.eh_frame_hdr`: registro de imagens, LEB128/DW_EH_PE, `eh_find_function`, resume entries de `main`. |
| `cxxrt_ehflow.c` | 129 | Personality (LSDA), `std::terminate`, `raise`, `__cxa_throw`, `cxxrt_throw_report`. |
| `cxxrt_abi.c` | 311 | Handlers Itanium (`__cxa_*`), guard variables, classes de exceção padrão, vtables/typeinfo, `cxxrt_install_data()` e as duas tabelas de imports. |

Todos abaixo da **meta ideal de 350 linhas**; o contrato em 110 (≤ 120). A interface pública
permanece em `hostrt.h` (regiões/imports) e `eh_runtime.h` (unwinder, inalterado).

## Por que o contrato é maior que o do `hostrt.c`

Este arquivo era bem mais entrelaçado. Dois "agregadores" no fim referenciam dezenas de `static`:

- **`cxxrt_selftest.h`** (292 linhas) é incluído **no fim** do `.c` e usa ~22 internos
  (`g_rd_asked`, `g_vt_class`, `ti_upcast`, `g_ti_exception`, `RD_CHANGES`, …).
- **`cxxrt_replace[]` / `cxxrt_fill[]`** referenciam ~20 handlers `static`.

Decisões para manter o fatiamento verbatim e de baixo risco:

1. O selftest **continua incluído no orquestrador**, sem mover para `tests/` nem reescrever.
   O contrato declara os internos que ele precisa; nenhum arquivo de QA foi tocado.
2. As tabelas de imports **foram para `cxxrt_abi.c`**, junto dos handlers que elas referenciam.
   O módulo expõe `cxxrt_register_abi_imports()`, que faz as duas primeiras etapas de registro;
   `register_cxxrt_imports()` chama isso primeiro e mantém **exatamente a ordem original**
   (replace → fill → `register_cxxlib_imports` → `register_libc2_imports` → `eh_register_image`
   → `eh_bind_main` → `WT_DUMP_UNREG_FINAL` → selftest).
3. Só o estado usado por ≥2 unidades (ou pelo selftest) virou `extern`. O resto continua `static`
   no dono (`rd_bring_up_to_date`, `ti_collect`, `eh_state_table`, `g_eh_image`, `g_guard_*`,
   `make_vtable`/`make_ti`, todos os `abi_*`/`iocat_*`/`throw_*`, etc.).

### Armadilha resolvida: definições tentativas duplicadas

O original declarava `g_vt_out_of_range`, `g_ti_out_of_range`, `g_vt_bad_cast`,
`g_ti_length_error` etc. **duas vezes** (linhas 678 e 759–763). Em C11 isso é legal: são
*definições tentativas* que o compilador funde. Ao transformar quatro delas em `extern`, as
declarações `static` remanescentes colidiriam ("static declaration follows non-static
declaration"). Cada uma dessas quatro tabelas passou a ter **uma única definição** em
`cxxrt_abi.c`; as demais duplicatas permanecem `static` e seguem fundindo como antes.

## Fluxo de dependências

Nenhum `cxxrt_*.c` inclui outro módulo: todos incluem apenas `cxxrt_internal.h`, que por sua
vez inclui `runtime.h` / `hostrt.h` / `eh_runtime.h`. O orquestrador conhece os módulos só pelos
protótipos do contrato. Consumidores externos (`nnunwind.c`, `nncxxlib.c`, `nniostream.c`,
`nnsdk2.c`, `hitch.c`, `boot.c`) mantêm suas declarações ad-hoc, compatíveis com o contrato.

`tools/build/build_game.py` já compila todos os `*.c` de `cxx/` — **nenhuma alteração no build**.
Compilação incremental: mudar `cxxrt_abi.c` recompila só ele e relinka.

## Verificação

- `python3 tools/build/build_game.py --runtime-only` → 8 unidades compiladas, `cereza-game` linkado.
  O `cxxrt_selftest.h` compilou junto do orquestrador, o que confirma que o contrato cobre todos
  os internos que o QA usa.
- `nm -g --defined-only`: `nncxxrt.o` original (`git show HEAD`) × união dos 8 novos objetos →
  **0 símbolos perdidos**; 29 adições são exatamente o estado que deixou de ser `static` e as
  funções de fronteira (`cxxrt_register_abi_imports`, `eh_bind_main`, `eh_raise`, `eh_state`,
  `exc_*`, `fatal`, `rd_*`, `ti_*`).
- `tools/qa/audit.sh`: **8/8 etapas, 0 erros, 12 avisos** (dívida conhecida já catalogada). O novo
  contrato `cxxrt_internal.h` (110 linhas) entra em `RUNTIME_CONTRACTS` e `nncxxrt.c` sai do
  `KNOWN_DEBT`; a contagem de arquivos > 450 caiu de 11 para 10. `sdk_test.sh` passou depois que a
  refatoração paralela em `src/sdk/` foi concluída pelo usuário.
- Verificado em runtime (2026-11-29): smoke de boot de 3 s e replay da rota gravada `fps`
  (exit 0, 1.101.092 draws, 0 falhas de pipeline), `WT_SDK_SELFTEST=1` e `WT_PAD_SELFTEST=1`
  (63/63), `shader_warmup_check.sh`, `perf_monitor.sh` e `leak_check.sh` contra jogo vivo.
- `WT_CXXRT_SELFTEST=1` **falha neste ambiente por motivo pré-existente**, não por este fatiamento:
  o `main.elf` disponível não importa `__cxa_guard_abort` (só `acquire`/`release`) e vários
  imports que o selftest exige (`sscanf`, …) não têm handler. Comprovado com um binário baseline
  montado a partir de `hostrt.c` + `nncxxrt.c` do `HEAD` (sem nenhum módulo novo): **as mesmas
  154 falhas e o mesmo hang**, com diff de log apenas de timestamp/ASLR/config. O selftest precisa
  de uma imagem de jogo com o conjunto completo de imports para ser um gate verde.
