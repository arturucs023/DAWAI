# PLUGIN_COMPATIBILITY — formatos, licencias y plan de validación real

## 1. Estado auditado (diciembre 2026)

| Formato | Hoy | Evidencia |
|---|---|---|
| CLAP 1.2.11 (headers MIT vendorizados) | Host como instrumento **y** como efecto en cadena, contra **fixture propio** | scan instancia y lista params; gain 0/0.2/1.0 cambia el audio; params persisten |
| VST3 (SDK 3.8 MIT vendorizado) | **Host real**: carga, audio, parámetros, estado IBStream, editor nativo, latencia a PDC — contra **fixture propio** | scan por clases; impulso retardado exactamente 256 muestras; estado restaurado (gain 0.3); editor abierto/cerrado por comando |
| VST2 | No (sin SDK legal) | — |
| Nexus 2 | No probado: no está instalado en esta máquina | Ver §3 |

En esta máquina no hay ningún plugin de terceros instalado
(`C:\Program Files\Common Files\VST3` y `\CLAP` inexistentes/vacíos;
`FL Cloud Plugins` es solo el instalador). Por tanto **no se afirma
compatibilidad con ningún plugin real todavía** (§6 de la spec).

## 2. Licencias (verificado dic-2026)

- **CLAP**: MIT (LICENSE vendorizada en `third_party/clap/`). Sin coste.
- **VST3 SDK ≤ 3.7**: dual propietaria (acuerdo escrito con Steinberg para
  distribuir binarios; SDK no redistribuible) o GPLv3 (obliga a abrir el
  código del host/plugin que lo use).
- **VST3 SDK 3.8 (oct-2025)**: **MIT** — sin fees ni firma, basta conservar
  aviso de copyright; el uso de marca/logo sigue sujeto a guidelines.
  (Portal de licencias VST3 + nota de prensa Steinberg 2025-10-15.)
  → Adopción del SDK 3.8 MIT recomendada para el host; aun así hay que
  incluir NOTICES y no usar la marca indebidamente.
- **ASIO**: ver ENGINEERING_DECISIONS §2 (no enlazar sin revisión vigente).
- **VST2**: SDK legacy no distribuido por Steinberg desde 2018; solo
  legítimo para quien ya posee licencia. **Decisión: sin soporte VST2**
  salvo licencia propia documentada. Esto afecta directamente a Nexus 2.

## 3. Nexus como objetivo de validación — matiz obligado

- **Nexus 2** (manual reFX): formatos VSTi/AU/AAX — es decir, **VST2** en
  Windows. Sin host VST2 legal, Nexus 2 no puede ser el primer objetivo.
- **Nexus 3/4/5**: VST, **VST3**, AU, AAX (64-bit). Objetivo realista:
  validar contra Nexus 3 o superior en VST3, **si el usuario dispone de
  licencia e instalación** (no consta en esta máquina; no se descarga
  software propietario de terceros sin su autorización).
- Nexus 3/4 son además el caso difícil perfecto: librerías grandes,
  activación online, estado opaco — justo lo que hay que probar para
  afirmar compatibilidad (carga, preset, parámetros, guardado/recuperación).

## 4. Plan de batería de compatibilidad (antes de afirmar nada)

1. Fixture propio CLAP + fixture VST3 propio (construir con SDK 3.8 MIT):
   carga, process, params, state save/restore, unload limpio.
2. Plugins gratuitos populares de cada formato (con su licencia revisada):
   registrar versión exacta probada.
3. Nexus (versión instalada por el usuario): instalar → scan → cargar →
   navegar presets vía parámetros/estado → MIDI → render → guardar →
   reabrir y comparar checksum del estado/render.
4. Matriz pública por plugin/versión/resultado en `docs/`; todo lo no
   probado se lista como «no probado», nunca como compatible.

## 5. Requisitos del host (diseño)

Ficha interna por plugin (nombre, fabricante, formato, versión, canales,
parámetros con rangos y valores, capacidades MIDI, estado de validación);
parámetros expuestos a la IA por id estable; estado persistido en el
proyecto (hoy: `pluginStateBase64` reservado + params fijados para CLAP);
aislamiento por proceso con degradación sin perder el proyecto (§ARCH R-03);
medición de consumo por instancia.
