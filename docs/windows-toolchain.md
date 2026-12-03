# Toolchain Windows (PE)

O build Windows (`build_game.py --windows`, `package_windows.py`) precisa de um clang que gere PE
(`x86_64-w64-mingw32-clang`) e das bibliotecas Windows de SDL3, Vulkan loader, FFmpeg, glslang e libopus.
Nada disso é versionado: a toolchain vive fora do repositório e o build só lê o caminho (`CEREZA_MINGW_SYSROOT`).
Confira a qualquer momento com:

```bash
python3 tools/build/build_game.py --windows --check-toolchain
```

## No Linux (cross-compile)

```bash
python3 tools/build/fetch_win_toolchain.py
```

O script monta tudo em `~/.cache/cereza-toolchain` (~250 MB baixados, ~1,7 GB extraídos):

- **llvm-mingw** (release do mstorsjo, versão hospedada no Linux), fixada no script (`LLVM_MINGW`);
- os **pacotes MSYS2 clang64** de SDL3, vulkan-loader/headers, ffmpeg, glslang e opus, com o fecho de dependências
  calculado pelo índice oficial (`clang64.db`); cada pacote é conferido pelo SHA-256 do índice;
- a junção das bibliotecas ao llvm-mingw, onde o compilador e o `mingw_env.py` procuram (sem sobrescrever o que o
  llvm-mingw já tem).

`--list` mostra os pacotes e tamanhos sem baixá-los. No fim ele imprime o `CEREZA_MINGW_SYSROOT` a usar:

```bash
CEREZA_MINGW_SYSROOT=~/.cache/cereza-toolchain/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64 python3 tools/build/package_windows.py
```

O resultado é `dist/CerezaPC-windows-<data>.zip` (+ `.sha256`). Testado em 2026-12-03: o pacote roda no wine até o
jogo (tela de título, áudio, 30 fps), ver `SHADOW_CHANGES.md` §46.

O pacote traz o jogo (`bin/`, `Jogar.bat`) e o **launcher** como código (`Launcher.bat`, `launcher/`,
`tools/extract/nso2elf.py`; só arquivos versionados no git, a capa local `launcher/resources/` fica de fora). O
`Launcher.bat` precisa de Python 3.10+ no PATH e instala PyQt6 + lz4 numa `.venv` na primeira vez; o launcher acha o
jogo em `bin\cereza-game.exe` (no repositório, `build-win\cereza-game.exe`) e esconde as abas de QA, que dependem dos
scripts do repositório.

Para rodar no wine a partir da pasta extraída (os arquivos do jogo são os SEUS, em `targets/`):

```bash
cd CerezaPC-windows-<data>/bin && WT_ROMFS='Z:\caminho\targets\romfs' WT_USERDATA='Z:\caminho\userdata' wine cereza-game.exe 'Z:\caminho\targets\exefs\main.elf'
```

## No Windows

MSYS2 com o ambiente **clang64**:

```bash
pacman -S mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-sdl3 mingw-w64-clang-x86_64-vulkan-loader mingw-w64-clang-x86_64-vulkan-headers mingw-w64-clang-x86_64-ffmpeg mingw-w64-clang-x86_64-glslang mingw-w64-clang-x86_64-opus
```

O `mingw_env.py` acha `C:\msys64\clang64` sozinho (ou `MSYS2_ROOT`, ou `CEREZA_MINGW_SYSROOT`). Depois,
`build_windows.bat` na raiz compila e gera o zip em `dist/`.

## Notas

- O alvo é Windows 10 (`_WIN32_WINNT=0x0A00`, em `build_target.py`): o runtime usa CPU sets, `SetProcessInformation`
  e `PrefetchVirtualMemory`, e o jogo exige Vulkan 1.3.
- O `vulkan-1.dll` nunca vai no pacote: vem do driver de vídeo (`pe_deps.NEVER_BUNDLE`).
- No Windows a janela é Win32 (`display/display_win32.c`) e a surface Vulkan sai de `VK_KHR_win32_surface`
  (`cvk/cvk_wsi_win32.c`); no Linux e no macOS, de uma janela SDL3 (`cvk/cvk_wsi_sdl.c`).
