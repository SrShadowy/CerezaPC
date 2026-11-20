#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Auditoria de Código, Modularidade e Sala Limpa
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

MAX_IDEAL_LINES=350
MAX_HARD_LINES=450

ERRORS=0
WARNINGS=0

echo "=== [1/4] Verificando Conformidade de Sala Limpa (.gitignore / Blobs) ==="
FORBIDDEN_EXTS=("*.nsp" "*.xci" "*.nca" "*.nso" "*.keys" "*.romfs" "*.pkz")
for ext in "${FORBIDDEN_EXTS[@]}"; do
    FOUND=$(find "${ROOT_DIR}" -not -path "*/.*" -name "${ext}" 2>/dev/null || true)
    if [[ -n "${FOUND}" ]]; then
        echo "❌ ERRO: Arquivo proprietário proibido encontrado no repositório: ${FOUND}"
        ERRORS=$((ERRORS + 1))
    fi
done

echo "=== [2/4] Verificando Limites Modulares de Linhas (≤ ${MAX_IDEAL_LINES} ideal, ≤ ${MAX_HARD_LINES} máx) ==="
CHECK_DIRS=("src/hooks" "src/additions" "launcher" "tools/qa")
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

echo "=== [3/4] Verificando Blocos Compactados Prejudiciais (> 4 linhas em uma) ==="
# Evita switch/case ou múltiplos statements condensados prejudicialmente na mesma linha
for dir in "${CHECK_DIRS[@]}"; do
    TARGET_PATH="${ROOT_DIR}/${dir}"
    if [[ -d "${TARGET_PATH}" ]]; then
        while IFS= read -r file; do
            [[ -z "$file" ]] && continue
            REL_FILE="${file#"${ROOT_DIR}/"}"
            # Procura por linhas contendo múltiplos ponto-e-vírgulas com statements complexos
            BAD_LINES=$(grep -n -E '(case .+:\s*.+;.*case|if\s*\(.+\)\s*\{[^}]*;[^}]*;[^}]*\})' "$file" 2>/dev/null || true)
            if [[ -n "${BAD_LINES}" ]]; then
                echo "⚠️  AVISO: Possível bloco compactado prejudicial em ${REL_FILE}:"
                echo "${BAD_LINES}"
                WARNINGS=$((WARNINGS + 1))
            fi
        done < <(find "${TARGET_PATH}" -type f \( -name "*.c" -o -name "*.cpp" -o -name "*.h" -o -name "*.hpp" \) -not -path "*/gen/*")
    fi
done

echo "=== [4/4] Resumo da Auditoria ==="
echo "Erros: ${ERRORS}"
echo "Avisos: ${WARNINGS}"

if [[ ${ERRORS} -gt 0 ]]; then
    echo "❌ Auditoria reprovada."
    exit 1
fi

echo "✅ Auditoria concluída com sucesso!"
exit 0
