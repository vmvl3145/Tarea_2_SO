#include "verificador.hpp"
#include <string>
#include <unordered_map>

    // TODO(Modulo D):
    // 1. Validar que la traza no este vacia y que cada hebra siga el ciclo Pide -> Entra -> Sale,
    //    sin hebras pendientes ni activas al terminar (R6).
    // 2. Verificar exclusion mutua de escritoras y no solapamiento con lectoras.
    // 3. Validar reglas especificas segun politica:
    //    - Politica::Lectores   : escritora solo entra sin lectoras activas ni pendientes (R3).
    //    - Politica::Escritores : lectora no entra si hay escritoras activas o esperando (R4).
    //    - Politica::Fifo       : turnos consecutivos desde 0; lectoras consecutivas entran
    //                             simultaneamente salvo escritora pendiente con turno anterior (R5).
    // 4. Completar res.politica_ok, res.evidencia (indicador resumido) y res.detalle.


namespace {

enum class EstadoHebra {
    Libre,
    Pendiente,
    Activa
};

struct RegistroHebra {
    EstadoHebra estado = EstadoHebra::Libre;
    Tipo tipo = Tipo::Lectora;
    long turno = -1;
};

ResultadoVerificacion construir_fallo(const std::string& detalle) {
    ResultadoVerificacion resul;
    resul.politica_ok = false;
    resul.evidencia = "0";
    resul.detalle = detalle;
    return resul;
}

const char* nombre_tipo(Tipo tipo) {
    return (tipo == Tipo::Lectora) ? "Lectora" : "Escritora";
}

bool tipo_valido(Tipo tipo) {
    return tipo == Tipo::Lectora || tipo == Tipo::Escritora;
}

bool politica_valida(Politica politica) {
    return politica == Politica::Lectores ||
           politica == Politica::Escritores ||
           politica == Politica::Fifo;
}

} // namespace

ResultadoVerificacion verificar_traza(const std::vector<AnotacionTraza>& traza,
                                      Politica politica) {
    ResultadoVerificacion resul;

    if (!politica_valida(politica)) {
        return construir_fallo("Politica de planificacion desconocida, escoger una valida.");
    }

    // Se valida que traza no parta o este vacia y se prepara el seguimiento por hebra (R6).
    if (traza.empty()) {
        return construir_fallo("La traza esta vacia.");
    }

    // Contadores de lectores y escritores con sus estado (activo/pendiente)
    int l_activos = 0;
    int e_activos = 0;
    int l_pendientes = 0;
    int e_pendientes = 0;

    // Contadores de evidencia y de pedir/entrada
    long evidencia = 0;
    long cont_pides_fifo = 0;
    long cont_entrada_fifo = 0;

    std::unordered_map<int, RegistroHebra> estado_hebras;

    for (std::size_t i = 0; i < traza.size(); ++i) {
        const AnotacionTraza& evento = traza[i];
        const std::string mensaje = "Evento #" + std::to_string(i) +
                                    " (hebra " + std::to_string(evento.hebra) + "): ";

        if (evento.hebra < 0) {
            return construir_fallo(mensaje + "id_hebra es invalido (< 0); TLS no fue inicializado.");
        }

        if (!tipo_valido(evento.tipo)) {
            return construir_fallo(mensaje + "El tipo de hebra invalido.");
        }

        RegistroHebra& reg = estado_hebras[evento.hebra];

        switch (evento.accion) {
            case Accion::Pide: {
                if (reg.estado != EstadoHebra::Libre) {
                    return construir_fallo(
                        mensaje + "Pide duplicado o fuera de ciclo Pide -> Entra -> Sale.");
                }

                // Validar turnos segun politica (R5 y R6).
                if (politica == Politica::Fifo) {
                    if (evento.turno != cont_pides_fifo) {
                        return construir_fallo(
                            mensaje + "turno Fifo no consecutivo en Pide (esperado " +
                            std::to_string(cont_pides_fifo) + ", recibido " +
                            std::to_string(evento.turno) + ").");
                    }
                    ++cont_pides_fifo;
                } else if (evento.turno != -1) {
                    return construir_fallo(
                        mensaje + "turno debe ser -1 fuera de Politica::Fifo (recibido " +
                        std::to_string(evento.turno) + ").");
                }

                // Evidencia Escritores (R6): lectores que pidieron con escritores pendientes.
                if (evento.tipo == Tipo::Lectora &&
                    politica == Politica::Escritores &&
                    e_pendientes > 0) {
                    ++evidencia;
                }

                // Regla especifica Lectores (R3 y R6): si un lector pide cuando no hay
                // escritor activo, la anotacion inmediatamente siguiente es su Entra.
                if (evento.tipo == Tipo::Lectora &&
                    politica == Politica::Lectores &&
                    e_activos == 0) {
                    if (i + 1 >= traza.size()) {
                        return construir_fallo(
                            mensaje + "en Politica::Lectores, lector pidio sin escritor activo "
                                      "pero la traza termino antes de su Entra.");
                    }
                    const AnotacionTraza& sig = traza[i + 1];
                    if (sig.hebra != evento.hebra ||
                        sig.tipo != Tipo::Lectora ||
                        sig.accion != Accion::Entra) {
                        return construir_fallo(
                            mensaje + "en Politica::Lectores, lector pidio sin escritor activo "
                                      "pero la siguiente anotacion no fue su Entra.");
                    }
                }

                reg.estado = EstadoHebra::Pendiente;
                reg.tipo = evento.tipo;
                reg.turno = evento.turno;

                if (evento.tipo == Tipo::Lectora) {
                    ++l_pendientes;
                } else {
                    ++e_pendientes;
                }
                break;
            }

            case Accion::Entra: {
                if (reg.estado != EstadoHebra::Pendiente) {
                    return construir_fallo(mensaje + "Entra sin Pide previo.");
                }
                if (reg.tipo != evento.tipo) {
                    return construir_fallo(
                        mensaje + "inconsistencia de tipos entre Pide (" +
                        nombre_tipo(reg.tipo) + ") y entre Entra (" + nombre_tipo(evento.tipo) + ").");
                }
                if (reg.turno != evento.turno) {
                    return construir_fallo(mensaje + "inconsistencia de turnos entre Pide y Entra.");
                }

                // Se verifica la exclusion entre los escritores y el no solapamiento con los lectores.
                if (evento.tipo == Tipo::Escritora) {
                    if (l_activos > 0 || e_activos > 0) {
                        return construir_fallo(
                            mensaje + "violacion de exclusion mutua al entrar escritora "
                                      "(lectoras_activas=" + std::to_string(l_activos) +
                            ", escritoras_activas=" + std::to_string(e_activos) + ").");
                    }
                } else {
                    if (e_activos > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la exclusion mutua: lector entro con un escritor en estado activo.");
                    }
                }

                // Validacion de reglas unicas segun la politica existente (R3, R4, R5, R6).
                if (politica == Politica::Lectores) {
                    if (evento.tipo == Tipo::Escritora && l_pendientes > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la Politica::Lectores (R3): escritor entro con " +
                            std::to_string(l_pendientes) + " lector(es) pendiente(s).");
                    }
                } else if (politica == Politica::Escritores) {
                    if (evento.tipo == Tipo::Lectora && e_pendientes > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la Politica::Escritores (R4): lector entro con " +
                            std::to_string(e_pendientes) + " escritor(es) pendiente(s).");
                    }
                } else if (politica == Politica::Fifo) {
                    if (evento.turno != cont_entrada_fifo) {
                        return construir_fallo(
                            mensaje + "Violacion de la Politica::Fifo (R5/R6): entro turno " +
                            std::to_string(evento.turno) + " cuando correspondia turno " +
                            std::to_string(cont_entrada_fifo) + ".");
                    }
                    ++cont_entrada_fifo;
                }

                // Evidencias medidas en Entra (R6).
                if (evento.tipo == Tipo::Lectora) {
                    if (politica == Politica::Lectores && e_pendientes > 0) {
                        ++evidencia;
                    }
                    if (politica == Politica::Fifo && l_activos > 0) {
                        ++evidencia;
                    }
                }

                reg.estado = EstadoHebra::Activa;

                if (evento.tipo == Tipo::Lectora) {
                    --l_pendientes;
                    ++l_activos;
                } else {
                    --e_pendientes;
                    ++e_activos;
                }
                break;
            }

            case Accion::Sale: {
                if (reg.estado != EstadoHebra::Activa) {
                    return construir_fallo(mensaje + "Sale sin un Entra previo.");
                }
                if (reg.tipo != evento.tipo) {
                    return construir_fallo(mensaje + "inconsistencia de tipos entre Entra y Sale.");
                }
                if (politica == Politica::Fifo) {
                    if (evento.turno != -1 && evento.turno != reg.turno) {
                        return construir_fallo(mensaje + "inconsistencia de turnos entre Entra y Sale.");
                    }
                } else if (evento.turno != -1) {
                    return construir_fallo(mensaje + "el Turno debe ser -1 en Sale fuera de la Politica::Fifo.");
                }

                reg.estado = EstadoHebra::Libre;
                reg.turno = -1;

                if (evento.tipo == Tipo::Lectora) {
                    if (l_activos <= 0) {
                        return construir_fallo(mensaje + "Sale de lector sin lectores activos.");
                    }
                    --l_activos;
                } else {
                    if (e_activos <= 0) {
                        return construir_fallo(mensaje + "Sale de escritor sin escritores activos.");
                    }
                    --e_activos;
                }
                break;
            }

            default:
                return construir_fallo(mensaje + "Error, accion desconocida en la traza.");
        }
    }

    // Cierre limpio: sin hebras pendientes ni activas al terminar (R6).
    if (l_activos != 0 || e_activos != 0 ||
        l_pendientes != 0 || e_pendientes != 0) {
        return construir_fallo(
            "Cierre no fue limpio: quedaron hebras pendientes o activas al terminar flujo"
            "(lectores_activos=" + std::to_string(l_activos) +
            ", escritores_activos=" + std::to_string(e_activos) +
            ", lectores_pendientes=" + std::to_string(l_pendientes) +
            ", escritores_pendientes=" + std::to_string(e_pendientes) + ").");
    }

    // Completar res.politica_ok, res.evidencia (indicador resumido) y res.detalle.
    resul.politica_ok = true;
    resul.evidencia = std::to_string(evidencia);
    resul.detalle = "La Traza es valida (" + std::to_string(traza.size()) + " eventos fueron verificados).";
    return resul;
}