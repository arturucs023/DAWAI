# ENGINEERING_DECISIONS — tecnología comparada y decisiones justificadas

> Sin decisiones por familiaridad: cada una con alternativas, licencias,
> mantenimiento y coste. «Provisional» = revisable en el hito indicado.

## 1. Lenguaje y marco general

| Opción | A favor | En contra | Licencia/coste |
|---|---|---|---|
| **C++20 sin framework de audio** (actual) | Control RT total; sin peaje; ya verificado WASAPI/CLAP | GUI y hosting VST3 hay que construirlos | MIT propio; CLAP headers MIT (vendorizados, `third_party/clap/LICENSE`) |
| JUCE 9 | Ecosistema, hosts probados, GUI propia | **Dual AGPLv3 / EULA**: Starter gratis ≤20k USD/año de ingresos, Indie 40 $/mes·usuario (o 800 $ perpetuo), Pro 175 $/mes (3.500 $); CLAP no nativo (extensiones de terceros) (juce.com/get-juce, EULA 2026-06) | Ver tabla; decisión económica explícita, no técnica |
| Qt 6 | GUI profesional multiplataforma, docking, accesibilidad | No resuelve audio/hosting; peso de despliegue | LGPLv3 (vínculo dinámico + obligaciones) o comercial por escaño; algunos módulos solo GPL (doc.qt.io/qt-6.12/licensing) |

**Decisión (provisional hasta Fase UI):** núcleo C++20 propio (ya auditado).
La GUI se decide con prototipo comparando **Qt (LGPL dinámica)** frente a
framework propio: JUCE queda descartado salvo que se presupueste su licencia
comercial y se acepte su ecosistema a cambio — no se adopta AGPL en un
producto que se pretende comercial cerrado. Revisión obligatoria antes de
construir la GUI profesional (ROADMAP Fase 5).

## 2. Audio en Windows

| Opción | Notas |
|---|---|
| WASAPI compartido (actual) | Sin SDK de terceros, funciona; latencia mayor que exclusiva/ASIO |
| WASAPI exclusivo | Menor latencia; monopoliza el dispositivo |
| ASIO (driver del fabricante) | Estándar pro en Windows. **Licencia**: Steinberg la mantuvo propietaria con acuerdo escrito durante años; su nota de prensa de oct-2025 anuncia apertura (VST 3.8 MIT y ASIO bajo opciones GPLv3/propietaria). **Verificar términos vigentes y obtener lo que exijan antes de enlazar/distribuir** — no se enlaza ASIO SDK en el repo hoy |

Decisión: WASAPI compartido ahora; exclusivo como opción; ASIO solo tras
verificación legal documentada. Nunca prometer «ASIO» sin esa revisión.

## 3. Plugins: VST3 y CLAP

| Formato | Licencia del SDK (verificado) | Estado aquí |
|---|---|---|
| CLAP 1.2.11 | MIT (cabeceras vendorizadas con su LICENSE) | Host real contra fixture propio |
| VST3 ≤3.7 | Dual: propietaria (acuerdo escrito con Steinberg para distribuir binarios) o GPLv3 | No integrado |
| VST3 3.8 (oct-2025) | **MIT**: sin fees ni firma; mantener aviso de copyright (Steinberg press release 2025-10-15; portal de licencias VST3) | **Vía legal clara para el host**: adoptar SDK 3.8+ MIT, conservando licencia/notices |
| VST2 | SDK legacy no distribuido libremente por Steinberg desde 2018; fuentes solo para quienes ya tenían licencia | **No** se promete; solo puente si hay licencia válida propia |

Consecuencia: el obstáculo histórico de VST3 desapareció con 3.8/MIT; ya no
hay excusa legal para no tener host VST3 en roadmap (sí técnica: es el
trabajo más grande del proyecto). Nota de marca: usar logos/nombre «VST»
sigue sujeto a guidelines de Steinberg aunque la licencia sea MIT.

## 4. Comunicación entre procesos (aislamiento de plugins)

| Opción | Trade-off |
|---|---|
| Memoria compartida + anillos SPSC (objetivo) | Latencia mínima; complejidad alta (crash/timeout/IPC) |
| Pipes/JSON-RPC por bloque | Simple; inaceptable por bloque de audio |
| Sin aislamiento (actual) | Simple; un plugin malo mata el DAW — inaceptable en producto final |

Decisión: IPC por memoria compartida con proceso supervisor por plugin o
grupo; degradación = silenciar instancia y marcar error, jamás perder el
proyecto. Es el riesgo técnico nº1 (RISK_REGISTER R-03).

## 5. Persistencia e IPC de control

- Formato JSON versionado hoy (legible, migrable, verificado v1→v2).
  Objetivo: contenedor con manifiesto cuando los recursos embebidos lo exijan.
- MCP oficial sobre stdio ya funciona; API JSONL propia para scripting/tests.
  SDK = biblioteca del dispatcher embebida + registro de herramientas con
  esquemas (ya existe la mitad).

## 6. Dependencias del repo hoy (auditoría de licencias)

- Cabeceras CLAP: MIT ✔ (conservando aviso).
- Resto: código propio. Sin JUCE/Qt/VST SDK enlazados todavía.
- Pendiente antes de cualquier release: manifiesto de terceros, NOTICES,
  y revisión de códecs (MP3 vía librerías con licencia compatible o MF de
  Windows, a evaluar; no se asume).
