# PHASE_2_REPORT — Núcleo profesional mínimo

Commits (main, publicados en `arturucs023/DAWAI`):
`a59356d` B1 efectos · `e59c08f` B2 PDC · `7abb3de` B3 LUFS ·
`a64fc4a` B4 MP3 · `fdce747` B5 Recording · este cierre.

## 1. Arquitectura implementada

- **Cadena de efectos por pista y por bus** (`src/audio/Effects.*`):
  el renderer acumula cada pista en su buffer estéreo, procesa su cadena
  en serie y después aplica fader/pan/automatización, reparte a salida y
  sends; los buses procesan su propia cadena tras sumar los sends.
  Bypass = el procesador ni se ejecuta (latencia 0 si está desactivado).
- **PDC** (`src/audio/Pdc.*`): cálculo puro de latencias por ruta
  (directa, send-a-bus y salida de bus) con `globalMax` sobre rutas
  audibles; líneas de retardo por ruta en el renderer; `reset()` completo
  de procesadores y líneas al hacer seek. Ajuste en vivo: cambiar un
  lookahead republica el snapshot y recalcula (verificado).
- **Recording** (`src/audio/Recording.*`): hilo de captura WASAPI →
  anillo SPSC lock-free → hilo escritor a WAV temporal PCM16 con
  cabecera parcheada al parar; rename a toma única
  (`<pista>-takeN.wav`, nunca sobrescribe); el mismo anillo alimenta la
  monitorización de la primera pista con `monitor:true` en el renderer.
- **MP3** (`src/audio/Mp3.*`): Microsoft MP3 Encoder vía Media Foundation.
- **LUFS** (`src/audio/Loudness.*`): BS.1770 + Tech 3342 + true-peak 4×.

Formato: **v3** (migra v1/v2; campos nuevos: `pdcEnabled`, `monitor`,
`effects[]` por pista). Sin cambios de comportamiento previos: la suite
heredada pasó de 170 → 241 checks sin regresiones (3 ejecuciones seguidas).

## 2. Algoritmos

- **EQ**: biquads RBJ (peaking/highpass/lowpass), 4 bandas + HP/LP,
  coeficientes compartidos con la curva de respuesta medida por la API
  (`effects.response` usa las mismas biquads que procesan).
- **Compresor**: feedforward, detector de pico dual, ganancia estática de
  knee suave cuadrática, balística attack/release exponencial, makeup;
  lookahead real (la señal principal se retarda; el detector ve el futuro),
  lo que aporta latencia declarada para PDC. GR máximo por cadena medido.
- **Delay**: línea circular estéreo, feedback, mezcla de eco (seca sin retardo).
- **PDC**: `globalMax` = máx. de latencias de ruta; retardos =
  `globalMax − latencia_de_ruta` (directa), alineación entre fuentes a la
  entrada de cada bus (`busInputMax − latencia_fuente`) y retardo de salida
  de bus. Independiente del tamaño de bloque (probado 64 vs 4096).
- **LUFS**: filtros K recalculados por sr con la parametrización inversa
  de libebur128/FFmpeg (pre-filtro f0=1681.97 Hz G≈4 dB Q=0.7072; RLB
  f0=38.14 Hz Q=0.5003); bloques 400 ms/3 s con salto 100 ms; puerta
  absoluta −70 LUFS y relativa −10 LU (integrado) / −20 LU (LRA, Tech 3342,
  percentiles 10–95); true-peak por sobremuestreo 4× sinc-Blackman.
- **MP3**: MFT síncrono de Media Foundation (enumeración por tipo de
  salida, SetInput/OutputType óptimo, ProcessInput/Output, drenaje).

## 3. Licencias

- **MP3**: se evaluó LAME (LGPL-2.0). Se eligió el **Microsoft MP3 Encoder
  de Media Foundation**: es un componente del SO en tiempo de ejecución;
  el DAW **no enlaza ni redistribuye ningún codec** ni código de terceros.
  Las patentes históricas esenciales de MP3 expiraron (últimas en 2017);
  la vía elegida evita además cualquier problema de distribución.
- **CLAP** (previo): headers MIT vendorizados. **VST3 3.8**: MIT (sin usar aún).
- JUCE/Qt: no adoptados (ver ENGINEERING_DECISIONS). Nada nuevo enlazado:
  solo `mfplat/mfuuid` del SDK de Windows.

## 4. Mediciones independientes (valores reales de la suite)

LUFS (ejecutado en esta máquina, expectativas derivadas de la definición
del estándar y del caso de referencia EBU Tech 3341):

| Señal | Esperado | Medido |
|---|---|---|
| Estéreo 1 kHz a −23 dBFS, 10 s | −23 LUFS | **−22.99** |
| Mono 1 kHz amplitud 0.5 | −9.04 (derivado del caso anterior) | **−9.02** |
| Gate: 10 s a −50 + 10 s a −23 | ≈ −23 (el tramo bajo se excluye) | **−23.06** |
| True-peak: seno fs/4 fase 60°, amp 0.5 | −6.02 dBTP (el sample peak da −7.27) | **−5.95** |
| LRA: 10 s a −36 + 10 s a −18 | ≈ 18 LU | **18.0** |
| Silencio | sin loudness (sin bloques sobre −70) | ✅ hasSignal=false |

PDC: con lookahead 10 ms, canales alineados ≤2 muestras con PDC y
desalineados ~480 sin ella; global 960 tras lookahead 20 ms; bus
inputMax 960 + cadena 240 = global 1200 (tests `testPdc`).
Efectos: EQ +12 dB@440 Hz eleva el peak >×1.7 y la curva API marca
~+12 dB en 440 Hz; compresor reduce a <60 % y makeup +12 dB recupera >×2.5;
delay repite a 500 ms. Grabación real: 1 dispositivo, tomas persistidas
(secuencia take1/take2 sin sobrescrituras, recarga y render OK).

## 5. Resultados de pruebas

- `daw_tests.exe`: **241 ok, 0 fallos** — build.ps1 (×3 ejecuciones),
  CMake Release y Debug.
- `verify_subprocess.py`: sin fallos (MCP, serve, render, WASAPI play real).
- `examples/agents.py`: mezcla real (peak 0.605).
- CI de GitHub: verde en el commit de código de cada bloque (ver historial);
  el run de este commit de cierre se comprueba tras el push.

## 6. Limitaciones restantes (declaradas)

- PDC: las fuentes de latencia hoy son los procesadores internos; la
  latencia reportada por plugins llegará con el host (Fase 3). El EQ es
  fase mínima (latencia 0, pero su fase se desplaza con la frecuencia).
- Automatización de parámetros de efectos: preparada en el modelo
  (params por nombre), aún no cableada a lanes (solo gain/pan de pista).
- Compresor multibanda, EQ dinámico, MS/parallel: fuera de esta fase.
- Grabación: la duración capturada depende de la latencia de arranque del
  dispositivo (la prueba espera al avance del contador, no a un sleep fijo);
  el contenido capturado puede ser silencio (se verifica el flujo, tamaños y
  persistencia, no un micrófono concreto); monitorización solo de la primera
  pista con monitor; sin comping/tomas visuales (el modelo sí guarda takes).
- LUFS: canales >2 asumen orden L,R,C,Ls,Rs; señal <400 ms = un bloque;
  LRA es 0 si hay <2 bloques de 3 s. El «−23 LUFS» estéreo es el caso de
  referencia de EBU Tech 3341; la batería completa de 70 ficheros EBU no se
  descargó (sin acceso verificado), se generaron las señales desde la definición.
- MP3: solo 16–48 kHz, 1–2 canales, bitrates 64–320 kbps; verificado por
  cabeceras de frame (no por escucha ni decoder independiente).
- Sin GUI profesional, sin host VST3 (restricciones de la fase).

## 7. Estado por criterio de aceptación (§8)

| # | Criterio | Estado |
|---|---|---|
| 1 | PDC implementado y verificado | ✅ alineación medida, bus, cambio en vivo, tamaño de bloque |
| 2 | EQ y compresor procesan audio real | ✅ + delay; curvas y GR |
| 3 | Recording graba y recupera tomas | ✅ dispositivo real; persistencia y recarga |
| 4 | MP3 con códec y licencia documentados | ✅ Media Foundation (sin redistribuir codec), frames verificados |
| 5 | LUFS conforme BS.1770 verificado | ✅ vectores derivados del estándar, dentro de tolerancia |
| 6 | Proyectos guardados/recuperables | ✅ migración v1/v2→v3 probada |
| 7 | Suite completa en verde | ✅ 241 checks ×3 rutas de build |
| 8 | Limitaciones documentadas | ✅ este informe |

Fase 2 cerrada. Se detiene aquí a la espera de autorización para la Fase 3.
