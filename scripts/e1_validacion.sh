#!/usr/bin/env bash
set -euo pipefail

# Asegura que el script corra desde la raiz del repositorio donde esta el Makefile
cd "$(dirname "$0")/.."

BIN="./rw"
OUT_DIR="resultados"
REPS=5

mkdir -p "$OUT_DIR"

echo "[INFO] Compilando con make..."
make

extraer() {
    echo "$1" | awk -v k="$2" '{
        for (i = 1; i <= NF; i++) {
            if (index($i, k "=") == 1) {
                print substr($i, length(k) + 2)
                exit
            }
        }
    }'
}

CSV_COND="$OUT_DIR/e1_cond.csv"
CSV_ATOMIC="$OUT_DIR/e1_atomic.csv"

echo "politica,L,E,K,dur_lec_us,dur_esc_us,rep,operaciones,max_lectoras,correcto,politica_ok,evidencia,salida_completa" > "$CSV_COND"
echo "politica,L,E,K,dur_lec_us,dur_esc_us,rep,operaciones,max_lectoras,correcto,salida_completa" > "$CSV_ATOMIC"

# Las 5 configuraciones de E1 de la Tarea2: L E K dur_lec_us dur_esc_us
CARGAS_E1=(
    "1 1 20 500 500"
    "6 2 100 500 200"
    "2 6 100 200 500"
    "8 8 100 0 0"
    "8 1 200 1000 100"
)

echo "=== E1: Modo cond (lectores, escritores, fifo) x ${REPS} repeticiones ==="
for politica in lectores escritores fifo; do
    for carga in "${CARGAS_E1[@]}"; do
        read -r L E K dur_lec dur_esc <<< "$carga"
        for rep in $(seq 1 "$REPS"); do
            salida=$("$BIN" cond "$politica" "$L" "$E" "$K" "$dur_lec" "$dur_esc")
            echo "[cond $politica | $carga | rep=$rep] $salida"

            ops=$(extraer "$salida" "operaciones")
            max_lec=$(extraer "$salida" "max_lectoras")
            corr=$(extraer "$salida" "correcto")
            pol_ok=$(extraer "$salida" "politica_ok")
            evid=$(extraer "$salida" "evidencia")

            echo "$politica,$L,$E,$K,$dur_lec,$dur_esc,$rep,$ops,$max_lec,$corr,$pol_ok,$evid,\"$salida\"" >> "$CSV_COND"

            if [[ "$corr" != "SI" || "$pol_ok" != "SI" ]]; then
                echo "[ERROR] Fallo verificacion en cond ($politica, carga='$carga', rep=$rep)" >&2
                exit 1
            fi
        done
    done
done

echo ""
echo "=== E1: Modo atomic (escritores) x ${REPS} repeticiones ==="
for carga in "${CARGAS_E1[@]}"; do
    read -r L E K dur_lec dur_esc <<< "$carga"
    for rep in $(seq 1 "$REPS"); do
        salida=$("$BIN" atomic escritores "$L" "$E" "$K" "$dur_lec" "$dur_esc")
        echo "[atomic escritores | $carga | rep=$rep] $salida"

        ops=$(extraer "$salida" "operaciones")
        max_lec=$(extraer "$salida" "max_lectoras")
        corr=$(extraer "$salida" "correcto")

        echo "escritores,$L,$E,$K,$dur_lec,$dur_esc,$rep,$ops,$max_lec,$corr,\"$salida\"" >> "$CSV_ATOMIC"

        if [[ "$corr" != "SI" ]]; then
            echo "[ERROR] Fallo invariante en atomic (carga='$carga', rep=$rep)" >&2
            exit 1
        fi
    done
done

echo ""
echo "[OK] E1 completado:"
echo "  - $CSV_COND (75 ejecuciones)"
echo "  - $CSV_ATOMIC (25 ejecuciones)"