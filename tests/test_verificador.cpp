#include "../monitor_rw.hpp"
#include "../verificador.hpp"

#include <iostream>
#include <string>
#include <thread>
#include <vector>

bool chequear(const std::string& nombre,
              const std::vector<AnotacionTraza>& traza,
              Politica politica,
              bool debe_pasar,
              const std::string& evidencia_esperada = "") {
    ResultadoVerificacion res = verificar_traza(traza, politica);

    if (res.politica_ok != debe_pasar) {
        std::cerr << "[FALLO] " << nombre << " -> esperaba "
                  << (debe_pasar ? "SI" : "NO") << " pero dio "
                  << (res.politica_ok ? "SI" : "NO")
                  << " (" << res.detalle << ")\n";
        return false;
    }

    if (!evidencia_esperada.empty() && res.evidencia != evidencia_esperada) {
        std::cerr << "[FALLO] " << nombre << " -> evidencia dio "
                  << res.evidencia << " y se esperaba " << evidencia_esperada << "\n";
        return false;
    }

    std::cout << "[OK] " << nombre << " (evidencia=" << res.evidencia << ")\n";
    return true;
}

bool probar_monitor_real(Politica politica, const std::string& nombre_pol) {
    MonitorRW monitor(politica, true);
    const int L = 6; // Lectores
    const int E = 2; // Escritores
    const int K = 20;
    std::vector<std::thread> hebras;

    for (int i = 0; i < L; ++i) {
        hebras.emplace_back([&, i]() {
            id_hebra = i;
            for (int k = 0; k < K; ++k) {
                monitor.entrar_lectura();
                std::this_thread::yield();
                monitor.salir_lectura();
            }
        });
    }

    for (int j = 0; j < E; ++j) {
        hebras.emplace_back([&, j]() {
            id_hebra = L + j;
            for (int k = 0; k < K; ++k) {
                monitor.entrar_escritura();
                std::this_thread::yield();
                monitor.salir_escritura();
            }
        });
    }

    for (std::thread& h : hebras) {
        h.join();
    }

    return chequear("MonitorRW real (" + nombre_pol + ")",
                    monitor.obtener_traza(), politica, true);
}

int main() {
    int fallos = 0;

    // Errores basicos de estructura y ciclo 
    if (!chequear("Traza vacia", {}, Politica::Lectores, false)) ++fallos;

    std::vector<AnotacionTraza> sin_id = {
        {-1, Tipo::Lectora, Accion::Pide, -1},
        {-1, Tipo::Lectora, Accion::Entra, -1},
        {-1, Tipo::Lectora, Accion::Sale, -1}
    };
    if (!chequear("Hebra con id negativo", sin_id, Politica::Lectores, false)) ++fallos;

    std::vector<AnotacionTraza> sin_sale = {
        {0, Tipo::Lectora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Entra, -1}
    };
    if (!chequear("Cierre no limpio (falta Sale)", sin_sale, Politica::Lectores, false)) ++fallos;

    std::vector<AnotacionTraza> entra_suelto = {
        {0, Tipo::Lectora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1}
    };
    if (!chequear("Entra sin Pide previo", entra_suelto, Politica::Lectores, false)) ++fallos;

    std::vector<AnotacionTraza> solapadas = {
        {0, Tipo::Lectora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {1, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1},
        {1, Tipo::Escritora, Accion::Sale, -1}
    };
    if (!chequear("Exclusion mutua rota", solapadas, Politica::Escritores, false)) ++fallos;

    // Politica::Lectores
    std::vector<AnotacionTraza> lectores_ok = {
        {1, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Sale, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1},
        {2, Tipo::Escritora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Sale, -1}
    };
    if (!chequear("Lectores valida con evidencia", lectores_ok, Politica::Lectores, true, "1")) ++fallos;

    std::vector<AnotacionTraza> lectores_mal_r3 = {
        {1, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Pide, -1},
        {2, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Sale, -1},
        {2, Tipo::Escritora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Sale, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1}
    };
    if (!chequear("Lectores falla: escritora adelanta a lectora", lectores_mal_r3, Politica::Lectores, false)) ++fallos;

    std::vector<AnotacionTraza> lectores_no_inmediato = {
        {0, Tipo::Lectora, Accion::Pide, -1},
        {1, Tipo::Escritora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1},
        {1, Tipo::Escritora, Accion::Entra, -1},
        {1, Tipo::Escritora, Accion::Sale, -1}
    };
    if (!chequear("Lectores falla: lectora no entra de inmediato", lectores_no_inmediato, Politica::Lectores, false)) ++fallos;

    // Politica::Escritores
    std::vector<AnotacionTraza> escritores_ok = {
        {0, Tipo::Lectora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Lectora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Sale, -1},
        {2, Tipo::Escritora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Sale, -1},
        {1, Tipo::Lectora, Accion::Entra, -1},
        {1, Tipo::Lectora, Accion::Sale, -1}
    };
    if (!chequear("Escritores valida con evidencia", escritores_ok, Politica::Escritores, true, "1")) ++fallos;

    std::vector<AnotacionTraza> escritores_mal_r4 = {
        {0, Tipo::Lectora, Accion::Pide, -1},
        {0, Tipo::Lectora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Pide, -1},
        {1, Tipo::Lectora, Accion::Pide, -1},
        {1, Tipo::Lectora, Accion::Entra, -1},
        {0, Tipo::Lectora, Accion::Sale, -1},
        {1, Tipo::Lectora, Accion::Sale, -1},
        {2, Tipo::Escritora, Accion::Entra, -1},
        {2, Tipo::Escritora, Accion::Sale, -1}
    };
    if (!chequear("Escritores falla: lectora adelanta a escritora", escritores_mal_r4, Politica::Escritores, false)) ++fallos;

    // Politica::Fifo
    std::vector<AnotacionTraza> fifo_ok = {
        {0, Tipo::Lectora, Accion::Pide, 0},
        {0, Tipo::Lectora, Accion::Entra, 0},
        {1, Tipo::Lectora, Accion::Pide, 1},
        {1, Tipo::Lectora, Accion::Entra, 1},
        {2, Tipo::Escritora, Accion::Pide, 2},
        {0, Tipo::Lectora, Accion::Sale, 0},
        {1, Tipo::Lectora, Accion::Sale, 1},
        {2, Tipo::Escritora, Accion::Entra, 2},
        {2, Tipo::Escritora, Accion::Sale, 2}
    };
    if (!chequear("Fifo valida con lectoras simultaneas", fifo_ok, Politica::Fifo, true, "1")) ++fallos;

    std::vector<AnotacionTraza> fifo_salto = {
        {0, Tipo::Escritora, Accion::Pide, 0},
        {0, Tipo::Escritora, Accion::Entra, 0},
        {1, Tipo::Lectora, Accion::Pide, 1},
        {2, Tipo::Lectora, Accion::Pide, 2},
        {0, Tipo::Escritora, Accion::Sale, 0},
        {2, Tipo::Lectora, Accion::Entra, 2},
        {1, Tipo::Lectora, Accion::Entra, 1},
        {2, Tipo::Lectora, Accion::Sale, 2},
        {1, Tipo::Lectora, Accion::Sale, 1}
    };
    if (!chequear("Fifo falla: entrada fuera de turno", fifo_salto, Politica::Fifo, false)) ++fallos;

    // Pruebas concurrentes con MonitorRW real
    if (!probar_monitor_real(Politica::Lectores, "lectores")) ++fallos;
    if (!probar_monitor_real(Politica::Escritores, "escritores")) ++fallos;
    if (!probar_monitor_real(Politica::Fifo, "fifo")) ++fallos;

    if (fallos > 0) {
        std::cerr << "\nFallaron " << fallos << " prueba(s).\n";
        return 1;
    }

    std::cout << "\nTodas las pruebas pasaron correctamente.\n";
    return 0;
}