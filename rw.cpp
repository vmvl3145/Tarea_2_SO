#include "control_atomico_rw.hpp"
#include "control_rw.hpp"
#include "monitor_rw.hpp"
#include "verificador.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

// Muestra la sintaxis esperada del programa por stderr (R1).
void imprimir_uso(const char *prog) {
  std::cerr << "Uso: " << prog
            << " <modo: cond|atomic> <politica: lectores|escritores|fifo> "
               "<L> <E> <K> <dur_lec_us> <dur_esc_us> [notraza]\n";
}

// Convierte una cadena completa a long rechazando basura final o desbordamiento (R1).
bool parsear_long_estricto(const char *texto, long &salida) {
  if (texto == nullptr || *texto == '\0') {
    return false;
  }
  errno = 0;
  char *fin = nullptr;
  const long val = std::strtol(texto, &fin, 10);
  if (errno == ERANGE || fin == texto || *fin != '\0') {
    return false;
  }
  salida = val;
  return true;
}

// Verifica a * b sin desbordar long (asumiendo a >= 0 y b >= 0) (R1).
bool multiplicar_seguro_long(long a, long b, long &salida) {
  if (a == 0 || b == 0) {
    salida = 0;
    return true;
  }
  if (a > std::numeric_limits<long>::max() / b) {
    return false;
  }
  salida = a * b;
  return true;
}

// Calcula la diferencia en milisegundos entre dos marcas de tiempo CPU POSIX (E2).
double calcular_cpu_ms(const timespec &inicio, const timespec &fin) {
  const double seg = static_cast<double>(fin.tv_sec - inicio.tv_sec);
  const double nseg = static_cast<double>(fin.tv_nsec - inicio.tv_nsec);
  return seg * 1000.0 + nseg / 1e6;
}

} // namespace

// Modulo A (completo): CLI y validacion (R1), creacion/join de hebras y acceso
// a Registro (R2), medicion experimental de tiempos (E2), recoleccion de fallos
// atomicos (R10) y conexion con verificar_traza() (R6).
int main(int argc, char *argv[]) {
  if (argc < 8 || argc > 9) {
    imprimir_uso(argv[0]);
    return 1;
  }

  // R1: validar modo y politica.
  const std::string modo = argv[1];
  const std::string politica_str = argv[2];

  if (modo != "cond" && modo != "atomic") {
    std::cerr << "Error: modo invalido '" << modo << "' (use cond o atomic).\n";
    return 1;
  }

  Politica politica = Politica::Lectores;
  if (politica_str == "lectores") {
    politica = Politica::Lectores;
  } else if (politica_str == "escritores") {
    politica = Politica::Escritores;
  } else if (politica_str == "fifo") {
    politica = Politica::Fifo;
  } else {
    std::cerr << "Error: politica invalida '" << politica_str
              << "' (use lectores, escritores o fifo).\n";
    return 1;
  }

  // R1: atomic solo soporta prioridad de escritores.
  if (modo == "atomic" && politica != Politica::Escritores) {
    std::cerr << "Error: el modo atomic solo soporta la politica escritores.\n";
    return 1;
  }

  bool notraza = false;
  if (argc == 9) {
    const std::string opt = argv[8];
    if (opt != "notraza") {
      std::cerr << "Error: octavo argumento invalido '" << opt
                << "' (solo se permite notraza).\n";
      return 1;
    }
    notraza = true;
  }

  // R1: parseo y validacion de rangos numericos.
  long L = 0;
  long E = 0;
  long K = 0;
  long dur_lec_us = 0;
  long dur_esc_us = 0;
  if (!parsear_long_estricto(argv[3], L) ||
      !parsear_long_estricto(argv[4], E) ||
      !parsear_long_estricto(argv[5], K) ||
      !parsear_long_estricto(argv[6], dur_lec_us) ||
      !parsear_long_estricto(argv[7], dur_esc_us)) {
    std::cerr << "Error: L, E, K, dur_lec_us y dur_esc_us deben ser enteros "
                 "validos.\n";
    return 1;
  }

  if (L < 1 || E < 1 || L + E > 1000 || K < 1 || dur_lec_us < 0 ||
      dur_esc_us < 0) {
    std::cerr << "Error: rangos invalidos (exige L>=1, E>=1, L+E<=1000, K>=1, "
                 "dur_lec_us>=0, dur_esc_us>=0).\n";
    return 1;
  }

  // R1: prevenir desbordamiento de long en 2*E*K y (L+E)*K antes de ejecutar.
  long dos_E = 0;
  long doble_escrituras = 0;
  long operaciones_totales = 0;
  if (!multiplicar_seguro_long(2, E, dos_E) ||
      !multiplicar_seguro_long(dos_E, K, doble_escrituras) ||
      !multiplicar_seguro_long(L + E, K, operaciones_totales)) {
    std::cerr << "Error: desbordamiento de long al calcular 2*E*K o (L+E)*K.\n";
    return 1;
  }
  const long escrituras_esperadas = E * K;

  // Instanciar la estrategia seleccionada mediante la interfaz comun ControlRW.
  MonitorRW *monitor_ptr = nullptr;
  std::unique_ptr<ControlRW> control;
  if (modo == "cond") {
    auto mon = std::make_unique<MonitorRW>(politica, !notraza);
    monitor_ptr = mon.get();
    control = std::move(mon);
  } else {
    control = std::make_unique<ControlAtomicoRW>();
  }

  Registro registro;

  // R2: contadores atomicos externos para diagnosticar exclusion mutua y
  // paralelismo maximo de lectoras sin depender de las clases de control.
  std::atomic<int> diag_lectoras_activas{0};
  std::atomic<int> diag_escritoras_activas{0};
  std::atomic<int> diag_max_lectoras{0};
  std::atomic<long> diag_inconsistencias{0};
  std::atomic<long> diag_solapamientos_escritura{0};

  // E2 y R10: buffers pre-alocados por indice de hebra para evitar contencion
  // y carreras de datos durante la ejecucion (se leen unicamente tras join()).
  const std::size_t num_L = static_cast<std::size_t>(L);
  const std::size_t num_E = static_cast<std::size_t>(E);
  std::vector<double> espera_lec_sum_us(num_L, 0.0);
  std::vector<double> espera_lec_max_us(num_L, 0.0);
  std::vector<double> espera_esc_sum_us(num_E, 0.0);
  std::vector<double> espera_esc_max_us(num_E, 0.0);
  std::vector<EstadisticasFallosAtomicos> fallos_por_hebra(num_L + num_E);

  std::vector<std::thread> hebras;
  hebras.reserve(num_L + num_E);

  bool fallo_creacion = false;
  std::string mensaje_error;

  // E2: medir tiempo de pared y de CPU del proceso exactamente alrededor de la
  // creacion, ejecucion y join() de todas las hebras.
  timespec cpu_ini{};
  timespec cpu_fin{};
  const bool cpu_ini_ok =
      (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_ini) == 0);
  const auto pared_ini = std::chrono::steady_clock::now();

  try {
    // Crear L hebras lectoras con id_hebra en [0 .. L-1] (R1 y R6).
    for (long i = 0; i < L; ++i) {
      const int mi_id = static_cast<int>(i);
      const std::size_t idx = static_cast<std::size_t>(i);
      hebras.emplace_back([&, mi_id, idx]() {
        id_hebra = mi_id;
        if (modo == "atomic") {
          ControlAtomicoRW::estadisticas_hebra() = {};
        }

        double suma_espera_us = 0.0;
        double max_espera_us = 0.0;

        for (long iter = 0; iter < K; ++iter) {
          // E2: medir duracion de entrar_lectura() (tiempo de espera de admision).
          const auto t_ini = std::chrono::steady_clock::now();
          control->entrar_lectura();
          const auto t_fin = std::chrono::steady_clock::now();

          const double espera_us =
              std::chrono::duration<double, std::micro>(t_fin - t_ini).count();
          suma_espera_us += espera_us;
          if (espera_us > max_espera_us) {
            max_espera_us = espera_us;
          }

          // R2: diagnostico externo de lectoras activas y exclusion con escritoras.
          const int activas = diag_lectoras_activas.fetch_add(1) + 1;
          int max_prev = diag_max_lectoras.load();
          while (activas > max_prev &&
                 !diag_max_lectoras.compare_exchange_weak(max_prev, activas)) {
          }
          if (diag_escritoras_activas.load() > 0) {
            diag_solapamientos_escritura.fetch_add(1);
          }

          // R2: lectura del Registro y pausa simulada fuera de ControlRW.
          const long v = registro.version;
          const long dv = registro.doble_version;
          if (dv != 2 * v) {
            diag_inconsistencias.fetch_add(1);
          }
          if (dur_lec_us > 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(dur_lec_us));
          }

          diag_lectoras_activas.fetch_sub(1);
          control->salir_lectura();
        }

        espera_lec_sum_us[idx] = suma_espera_us;
        espera_lec_max_us[idx] = max_espera_us;
        if (modo == "atomic") {
          fallos_por_hebra[static_cast<std::size_t>(mi_id)] =
              ControlAtomicoRW::estadisticas_hebra();
        }
      });
    }

    // Crear E hebras escritoras con id_hebra en [L .. L+E-1] (R1 y R6).
    for (long j = 0; j < E; ++j) {
      const int mi_id = static_cast<int>(L + j);
      const std::size_t idx = static_cast<std::size_t>(j);
      hebras.emplace_back([&, mi_id, idx]() {
        id_hebra = mi_id;
        if (modo == "atomic") {
          ControlAtomicoRW::estadisticas_hebra() = {};
        }

        double suma_espera_us = 0.0;
        double max_espera_us = 0.0;

        for (long iter = 0; iter < K; ++iter) {
          // E2: medir duracion de entrar_escritura() (tiempo de espera de admision).
          const auto t_ini = std::chrono::steady_clock::now();
          control->entrar_escritura();
          const auto t_fin = std::chrono::steady_clock::now();

          const double espera_us =
              std::chrono::duration<double, std::micro>(t_fin - t_ini).count();
          suma_espera_us += espera_us;
          if (espera_us > max_espera_us) {
            max_espera_us = espera_us;
          }

          // R2: verificar que no haya otra escritora ni lectoras activas.
          const int prev_e = diag_escritoras_activas.fetch_add(1);
          if (prev_e > 0 || diag_lectoras_activas.load() > 0) {
            diag_solapamientos_escritura.fetch_add(1);
          }

          // R2: actualizacion de Registro y pausa simulada fuera de ControlRW.
          registro.version++;
          registro.doble_version = 2 * registro.version;
          if (dur_esc_us > 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(dur_esc_us));
          }

          diag_escritoras_activas.fetch_sub(1);
          control->salir_escritura();
        }

        espera_esc_sum_us[idx] = suma_espera_us;
        espera_esc_max_us[idx] = max_espera_us;
        if (modo == "atomic") {
          fallos_por_hebra[static_cast<std::size_t>(mi_id)] =
              ControlAtomicoRW::estadisticas_hebra();
        }
      });
    }
  } catch (const std::system_error &e) {
    fallo_creacion = true;
    mensaje_error = e.what();
  }

  // R1: siempre esperar con join() a todas las hebras que si alcanzaron a crearse.
  for (std::thread &t : hebras) {
    if (t.joinable()) {
      t.join();
    }
  }

  const auto pared_fin = std::chrono::steady_clock::now();
  const bool cpu_fin_ok =
      (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_fin) == 0);

  if (fallo_creacion) {
    std::cerr << "Error al crear hebras (" << hebras.size() << " de " << (L + E)
              << " creadas): " << mensaje_error << "\n";
    return 1;
  }

  // E2: consolidar tiempos de espera promedio y maximo separados por tipo.
  double total_espera_lec_us = 0.0;
  double max_espera_lec_us = 0.0;
  for (std::size_t i = 0; i < num_L; ++i) {
    total_espera_lec_us += espera_lec_sum_us[i];
    if (espera_lec_max_us[i] > max_espera_lec_us) {
      max_espera_lec_us = espera_lec_max_us[i];
    }
  }
  const double prom_espera_lec_us =
      total_espera_lec_us / static_cast<double>(L * K);

  double total_espera_esc_us = 0.0;
  double max_espera_esc_us = 0.0;
  for (std::size_t j = 0; j < num_E; ++j) {
    total_espera_esc_us += espera_esc_sum_us[j];
    if (espera_esc_max_us[j] > max_espera_esc_us) {
      max_espera_esc_us = espera_esc_max_us[j];
    }
  }
  const double prom_espera_esc_us =
      total_espera_esc_us / static_cast<double>(E * K);

  // R10: sumar contadores locales de fallos atomicos al finalizar con join().
  EstadisticasFallosAtomicos total_fallos;
  if (modo == "atomic") {
    for (const EstadisticasFallosAtomicos &f : fallos_por_hebra) {
      total_fallos.recurso_ocupado += f.recurso_ocupado;
      total_fallos.escritoras_esperando += f.escritoras_esperando;
      total_fallos.cas_fallido += f.cas_fallido;
    }
  }

  // R2: verificacion de invariantes finales.
  const long inconsistencias_totales =
      diag_inconsistencias.load() + diag_solapamientos_escritura.load();
  const bool correcto = (registro.version == escrituras_esperadas) &&
                        (registro.doble_version == doble_escrituras) &&
                        (inconsistencias_totales == 0);

  const double tiempo_pared_ms =
      std::chrono::duration<double, std::milli>(pared_fin - pared_ini).count();
  const double tiempo_cpu_ms =
      (cpu_ini_ok && cpu_fin_ok) ? calcular_cpu_ms(cpu_ini, cpu_fin) : 0.0;

  // Salida estandar completa para E1 y E2.
  std::cout << std::fixed << std::setprecision(3);
  std::cout << "modo=" << modo << " politica=" << politica_str
            << " operaciones=" << operaciones_totales
            << " version=" << registro.version
            << " doble_version=" << registro.doble_version
            << " inconsistencias=" << inconsistencias_totales
            << " max_lectoras=" << diag_max_lectoras.load()
            << " tiempo_pared_ms=" << tiempo_pared_ms
            << " tiempo_cpu_ms=" << tiempo_cpu_ms
            << " espera_lec_prom_us=" << prom_espera_lec_us
            << " espera_lec_max_us=" << max_espera_lec_us
            << " espera_esc_prom_us=" << prom_espera_esc_us
            << " espera_esc_max_us=" << max_espera_esc_us;

  if (modo == "atomic") {
    std::cout << " fallos_recurso_ocupado=" << total_fallos.recurso_ocupado
              << " fallos_escritoras_esperando="
              << total_fallos.escritoras_esperando
              << " fallos_cas=" << total_fallos.cas_fallido;
  }

  std::cout << " correcto=" << (correcto ? "SI" : "NO");

  // R6: en modo cond con traza activa, invocar al verificador del Modulo D.
  if (modo == "cond" && !notraza && monitor_ptr != nullptr) {
    const ResultadoVerificacion ver =
        verificar_traza(monitor_ptr->obtener_traza(), politica);
    std::cout << " politica_ok=" << (ver.politica_ok ? "SI" : "NO")
              << " evidencia=" << ver.evidencia;
    if (!ver.politica_ok && !ver.detalle.empty()) {
      std::cout << " detalle=\"" << ver.detalle << "\"";
    }
  }

  std::cout << "\n";
  return correcto ? 0 : 2;
}
