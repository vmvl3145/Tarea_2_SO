#!/usr/bin/env bash
set -euo pipefail

# Asegura que el script corra desde la raiz del repositorio donde esta el Makefile
cd "$(dirname "$0")/.."

BIN="./rw"
OUT_DIR="resultados"
REPS=5

mkdir -p "$OUT_DIR"

echo "[INFO] Compilando el proyecto con make..."
make

# Extrae el valor asociado a una etiqueta "clave=valor" desde la salida de ./rw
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

CSV_RAW="$OUT_DIR/e2_benchmarks.csv"
CSV_AVG="$OUT_DIR/e2_promedios.csv"

echo "modo,politica,L,E,K,dur_lec_us,dur_esc_us,rep,operaciones,max_lectoras,tiempo_pared_ms,tiempo_cpu_ms,espera_lec_prom_us,espera_lec_max_us,espera_esc_prom_us,espera_esc_max_us,fallos_recurso_ocupado,fallos_escritoras_esperando,fallos_cas,correcto,salida_completa" > "$CSV_RAW"

# Las 5 configuraciones de E2 de la Tarea2: L E K dur_lec_us dur_esc_us (sin pausas usa K=10000)
CARGAS_E2=(
    "1 1 20 500 500"
    "6 2 100 500 200"
    "2 6 100 200 500"
    "8 8 10000 0 0"
    "8 1 200 1000 100"
)

echo "=== E2: Comparativa cond (notraza) vs atomic (escritores) x ${REPS} repeticiones ==="
for carga in "${CARGAS_E2[@]}"; do
    read -r L E K dur_lec dur_esc <<< "$carga"
    for modo in cond atomic; do
        extra=()
        if [[ "$modo" == "cond" ]]; then
            extra=("notraza")
        fi

        for rep in $(seq 1 "$REPS"); do
            salida=$("$BIN" "$modo" escritores "$L" "$E" "$K" "$dur_lec" "$dur_esc" "${extra[@]}")
            echo "[$modo | $carga | rep=$rep] $salida"

            operaciones=$(extraer "$salida" "operaciones")
            max_lectoras=$(extraer "$salida" "max_lectoras")
            tiempo_pared=$(extraer "$salida" "tiempo_pared_ms")
            tiempo_cpu=$(extraer "$salida" "tiempo_cpu_ms")
            espera_lec_prom=$(extraer "$salida" "espera_lec_prom_us")
            espera_lec_max=$(extraer "$salida" "espera_lec_max_us")
            espera_esc_prom=$(extraer "$salida" "espera_esc_prom_us")
            espera_esc_max=$(extraer "$salida" "espera_esc_max_us")
            fallos_ocupado=$(extraer "$salida" "fallos_recurso_ocupado")
            fallos_esperando=$(extraer "$salida" "fallos_escritoras_esperando")
            fallos_cas=$(extraer "$salida" "fallos_cas")
            correcto=$(extraer "$salida" "correcto")

            # En modo cond los contadores de R10 no aplican; se dejan en 0
            : "${fallos_ocupado:=0}"
            : "${fallos_esperando:=0}"
            : "${fallos_cas:=0}"

            echo "$modo,escritores,$L,$E,$K,$dur_lec,$dur_esc,$rep,$operaciones,$max_lectoras,$tiempo_pared,$tiempo_cpu,$espera_lec_prom,$espera_lec_max,$espera_esc_prom,$espera_esc_max,$fallos_ocupado,$fallos_esperando,$fallos_cas,$correcto,\"$salida\"" >> "$CSV_RAW"

            if [[ "$correcto" != "SI" ]]; then
                echo "[ERROR] Fallo invariante en E2 ($modo, carga='$carga', rep=$rep)" >&2
                exit 1
            fi
        done
    done
done

# Calcular promedios de las 5 repeticiones por cada combinacion (modo, L, E, K, duraciones)
awk -F',' '
NR == 1 { next }
{
    clave = $1 SUBSEP $3 SUBSEP $4 SUBSEP $5 SUBSEP $6 SUBSEP $7
    if (!(clave in vistos)) {
        vistos[clave] = 1
        orden[++total_grupos] = clave
        modo_g[clave] = $1
        L_g[clave] = $3
        E_g[clave] = $4
        K_g[clave] = $5
        dur_lec_g[clave] = $6
        dur_esc_g[clave] = $7
        correcto_g[clave] = "SI"
    }

    conteo[clave]++
    suma_ops[clave] += $9
    suma_max_lec[clave] += $10
    suma_pared[clave] += $11
    suma_cpu[clave] += $12
    suma_esp_lec_prom[clave] += $13
    suma_esp_lec_max[clave] += $14
    suma_esp_esc_prom[clave] += $15
    suma_esp_esc_max[clave] += $16
    suma_f_ocupado[clave] += $17
    suma_f_esperando[clave] += $18
    suma_f_cas[clave] += $19

    if ($20 != "SI") {
        correcto_g[clave] = "NO"
    }
}
END {
    print "modo,L,E,K,dur_lec_us,dur_esc_us,reps,operaciones_prom,max_lectoras_prom,tiempo_pared_prom_ms,tiempo_cpu_prom_ms,espera_lec_prom_us,espera_lec_max_prom_us,espera_esc_prom_us,espera_esc_max_prom_us,fallos_recurso_ocupado_prom,fallos_escritoras_esperando_prom,fallos_cas_prom,correcto"
    for (i = 1; i <= total_grupos; i++) {
        k = orden[i]
        n = conteo[k]
        printf "%s,%s,%s,%s,%s,%s,%d,%.1f,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%.1f,%.1f,%s\n",
            modo_g[k], L_g[k], E_g[k], K_g[k], dur_lec_g[k], dur_esc_g[k], n,
            suma_ops[k]/n, suma_max_lec[k]/n, suma_pared[k]/n, suma_cpu[k]/n,
            suma_esp_lec_prom[k]/n, suma_esp_lec_max[k]/n, suma_esp_esc_prom[k]/n, suma_esp_esc_max[k]/n,
            suma_f_ocupado[k]/n, suma_f_esperando[k]/n, suma_f_cas[k]/n, correcto_g[k]
    }
}
' "$CSV_RAW" > "$CSV_AVG"

echo ""
echo "[OK] E2 completado:"
echo "  - $CSV_RAW (50 ejecuciones)"
echo "  - $CSV_AVG (10 promedios)"