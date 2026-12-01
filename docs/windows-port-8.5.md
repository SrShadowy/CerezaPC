# Fase 8.5 — Mapa arquivo-a-arquivo do isolamento POSIX (alvo `--windows`)

Levantamento de 2026-11-30 sobre 246 arquivos `.c`/`.h` (`src/runtime/`, `src/hooks/`,
`tests/`, `src/platform/`), excluindo `third_party/`, `gen/`, `gen_static/`, `split/`,
`posix/` e `macos/`. **Nenhum arquivo foi alterado por este documento.**

---

## 1. O enquadramento que muda o tamanho do trabalho

O runtime **não é POSIX por acidente**: ele é escrito contra **nomes Win32**.

- No Linux, `#include <windows.h>` resolve para o stub `src/runtime/posix/windows.h`,
  que inclui `plat/plat.h`. O branch POSIX de `plat.h` (`plat_posix_*.h`) **declara** ~60 funções
  Win32 e os `plat_posix*.c` as **implementam** sobre POSIX.
- No PE, `plat.h` → `plat_win32.h` inclui o `<windows.h>` **real** do mingw-w64 (8.3) e define
  5 helpers `plat_*` inline via `VirtualAlloc`/`VirtualProtect`. Os `plat_posix*.c`
  **já estão** inteiramente `#ifndef _WIN32`.

Consequência: **`<windows.h>` / `plat.h` + nomes Win32 = portável por construção**.
O que quebra o PE é o **POSIX cru** em ~38 unidades sem guard. O `build_target.py`
já avisa isso ("~40 unidades"). A conta bate: **37 WIN32 + 1 EXCLUIR = 38**.

`step_runtime()` compila `RUNTIME/*.c` + `RUNTIME_MODULES` + `nvn_vk`/`cvk` + `tests/*.c`
**sem filtro de plataforma**; no Windows só *acrescenta* `src/platform/*_win.c`.
`hooks_*.c` e `game_shim.c` vão para `step_game_lib()` — também precisam compilar no PE.

### Padrão a replicar (modelo limpo, já no repo)

| Modelo | Onde |
|---|---|
| Dois branches no header + implementação em `*_win.c` | `src/platform/os_file.h`, `os_sync.h` |
| `#ifdef __linux__` isolando uma chamada Linux | `core/boot.c:9` (include) e `:211` (`prctl`) |
| Um arquivo por plataforma, cada um inteiro sob guard | `core/hostrt_crash_posix.c` / `core/hostrt_crash_win.c` |
| Inclusão escolhida por `#ifdef` no orquestrador (unity build) | `display.c` → `display/display_win32.c` ou `display/display_sdl_{input,window}.c` |
| Branch Win32 completo ao lado do POSIX | `core/hostrt_image.c:13/26` |

---

## 2. JÁ PRONTO (não mexer)

| Grupo | Qtd. | Arquivos |
|---|---|---|
| **GUARD já aplicado** (5 `.c`, viram unidade vazia no PE) | 5 | `plat/plat_posix.c`, `plat/plat_posix_fs.c`, `plat/plat_posix_mem.c` (+ `_linux.c`, `_apple.c`), `plat/plat_posix_sync.c`, `audio/plat_audio_sdl.c` |
| **JA_WIN32** (branch Win32 completo) | 24 | `plat/plat.h`, `core/runtime_abi.h`, `core/game_shim.c`, `core/hostrt_crash_win.c`, `core/hostrt_image.c`, `audio/nnaudio_out.c`, `display.c`, `display/display_win32.c`, `display/display_window.c`, `display/display_internal.h`, `fs/pkz_dump.c`, `nn/nnpl.c`, `tex/tex_pack.c`, `nvn/vk_glslang_shim.c`, `hid/nnhid_internal.h`, `ui/pcmenu.c`, os 6 `src/platform/*`, `tests/runtime_selftests.c`, `tests/test_pad.c` |
| **PORTÁVEL puro** | ~164 | C padrão, SDL3, Vulkan, `__atomic_*`, `__int128`, vector builtins, tabelas de imports HLE |

**Falsos positivos confirmados** (não são dependência POSIX): `nn/os_threads_sync.c` (imports `pthread_*` na tabela),
`nn/nnsdk.c:243-244`, `cxx/libcxx.c:262`, `nn/nnsdk2.c:131-134`,
`nn/cereza_imports.c:21` = **strings de nomes de imports / comentários**;
`cvk.h:13`, `cvk_res.h:62`, `cvk_watch.c:5` = comentários sobre userfaultfd;
`MAP_MODE_LINEAR`, `MAP_ARRAY`, `MAP_NEAREST`, `MAP_SCAN` = enums Vulkan/textura.

---

## 3. O TRABALHO REAL — 37 unidades WIN32 + 1 EXCLUIR

Equivalentes **já prontos no repo**: `src/platform/os_sync_win.c` (`SRWLOCK`,
`CONDITION_VARIABLE`, `QueryPerformanceCounter`, `Sleep`, `SwitchToThread`,
`GetCurrentProcessId`, `OpenProcess`) e `src/platform/os_file_win.c`.
Do `<windows.h>` real: `CreateThread`, `InitOnceExecuteOnce`, `FlsAlloc`,
`GetSystemInfo`, `GetModuleFileNameA`, `FindFirstFileA`, `VirtualAlloc`,
`GetWriteWatch`, `CRITICAL_SECTION`.

### 3.1 `src/runtime/cvk/` (21) — raiz comum: `cvk_internal.h:8,42`

| Arquivo | POSIX | Trocar por |
|---|---|---|
| `cvk_internal.h` | `<pthread.h>`:8, `pthread_mutex_t lock`:42 | `CRITICAL_SECTION` / `SRWLOCK`; **mexer aqui propaga para todos** |
| `cvk_exec.c` | `pthread_mutex_lock/unlock`:296,298 | `Enter/LeaveCriticalSection` |
| `cvk_obj.c` | :97,99 | idem |
| `cvk_diag.c` | :277,280 | idem |
| `cvk_pipe.c` | `pthread_mutex_t`:31, lock/unlock:148,150 | idem |
| `cvk_gpl.c` | `pthread_mutex_t`:39, lock/unlock:56,65 | idem |
| `cvk_varcache.c` | `pthread_mutex_t`:36, lock/unlock:112,118 | idem |
| `cvk_smp.c` | `pthread_mutex_t`:22, lock/unlock:113,130 | idem |
| `cvk_device.c` | `pthread_mutex_init`:274 | `InitializeCriticalSection` |
| `cvk_stall.c` | `<pthread.h>`:9, mutex:24, `clock_gettime`:30, lock:35,38 | misto: mutex + QPC |
| `cvk_xfer.c` | `clock_gettime(CLOCK_MONOTONIC)`:39 | `QueryPerformanceCounter` |
| `cvk_get.c` | :28 (`now_ns()` L26-30) | QPC/QPF |
| `cvk_fg.c` | :55 | QPC |
| `cvk_prep.c` | :40 | QPC |
| `cvk_stats.c` | :35 | QPC |
| `cvk_up.c` | `<unistd.h>`:16, mutex/cond:127-136, `sysconf`:173, `pthread_create/detach`:176-178, `cond_broadcast`:205 | thread pool: `CreateThread` + `GetActiveProcessorCount` + `CONDITION_VARIABLE` |
| `cvk_pipeq.c` | `<unistd.h>`:17, mutex/cond:29-30, `pthread_once`:35/45, `sysconf`:71, `pthread_create/detach`:75-76, `CLOCK_REALTIME`:115, `cond_timedwait`:125 | `InitOnceExecuteOnce`; `CLOCK_REALTIME` → `GetSystemTimeAsFileTime` |
| `cvk_shq.c` | `<unistd.h>`:13, mutex/cond:32-33, `sysconf`:107, `pthread_create/detach`:111-113, `cond_wait`:96 | idem |
| `cvk_swap.c` | mutex/cond/once:267-269, `CLOCK_MONOTONIC`:281, `cond_timedwait`:286, `pthread_condattr_setclock`:309, `pthread_create/detach`:312-313, `pthread_once`:353 | `CONDITION_VARIABLE` tem clock fixo (não há `setclock`) |
| `cvk_shader.c` | `<sys/stat.h>`:15, mutex/cond:33-34, `clock_gettime`:43, lock:89/101, cond:107/114, `pthread_self`:195 | **branch `_WIN32` parcial** em `:139` cobre só `_mkdir`; o resto segue cru |
| `cvk_uitrace.c` | `<unistd.h>`:17 | include vestigial (só `fclose`:72) — remover/guardar |

### 3.2 `src/runtime/fs/` (5) — raiz: `nnfs_internal.h:12-13`

| Arquivo | POSIX | Trocar por / Observação |
|---|---|---|
| `nnfs_internal.h` | `<dirent.h>`:12, `<pthread.h>`:13 | Já inclui `os_file.h`/`os_sync.h`:16-17 — **trocar os includes crus pelos contratos** |
| `nnfs.c` | `PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP`:18, lock/unlock:21-22 | **8.5a**: extensão GNU; `SRWLOCK` **não é recursivo** → `CRITICAL_SECTION` ou `os_mutex_t` recursivo explícito. Não migrar sem isso (deadlock) |
| `nnfs_pkz.c` | `pthread_rwlock_t`:17/19, `opendir/dirent`:88-91, `rwlock_*`:199-315 | `SRWLOCK` tem shared/exclusive mas **não é recursivo e não faz upgrade rd→wr**; `dirent` → `FindFirstFileA`. `os_file_pread`:161/233 já é portátil |
| `nnfs_romfs.c` | `<sys/mman.h>`:4, `readlink("/proc/self/exe")`:57/141, `mprotect`:129/131, `dirent`:110-156/372-375 | `GetModuleFileNameA`, `VirtualProtect`/`plat_protect`, `FindFirstFile*` |
| `nnfs_save.c` | mutex:13, `dirent`:29-57/152-156/328-331, `getpid`:163/193/283, `clock_gettime`:262, `fsync+fileno`:302 | `os_get_pid()`, QPC, `os_file_flush`/`FlushFileBuffers`, `_fileno`. `os_is_process_alive`:163 já é portátil |

### 3.3 `src/runtime/hid/` (5), `movie/` (3), `nn/` (2), `hooks/` (1)

| Arquivo | POSIX | Trocar por |
|---|---|---|
| `hid/nnhid.c` | `<unistd.h>`:7, `getpid`:59, `setenv`:262 | `GetCurrentProcessId`; `setenv` do CRT mingw |
| `hid/nnhid_mouse.c` | `clock_gettime`:47 | QPC |
| `hid/nnhid_script.c` | `clock_gettime`:13 | QPC |
| `hid/nnhid_sensors.c` | `clock_gettime`:13 | QPC |
| `hid/nnhid_xinput.c` | `clock_gettime`:66 | QPC — **branch `_WIN32`:11 cobre só `WINAPI`** |
| `movie/nnmovie_dec.h` | `<unistd.h>`:9 | include vestigial — remover/guardar |
| `movie/nnmovie_decoder.c` | `<unistd.h>`:9, `clock_gettime`:20, `getpid`:22 | QPC + `GetCurrentProcessId` |
| `movie/nnmovie_extractor.c` | `clock_gettime`:90 | QPC |
| `nn/nnsdk.c` | `posix_memalign`:188 | `_aligned_malloc` (L243-244 são **strings** de imports) |
| `nn/nnsdk2.c` | `<sys/mman.h>`:12, `mmap`:91-92, `munmap`:101, `mprotect`:112 | `plat_alloc`/`plat_reserve`/`plat_protect` (`plat_win32.h` / `plat_posix_memory.h`). L131-134 são strings |
| `hooks/hooks_timing.c` | `clock_gettime(CLOCK_MONOTONIC)`:37 | **Compilado em `step_game_lib()`**; `hooks_common.h` não traz `plat.h` → usar QPC/`GetTickCount64` próprio |

### 3.4 EXCLUIR do alvo PE (1)

| Arquivo | Motivo |
|---|---|
| `cvk/cvk_drawtrace.c` | Diagnóstico Linux puro de RE: `<linux/perf_event.h>`:24, `perf_event_open`, `sigaction`:160, `/proc/self/task`:165-166, `dladdr`:184, `pthread_mutex_t`:195. **Nenhum guard**. Retirar da lista de fontes quando `TARGET.windows` (ou guardar inteiro + stub vazio). Alternativa: `plat_posix_mem_linux.c` (userfaultfd) também pode sair em vez de só guard. |

---

## 4. Armadilhas

1. **`plat_windows*.c` não existem** — o lado Win32 é o `<windows.h>` real + `src/platform/os_*_win.c`. Não criar esses arquivos.
2. **`plat.h` branch `_WIN32` (L15–30) não declara nada pendente**: são 5 `static inline` completas. Quem declara ~60 símbolos é o branch **POSIX** (L31–459), e quem implementa são os `plat_posix*.c` — no PE eles vêm do SDK real. Os únicos helpers sem equivalente 1:1 (`plat_path`:349, `plat_fopen`:350, `_get_osfhandle_fd`:263, `plat_fd_handle`:342, `plat_exit_process`:443, `plat_mprotect`:370/374, `plat_map_at`:371) são exclusivos do branch POSIX e **não quebram o PE**.
3. **`display/*.c` não são TUs**: são `#include`-ados por `display.c:131-137`. Não adicionar à lista de fontes.
4. **`prctl` já está isolado** (`boot.c:9/211`, `#ifdef __linux__`) — **não** é pendência.
5. **`libc-soft`** (`strcasecmp`, `strdup`, `setenv`, `putenv`, `fseeko`, `localtime_r`, `gmtime_r`, `fileno`) é fornecido pelo CRT mingw-w64; conferir apenas se o `-std` esconde `localtime_r`. Exceção real: `posix_memalign`.
6. **`os_sync_win.c` já cobre** `kill(pid,0)` via `OpenProcess`/`GetExitCodeProcess` e `os_get_pid()` via `GetCurrentProcessId`.
7. **8.5a antes de qualquer migração de `nnfs.c`**: definir um `os_mutex_t` recursivo nos dois backends, senão deadlock.

---

## 5. Ordem sugerida de implementação

1. **`cvk_internal.h`** (raiz: troca de `pthread_mutex_t` propaga para 9 arquivos).
2. **Relógio**: centralizar `now_ns()`/`clock_gettime` num helper de plataforma e trocar os 13 call sites (`cvk_*`, `hid/*`, `movie/*`, `hooks_timing.c`, `nnfs_save.c`).
3. **Threads/cond** dos 4 workers (`cvk_up.c`, `cvk_pipeq.c`, `cvk_shq.c`, `cvk_swap.c`).
4. **FS**: `nnfs_internal.h` → `nnfs.c` (8.5a) → `nnfs_pkz.c` → `nnfs_romfs.c` → `nnfs_save.c`.
5. **Excluir** `cvk_drawtrace.c` no `step_runtime()` do PE.
6. **Limpeza**: includes vestigiais (`cvk_uitrace.c`, `nnmovie_dec.h`).

## 6. Critério de conclusão

- `python tools/build/build_game.py --windows` compila **todos** os `.c` listados sem erro.
- `tools/qa/build_target_selftest.py` e `tools/qa/audit.sh` continuam **100% verdes** no Linux
  (o golden master do alvo ELF não pode mudar).
- Nenhum `<windows.h>` vaza para `src/runtime/` HLE fora de `plat.h` e dos branches `_WIN32`
  já existentes; `<windows.h>` novo fica confinado a `src/platform/*_win.c`.
- `build/wt_glslang.dll` continua sendo PE no alvo Windows e ELF renomeado no Linux.
