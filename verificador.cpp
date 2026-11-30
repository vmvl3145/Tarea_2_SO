#include "verificador.hpp"
#include <string>
#include <unordered_map>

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

    // Contadores de lectoras y escritoras con su estado (activa/pendiente).
    int l_activas = 0;
    int e_activas = 0;
    int l_pendientes = 0;
    int e_pendientes = 0;

    // Contadores de evidencia y de pedir/entrada.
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

                // Evidencia Escritores (R6): lectoras que pidieron con escritoras pendientes.
                if (evento.tipo == Tipo::Lectora &&
                    politica == Politica::Escritores &&
                    e_pendientes > 0) {
                    ++evidencia;
                }

                // Regla especifica Lectores (R3 y R6): si una lectora pide cuando no hay
                // escritora activa, la anotacion inmediatamente siguiente es su Entra.
                if (evento.tipo == Tipo::Lectora &&
                    politica == Politica::Lectores &&
                    e_activas == 0) {
                    if (i + 1 >= traza.size()) {
                        return construir_fallo(
                            mensaje + "en Politica::Lectores, lectora pidio sin escritora activa "
                                      "pero la traza termino antes de su Entra.");
                    }
                    const AnotacionTraza& sig = traza[i + 1];
                    if (sig.hebra != evento.hebra ||
                        sig.tipo != Tipo::Lectora ||
                        sig.accion != Accion::Entra) {
                        return construir_fallo(
                            mensaje + "en Politica::Lectores, lectora pidio sin escritora activa "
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
                        nombre_tipo(reg.tipo) + ") y Entra (" + nombre_tipo(evento.tipo) + ").");
                }
                if (reg.turno != evento.turno) {
                    return construir_fallo(mensaje + "inconsistencia de turnos entre Pide y Entra.");
                }

                // Se verifica la exclusion entre las escritoras y el no solapamiento con las lectoras.
                if (evento.tipo == Tipo::Escritora) {
                    if (l_activas > 0 || e_activas > 0) {
                        return construir_fallo(
                            mensaje + "violacion de exclusion mutua al entrar escritora "
                                      "(lectoras_activas=" + std::to_string(l_activas) +
                            ", escritoras_activas=" + std::to_string(e_activas) + ").");
                    }
                } else {
                    if (e_activas > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la exclusion mutua: lectora entro con una escritora en estado activo.");
                    }
                }

                // Validacion de reglas unicas segun la politica existente (R3, R4, R5, R6).
                if (politica == Politica::Lectores) {
                    if (evento.tipo == Tipo::Escritora && l_pendientes > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la Politica::Lectores (R3): escritora entro con " +
                            std::to_string(l_pendientes) + " lectora(s) pendiente(s).");
                    }
                } else if (politica == Politica::Escritores) {
                    if (evento.tipo == Tipo::Lectora && e_pendientes > 0) {
                        return construir_fallo(
                            mensaje + "Violacion de la Politica::Escritores (R4): lectora entro con " +
                            std::to_string(e_pendientes) + " escritora(s) pendiente(s).");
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
                    if (politica == Politica::Fifo && l_activas > 0) {
                        ++evidencia;
                    }
                }

                reg.estado = EstadoHebra::Activa;

                if (evento.tipo == Tipo::Lectora) {
                    --l_pendientes;
                    ++l_activas;
                } else {
                    --e_pendientes;
                    ++e_activas;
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
                    if (l_activas <= 0) {
                        return construir_fallo(mensaje + "Sale de lectora sin lectoras activas.");
                    }
                    --l_activas;
                } else {
                    if (e_activas <= 0) {
                        return construir_fallo(mensaje + "Sale de escritora sin escritoras activas.");
                    }
                    --e_activas;
                }
                break;
            }

            default:
                return construir_fallo(mensaje + "Error, accion desconocida en la traza.");
        }
    }

    // Cierre limpio: sin hebras pendientes ni activas al terminar (R6).
    if (l_activas != 0 || e_activas != 0 ||
        l_pendientes != 0 || e_pendientes != 0) {
        return construir_fallo(
            "Cierre no fue limpio: quedaron hebras pendientes o activas al terminar flujo "
            "(lectoras_activas=" + std::to_string(l_activas) +
            ", escritoras_activas=" + std::to_string(e_activas) +
            ", lectoras_pendientes=" + std::to_string(l_pendientes) +
            ", escritoras_pendientes=" + std::to_string(e_pendientes) + ").");
    }

    // Completar res.politica_ok, res.evidencia (indicador resumido) y res.detalle.
    resul.politica_ok = true;
    resul.evidencia = std::to_string(evidencia);
    resul.detalle = "La Traza es valida (" + std::to_string(traza.size()) + " eventos fueron verificados).";
    return resul;
}