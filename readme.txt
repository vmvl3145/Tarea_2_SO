TAREA 2 - SISTEMAS OPERATIVOS (2026)
Problema de Lectores y Escritores: Monitores y Operaciones Atomicas

Integrantes:
- Eduardo Riveros
- Lucas Fierro
- Matias Cabello
- Vicente Vergara

1. ESTRUCTURA DEL REPOSITORIO
   - rw.cpp                     : Programa principal, parsing de argumentos y medicion
   - control_rw.hpp             : Interfaz abstracta comun (ControlRW)
   - monitor_rw.hpp / .cpp      : Monitor que implementa std::mutex y std::condition_variable
                                  (politicas: lectores, escritores, fifo) y traza
   - control_atomico_rw.hpp/.cpp: Implementacion con std::atomic<uint64_t> y CAS
                                  (politica: escritores)
   - verificador.hpp / .cpp     : Verificador de la traza de admision y con muestra de evidencia (R6)
   - tests/test_verificador.cpp : Suite de pruebas unitarias para el verificador.cpp
   - scripts/e1_validacion.sh   : Automatizacion de experimentos de correccion (E1)
   - scripts/e2_benchmarks.sh   : Automatizacion de benchmarks y promedios (E2)
   - Makefile                   : Reglas de compilacion (all, tsan, clean)

2. COMPILACION
   Para generar el ejecutable principal ./rw:
     make

   Para compilar la variante instrumentada con ThreadSanitizer (./rw_tsan):
     make tsan

   Para limpiar binarios compilados:
     make clean

   Para compilar las pruebas unitarias del verificador (ejecutable separado):
     g++ -std=c++17 -O2 -Wall -Wextra -pthread \
         tests/test_verificador.cpp verificador.cpp monitor_rw.cpp -o test_verificador

3. EJECUCION DEL PROGRAMA PRINCIPAL
   Sintaxis:
     ./rw <modo> <politica> <L> <E> <K> <dur_lec_us> <dur_esc_us> [notraza]

   Parametros:
     - modo       : cond | atomic
     - politica   : lectores | escritores | fifo  (atomic solo con escritores)
     - L, E       : Cant. de hebras lectoras y escritoras (L >= 1, E >= 1, L+E <= 1000)
     - K          : Cantidad de operaciones por hebra (K >= 1)
     - dur_lec_us : Duracion simulada de lectura en microsegundos (>= 0)
     - dur_esc_us : Duracion simulada de escritura en microsegundos (>= 0)
     - notraza    : Opcional; desactiva el registro de traza en modo cond (para E2)

   Ejemplos de ejecucion (dentro de Tarea2.pdf):
     ./rw cond lectores 6 2 100 500 200
     ./rw cond escritores 6 2 100 200 500
     ./rw cond fifo 6 2 100 500 200
     ./rw atomic escritores 6 2 100 200 500
     ./rw cond escritores 6 2 100 200 500 notraza

4. REPRODUCCION DE EXPERIMENTOS (E1 Y E2)
   Primero hay que dar permisos de ejecucion a los scripts con este comando:
     chmod +x scripts/e1_validacion.sh scripts/e2_benchmarks.sh

   a: Experimento E1 (revisa la correccion, los invariantes R2, el verificador R6 y fallos R10):
      ./scripts/e1_validacion.sh
      Genera:
        - resultados/e1_cond.csv   (75 ejecuciones: 3 politicas x 5 cargas x 5 reps)
        - resultados/e1_atomic.csv (25 ejecuciones: escritores x 5 cargas x 5 reps)

   b: Experimento E2 (revisa la comparacion de rendimiento cond vs atomic con 5 repeticiones):
      ./scripts/e2_benchmarks.sh
      Genera:
        - resultados/e2_benchmarks.csv (50 ejecuciones detalladas)
        - resultados/e2_promedios.csv  (10 filas con promedios por configuracion)

5. PRUEBAS UNITARIAS Y DETECCION DE CARRERAS DE DATOS
   Ejecutar pruebas unitarias del verificador:
     ./test_verificador

   Ejecutar deteccion dinamica de carreras de datos con ThreadSanitizer:
     ./rw_tsan cond fifo 8 3 25 100 200
     ./rw_tsan atomic escritores 8 3 25 100 200

   Nota: ThreadSanitizer y Helgrind inspeccionan dinamicamente solo los
   entrelazamientos ocurridos durante la ejecucion y detectan carreras de datos a
   nivel de memoria, pero no verifican reglas de prioridad ni garantizan ausencia
   de errores en todos los entrelazamientos posibles.

--- ThreadSanitizer (ASLR en Linux / WSL) ---
  Si al ejecutar ./rw_tsan aparece "FATAL: ThreadSanitizer: unexpected memory mapping",
  desactiva temporalmente ASLR al lanzar el binario:

  setarch $(uname -m) -R ./rw_tsan cond fifo 8 3 25 100 200
  setarch $(uname -m) -R ./rw_tsan atomic escritores 8 3 25 100 200