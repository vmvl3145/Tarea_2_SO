#include "monitor_rw.hpp"

MonitorRW::MonitorRW(Politica p, bool registrar_traza)
    : politica(p), registrar_traza(registrar_traza) {}

bool MonitorRW::puede_entrar_lectora(long turno) const {
  if (escritora_activa) return false;
  switch (politica) {
    case Politica::Lectores:
      //R3:no espera por escritoras pendientes
      return true;
    case Politica::Escritores:
      //R4:bloqueada desde que hay escritora activa o esperando
      return escritoras_pendientes == 0;
    case Politica::Fifo:
      //R5:solo si es el frente y es lectora
      return !cola_turnos.empty() && cola_turnos.front().first == turno &&
             cola_turnos.front().second == Tipo::Lectora;
  }
  return false;
}

bool MonitorRW::puede_entrar_escritora(long turno) const {
  if (escritora_activa || lectoras_activas > 0) return false;
  switch (politica) {
    case Politica::Lectores:
      //R3:espera a que no haya lectoras activas ni pendientes
      return lectoras_pendientes == 0;
    case Politica::Escritores:
      //R4:con el recurso libre, entra sin mas
      return true;
    case Politica::Fifo:
      //R5:solo si es el frente y es escritora
      return !cola_turnos.empty() && cola_turnos.front().first == turno &&
             cola_turnos.front().second == Tipo::Escritora;
  }
  return false;
}

void MonitorRW::entrar_lectura() {
  std::unique_lock<std::mutex> lock(m);

  long turno = -1;
  if (politica == Politica::Fifo) {
    turno = siguiente_turno++;
    cola_turnos.emplace_back(turno, Tipo::Lectora);
    //R6:guardar turno para anotar Sale con el mismo turno.
    turno_hebra[id_hebra] = turno;
  }
  ++lectoras_pendientes;

  if (registrar_traza) {
    //R6:Pide antes de esperar.
    traza.push_back({id_hebra, Tipo::Lectora, Accion::Pide, turno});
  }

  cv_lectoras.wait(lock, [&] { return puede_entrar_lectora(turno); });

  --lectoras_pendientes;
  ++lectoras_activas;

  if (politica == Politica::Fifo) {
    //Admite lectoras consecutivas:retira del frente los turnos de lectora
    //ya cubiertos por este ingreso
    while (!cola_turnos.empty() && cola_turnos.front().second == Tipo::Lectora &&
           cola_turnos.front().first <= turno) {
      cola_turnos.pop_front();
    }
  }

  if (registrar_traza) {
    //R6:Entra solo tras cumplir el predicado
    traza.push_back({id_hebra, Tipo::Lectora, Accion::Entra, turno});
  }
}

void MonitorRW::salir_lectura() {
  std::unique_lock<std::mutex> lock(m);

  --lectoras_activas;

  //R6:en Fifo, Sale con el turno asignado; en las otras, -1
  long turno = -1;
  if (politica == Politica::Fifo) {
    auto it = turno_hebra.find(id_hebra);
    if (it != turno_hebra.end()) {
      turno = it->second;
      turno_hebra.erase(it);
    }
  }

  if (registrar_traza) {
    traza.push_back({id_hebra, Tipo::Lectora, Accion::Sale, turno});
  }

  //R7:notify_all evita despertar a la hebra equivocada
  cv_lectoras.notify_all();
  cv_escritoras.notify_all();
}

void MonitorRW::entrar_escritura() {
  std::unique_lock<std::mutex> lock(m);

  long turno = -1;
  if (politica == Politica::Fifo) {
    turno = siguiente_turno++;
    cola_turnos.emplace_back(turno, Tipo::Escritora);
    //R6:guardar turno para anotar Sale con el mismo turno
    turno_hebra[id_hebra] = turno;
  }
  ++escritoras_pendientes;

  if (registrar_traza) {
    traza.push_back({id_hebra, Tipo::Escritora, Accion::Pide, turno});
  }

  cv_escritoras.wait(lock, [&] { return puede_entrar_escritora(turno); });

  --escritoras_pendientes;
  escritora_activa = true;

  if (politica == Politica::Fifo && !cola_turnos.empty() &&
      cola_turnos.front().first == turno) {
    cola_turnos.pop_front();
  }

  if (registrar_traza) {
    traza.push_back({id_hebra, Tipo::Escritora, Accion::Entra, turno});
  }
}

void MonitorRW::salir_escritura() {
  std::unique_lock<std::mutex> lock(m);

  escritora_activa = false;

  //R6:en Fifo, Sale con el turno asignado; en las otras, -1
  long turno = -1;
  if (politica == Politica::Fifo) {
    auto it = turno_hebra.find(id_hebra);
    if (it != turno_hebra.end()) {
      turno = it->second;
      turno_hebra.erase(it);
    }
  }

  if (registrar_traza) {
    traza.push_back({id_hebra, Tipo::Escritora, Accion::Sale, turno});
  }

  cv_escritoras.notify_all();
  cv_lectoras.notify_all();
}

std::vector<AnotacionTraza> MonitorRW::obtener_traza() {
  std::unique_lock<std::mutex> lock(m);
  return traza;
}