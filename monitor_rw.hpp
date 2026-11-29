#ifndef MONITOR_RW_HPP
#define MONITOR_RW_HPP

#include "control_rw.hpp"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

//R3-R5
enum class Politica { Lectores, Escritores, Fifo };

//R6
enum class Tipo { Lectora, Escritora };

//R6
enum class Accion { Pide, Entra, Sale };

//R6
struct AnotacionTraza {
  int hebra;
  Tipo tipo;
  Accion accion;
  long turno; // turno FIFO; -1 en Lectores y Escritores
};

class MonitorRW : public ControlRW {
public:
  explicit MonitorRW(Politica p, bool registrar_traza = true);
  void entrar_lectura() override;
  void salir_lectura() override;
  void entrar_escritura() override;
  void salir_escritura() override;
  std::vector<AnotacionTraza> obtener_traza();

private:
  // Predicados de admision segun politica (R3-R5, R7).
  bool puede_entrar_lectora(long turno) const;
  bool puede_entrar_escritora(long turno) const;

  Politica politica;
  bool registrar_traza;
  std::mutex m;
  std::vector<AnotacionTraza> traza;

  std::condition_variable cv_lectoras;
  std::condition_variable cv_escritoras;

  //Estado de admision
  int lectoras_activas = 0;
  int lectoras_pendientes = 0;
  bool escritora_activa = false;
  int escritoras_pendientes = 0;

  //FIFO (R5) frente = turno minimo pendiente
  long siguiente_turno = 0;
  std::deque<std::pair<long, Tipo>> cola_turnos;

  //R6:turno asignado a cada hebra para anotar Sale en Fifo
  std::unordered_map<int, long> turno_hebra;
};

#endif