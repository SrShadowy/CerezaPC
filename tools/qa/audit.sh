#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Auditoria de Código, Modularidade, Sala Limpa e Respeito de Orquestra
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

SDK_HPP_LIMIT=120
SDK_CPP_LIMIT=300
MAX_IDEAL_LINES=350
MAX_HARD_LINES=450

ERRORS=0
WARNINGS=0

# Dívida estrutural já catalogada em ROADMAP.md §3. Estes arquivos acima do teto geram
# AVISO (não erro) até serem fatiados; qualquer arquivo NOVO acima do teto é ERRO.
# Baseline mantido como superconjunto deliberado: tolera tanto o estado atual (hostrt.c e
# nncxxrt.c refatorados por outra sessão) quanto um eventual revert sem quebrar o verde.
KNOWN_DEBT=(
    "src/runtime/nvn/mx_ops.h"
    "src/runtime/nn/nnfontll.c"
    "src/runtime/nn/os_threads.c"
    "src/runtime/audio/nnaudio.c"
    "src/runtime/ui/gfx_options.c"
    "src/runtime/nn/nntime.c"
    "src/runtime/cxx/clib.c"
    "src/runtime/cvk/cvk_fg.c"
    "src/runtime/plat/plat.h"
    "src/runtime/cvk/cvk_buf.c"
    "src/runtime/cvk/cvk_internal.h"
)

is_known_debt() {
    local rel_path="$1" entry
    for entry in "${KNOWN_DEBT[@]}"; do
        if [[ "${entry}" == "${rel_path}" ]]; then
            return 0
        fi
    done
    return 1
}

echo "=== [1/8] Verificando Conformidade de Sala Limpa (.gitignore / Blobs) ==="
FORBIDDEN_EXTS=("*.nsp" "*.xci" "*.nca" "*.nso" "*.keys" "*.romfs" "*.pkz")
for ext in "${FORBIDDEN_EXTS[@]}"; do
    FOUND=$(find "${ROOT_DIR}" -not -path "*/.*" -name "${ext}" 2>/dev/null || true)
    if [[ -n "${FOUND}" ]]; then
        echo "❌ ERRO: Arquivo proprietário proibido encontrado no repositório: ${FOUND}"
        ERRORS=$((ERRORS + 1))
    fi
done

echo "=== [2/8] Verificando Regra 3 (Respeito de Orquestra: Headers <= ${SDK_HPP_LIMIT}, Impl <= ${SDK_CPP_LIMIT}) ==="
# 1. Verifica headers públicos em SDK/
while IFS= read -r file; do
    [[ -z "$file" ]] && continue
    LINES=$(wc -l < "$file")
    REL_FILE="${file#"${ROOT_DIR}/"}"
    if [[ ${LINES} -gt ${SDK_HPP_LIMIT} ]]; then
        echo "❌ ERRO: Header público ${REL_FILE} possui ${LINES} linhas (excede teto de ${SDK_HPP_LIMIT})"
        ERRORS=$((ERRORS + 1))
    fi

    # Checa vazamento de lógica de memória guest para o .hpp público
    LEAKS=$(grep -n -E '(mincore|g_guest_memory_base|resolve_guest_raw|resolve_guest_ptr|0x7100000000)' "$file" 2>/dev/null || true)
    if [[ -n "${LEAKS}" ]]; then
        echo "❌ ERRO: Detalhes de memória guest vazando para header público em ${REL_FILE}:"
        echo "${LEAKS}"
        ERRORS=$((ERRORS + 1))
    fi
done < <(find "${ROOT_DIR}/SDK" -type f -name "*.hpp")

# 2. Verifica implementações em src/sdk/
while IFS= read -r file; do
    [[ -z "$file" ]] && continue
    LINES=$(wc -l < "$file")
    REL_FILE="${file#"${ROOT_DIR}/"}"
    if [[ ${LINES} -gt ${SDK_CPP_LIMIT} ]]; then
        echo "❌ ERRO: Implementação ${REL_FILE} possui ${LINES} linhas (excede teto de ${SDK_CPP_LIMIT})"
        ERRORS=$((ERRORS + 1))
    fi
done < <(find "${ROOT_DIR}/src/sdk" -type f -name "*.cpp")

# 3. Verifica orquestradores e contratos de runtime
ORCHESTRATORS=("src/runtime/core/boot.c" "src/runtime/core/game_shim.c" "src/runtime/fs/nnfs.c" "src/runtime/nvn/nvn_sdk.c" "src/runtime/nvn/mx_translate.c" "src/runtime/ui/pcmenu.c" "src/runtime/plat/plat_posix.c" "src/runtime/hid/nnhid.c" "src/runtime/movie/nnmovie_mf.c" "src/runtime/display.c" "src/runtime/nvn_vk/nvn_vk_bridge.c")
for rel_path in "${ORCHESTRATORS[@]}"; do
    target_file="${ROOT_DIR}/${rel_path}"
    if [[ -f "${target_file}" ]]; then
        LINES=$(wc -l < "${target_file}")
        if [[ ${LINES} -gt 300 ]]; then
            echo "❌ ERRO: Orquestrador ${rel_path} possui ${LINES} linhas (excede teto de 300 linhas)"
            ERRORS=$((ERRORS + 1))
        fi
    fi
done

RUNTIME_CONTRACTS=("src/runtime/core/runtime_abi.h" "src/runtime/core/guest_mem.h" "src/runtime/core/hostrt_internal.h" "src/runtime/cxx/cxxrt_internal.h" "src/runtime/core/boot_diag.h" "src/runtime/fs/nnfs_internal.h" "src/runtime/tex/tex_internal.h" "src/runtime/nvn/mx_internal.h" "src/runtime/nvn/mx_translate.h" "src/runtime/ui/pcmenu_internal.h" "src/runtime/plat/plat_posix_internal.h" "src/runtime/hid/nnhid_internal.h" "src/runtime/hid/nnpad_internal.h" "src/runtime/movie/nnmovie_internal.h" "src/runtime/movie/nnmovie_dec.h" "src/runtime/nvn_vk/nvn_vk_ctx.h" "src/runtime/display_internal.h" "src/runtime/cvk/cvk_internal.h")
for rel_path in "${RUNTIME_CONTRACTS[@]}"; do
    target_file="${ROOT_DIR}/${rel_path}"
    if [[ -f "${target_file}" ]]; then
        LINES=$(wc -l < "${target_file}")
        if [[ ${LINES} -gt 120 ]]; then
            if is_known_debt "${rel_path}"; then
                echo "⚠️  AVISO: Contrato ${rel_path} possui ${LINES} linhas (dívida conhecida, ROADMAP §3)"
                WARNINGS=$((WARNINGS + 1))
            else
                echo "❌ ERRO: Contrato ${rel_path} possui ${LINES} linhas (excede teto de 120 linhas)"
                ERRORS=$((ERRORS + 1))
            fi
        fi
    fi
done

# 4. Verifica primitivas de plataforma (<= 150 linhas)
while IFS= read -r file; do
    [[ -z "$file" ]] && continue
    LINES=$(wc -l < "$file")
    REL_FILE="${file#"${ROOT_DIR}/"}"
    if [[ ${LINES} -gt 150 ]]; then
        echo "❌ ERRO: Primitiva de plataforma ${REL_FILE} possui ${LINES} linhas (excede teto de 150 linhas)"
        ERRORS=$((ERRORS + 1))
    fi
done < <(find "${ROOT_DIR}/src/platform" -type f -name "*.h")

echo "=== [3/8] Verificando Limites Modulares de Linhas (Geral <= ${MAX_IDEAL_LINES} ideal, <= ${MAX_HARD_LINES} máx) ==="
CHECK_DIRS=("src/hooks" "src/platform" "src/additions" "src/sdk" "launcher" "tools/qa")
for dir in "${CHECK_DIRS[@]}"; do
    TARGET_PATH="${ROOT_DIR}/${dir}"
    if [[ -d "${TARGET_PATH}" ]]; then
        while IFS= read -r file; do
            [[ -z "$file" ]] && continue
            LINES=$(wc -l < "$file")
            REL_FILE="${file#"${ROOT_DIR}/"}"
            
            if [[ ${LINES} -gt ${MAX_HARD_LINES} ]]; then
                echo "❌ ERRO: ${REL_FILE} possui ${LINES} linhas (excede teto de ${MAX_HARD_LINES})"
                ERRORS=$((ERRORS + 1))
            elif [[ ${LINES} -gt ${MAX_IDEAL_LINES} ]]; then
                echo "⚠️  AVISO: ${REL_FILE} possui ${LINES} linhas (acima da meta ideal de ${MAX_IDEAL_LINES})"
                WARNINGS=$((WARNINGS + 1))
            fi
        done < <(find "${TARGET_PATH}" -type f \( -name "*.c" -o -name "*.h" -o -name "*.cpp" -o -name "*.hpp" -o -name "*.sh" -o -name "*.py" \) -not -path "*/gen/*")
    fi
done

echo "=== [4/8] Varredura de src/runtime/ (allowlist + dívida conhecida do ROADMAP §3) ==="
# Código gerado/vendored fica fora: não é mantido à mão e tem volumes próprios.
RUNTIME_SKIP_RE='/(third_party|gen|gen_static|split|posix|macos)/'
OVER_HARD=0
OVER_IDEAL=0
IDEAL_LIST=""

while IFS= read -r file; do
    [[ -z "$file" ]] && continue
    REL_FILE="${file#"${ROOT_DIR}/"}"
    if [[ "${REL_FILE}" =~ ${RUNTIME_SKIP_RE} ]]; then
        continue
    fi

    # Orquestradores têm teto próprio de 300 linhas, já verificado na etapa 2.
    IS_ORCHESTRATOR=0
    for orch in "${ORCHESTRATORS[@]}"; do
        if [[ "${REL_FILE}" == "${orch}" ]]; then
            IS_ORCHESTRATOR=1
            break
        fi
    done
    if [[ ${IS_ORCHESTRATOR} -eq 1 ]]; then
        continue
    fi

    LINES=$(wc -l < "$file")
    if [[ ${LINES} -gt ${MAX_HARD_LINES} ]]; then
        OVER_HARD=$((OVER_HARD + 1))
        if is_known_debt "${REL_FILE}"; then
            echo "⚠️  AVISO: ${REL_FILE} possui ${LINES} linhas (dívida catalogada no ROADMAP §3)"
            WARNINGS=$((WARNINGS + 1))
        else
            echo "❌ ERRO: ${REL_FILE} possui ${LINES} linhas (novo arquivo acima do teto de ${MAX_HARD_LINES})"
            ERRORS=$((ERRORS + 1))
        fi
    elif [[ ${LINES} -gt ${MAX_IDEAL_LINES} ]]; then
        OVER_IDEAL=$((OVER_IDEAL + 1))
        IDEAL_LIST+="    ${REL_FILE} (${LINES})"$'\n'
    fi
done < <(find "${ROOT_DIR}/src/runtime" -type f \( -name "*.c" -o -name "*.h" \) | sort)

echo "Arquivos acima do teto de ${MAX_HARD_LINES} linhas: ${OVER_HARD}."
if [[ ${OVER_IDEAL} -gt 0 ]]; then
    echo "⚠️  AVISO: ${OVER_IDEAL} arquivos acima da meta de ${MAX_IDEAL_LINES} e dentro do teto de ${MAX_HARD_LINES} linhas:"
    printf '%s' "${IDEAL_LIST}"
    WARNINGS=$((WARNINGS + 1))
fi

echo "=== [5/8] Verificando Regra 1 (Sem Código Compactado > 3 linhas em uma) ==="
# Linhas curtas (if (c) return x;) são permitidas. Blocos > 3 linhas condensados são barrados.
for dir in "${CHECK_DIRS[@]}" "SDK"; do
    TARGET_PATH="${ROOT_DIR}/${dir}"
    if [[ -d "${TARGET_PATH}" ]]; then
        while IFS= read -r file; do
            [[ -z "$file" ]] && continue
            REL_FILE="${file#"${ROOT_DIR}/"}"
            BAD_LINES=$(grep -n -E '(case .+:\s*.+;.*case|if\s*\(.+\)\s*\{[^}]*;[^}]*;[^}]*;[^}]*\})' "$file" 2>/dev/null || true)
            if [[ -n "${BAD_LINES}" ]]; then
                echo "⚠️  AVISO: Possível bloco compactado prejudicial (> 3 linhas) em ${REL_FILE}:"
                echo "${BAD_LINES}"
                WARNINGS=$((WARNINGS + 1))
            fi
        done < <(find "${TARGET_PATH}" -type f \( -name "*.c" -o -name "*.cpp" -o -name "*.h" -o -name "*.hpp" \) -not -path "*/gen/*")
    fi
done

echo "=== [6/8] Executando Suíte de Testes Empíricos do SDK (Anti-Regressão) ==="
if "${ROOT_DIR}/tools/qa/sdk_test.sh"; then
    echo "✅ Testes empíricos do Mini-SDK passaram sem regressões."
else
    echo "❌ ERRO: Falha detectada nos testes empíricos do Mini-SDK."
    ERRORS=$((ERRORS + 1))
fi

echo "=== [7/8] Verificando Paridade de Catálogos (opções e âncoras) ==="
if python3 "${ROOT_DIR}/tools/qa/options_sync.py"; then
    echo "✅ Menu F1 e launcher listam as mesmas opções."
else
    echo "❌ ERRO: o menu F1 (pcmenu.c) e o launcher (options_schema.py) divergem."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/qa/anchors_sync.py"; then
    echo "✅ Catálogo de âncoras (symbols.toml) e game_anchors.hpp em paridade."
else
    echo "❌ ERRO: SDK/symbols.toml e src/sdk/game_anchors.hpp divergem; regenere com extract_symbols.py."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/qa/state_probe.py" --selftest; then
    echo "✅ Descoberta empírica (diff de snapshots) validada sem o jogo aberto."
else
    echo "❌ ERRO: o algoritmo de diff de snapshots do state_probe.py regrediu."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/launcher/core/infos_data.py" --selftest; then
    echo "✅ Página Infos: telemetria, saves, seções e catálogo validados."
else
    echo "❌ ERRO: a leitura de dados da página Infos regrediu."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/qa/state_damage.py" --selftest; then
    echo "✅ Detector de campos com forma de HP validado (sem o jogo aberto)."
else
    echo "❌ ERRO: o detector de HP do state_damage.py regrediu."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/qa/build_target_selftest.py"; then
    echo "✅ Alvos de build (Linux/ELF x Windows/PE) validados sem regressão."
else
    echo "❌ ERRO: o alvo Linux divergiu do golden master ou o alvo PE regrediu."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/build/pe_deps.py" --selftest; then
    echo "✅ Resolução de DLLs do PE (fecho transitivo) validada."
else
    echo "❌ ERRO: tools/build/pe_deps.py regrediu (DLLs ao lado do .exe)."
    ERRORS=$((ERRORS + 1))
fi

if python3 "${ROOT_DIR}/tools/build/package_windows.py" --selftest; then
    echo "✅ Empacotador Windows (dist/*.zip) validado."
else
    echo "❌ ERRO: tools/build/package_windows.py regrediu (layout/validação do zip)."
    ERRORS=$((ERRORS + 1))
fi

echo "=== [8/8] Resumo da Auditoria ==="
echo "Erros: ${ERRORS}"
echo "Avisos: ${WARNINGS}"

if [[ ${ERRORS} -gt 0 ]]; then
    echo "❌ Auditoria reprovada."
    exit 1
fi

echo "✅ Auditoria concluída com sucesso! Todas as regras respeitadas."
exit 0
