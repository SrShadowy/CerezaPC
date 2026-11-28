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

echo "=== [1/7] Verificando Conformidade de Sala Limpa (.gitignore / Blobs) ==="
FORBIDDEN_EXTS=("*.nsp" "*.xci" "*.nca" "*.nso" "*.keys" "*.romfs" "*.pkz")
for ext in "${FORBIDDEN_EXTS[@]}"; do
    FOUND=$(find "${ROOT_DIR}" -not -path "*/.*" -name "${ext}" 2>/dev/null || true)
    if [[ -n "${FOUND}" ]]; then
        echo "❌ ERRO: Arquivo proprietário proibido encontrado no repositório: ${FOUND}"
        ERRORS=$((ERRORS + 1))
    fi
done

echo "=== [2/7] Verificando Regra 3 (Respeito de Orquestra: Headers <= ${SDK_HPP_LIMIT}, Impl <= ${SDK_CPP_LIMIT}) ==="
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

RUNTIME_CONTRACTS=("src/runtime/core/runtime_abi.h" "src/runtime/core/guest_mem.h" "src/runtime/core/boot_diag.h" "src/runtime/fs/nnfs_internal.h" "src/runtime/tex/tex_internal.h" "src/runtime/nvn/mx_internal.h" "src/runtime/nvn/mx_translate.h" "src/runtime/ui/pcmenu_internal.h" "src/runtime/plat/plat_posix_internal.h" "src/runtime/hid/nnhid_internal.h" "src/runtime/hid/nnpad_internal.h" "src/runtime/movie/nnmovie_internal.h" "src/runtime/movie/nnmovie_dec.h" "src/runtime/nvn_vk/nvn_vk_ctx.h" "src/runtime/display_internal.h")
for rel_path in "${RUNTIME_CONTRACTS[@]}"; do
    target_file="${ROOT_DIR}/${rel_path}"
    if [[ -f "${target_file}" ]]; then
        LINES=$(wc -l < "${target_file}")
        if [[ ${LINES} -gt 120 ]]; then
            echo "❌ ERRO: Contrato ${rel_path} possui ${LINES} linhas (excede teto de 120 linhas)"
            ERRORS=$((ERRORS + 1))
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

echo "=== [3/7] Verificando Limites Modulares de Linhas (Geral <= ${MAX_IDEAL_LINES} ideal, <= ${MAX_HARD_LINES} máx) ==="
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

echo "=== [4/7] Verificando Regra 1 (Sem Código Compactado > 3 linhas em uma) ==="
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

echo "=== [5/7] Executando Suíte de Testes Empíricos do SDK (Anti-Regressão) ==="
if "${ROOT_DIR}/tools/qa/sdk_test.sh"; then
    echo "✅ Testes empíricos do Mini-SDK passaram sem regressões."
else
    echo "❌ ERRO: Falha detectada nos testes empíricos do Mini-SDK."
    ERRORS=$((ERRORS + 1))
fi

echo "=== [6/7] Verificando Paridade das Opções (menu F1 x launcher) ==="
if python3 "${ROOT_DIR}/tools/qa/options_sync.py"; then
    echo "✅ Menu F1 e launcher listam as mesmas opções."
else
    echo "❌ ERRO: o menu F1 (pcmenu.c) e o launcher (options_schema.py) divergem."
    ERRORS=$((ERRORS + 1))
fi

echo "=== [7/7] Resumo da Auditoria ==="
echo "Erros: ${ERRORS}"
echo "Avisos: ${WARNINGS}"

if [[ ${ERRORS} -gt 0 ]]; then
    echo "❌ Auditoria reprovada."
    exit 1
fi

echo "✅ Auditoria concluída com sucesso! Todas as regras respeitadas."
exit 0
